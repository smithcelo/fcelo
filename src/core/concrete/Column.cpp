#include "core/concrete/Column.h"
#include "core/materials/Material.h"

#include "core/concrete/Formulas.h"
#include "core/concrete/Supports.h"
#include "core/sections/Shapes.h"
#include "core/slabs/Slabs.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <tuple>

namespace viga::concrete {
namespace {
using model::ElementId;
using model::NodeId;
using model::StructuralModel;

constexpr double kTolerance = 1e-6;
constexpr int kMostPerFace = 12, kMostWall = 40, kMostRound = 24;

std::string fixed(double value, int places) {
    char text[64];
    std::snprintf(text, sizeof text, "%.*f", places, value);
    std::string out = text;
    std::replace(out.begin(), out.end(), '.', ',');
    return out;
}

std::string millimetres(double diameter) {
    const double mm = diameter * 1000;
    return fixed(mm, std::abs(mm - std::round(mm)) < 1e-6 ? 0 : 1);
}

// Esforços característicos em um ponto da barra (normal de tração positiva).
struct Point {
    double n = 0, mh = 0, mb = 0;
};
// Esforços ao longo de um lance.
struct Efforts {
    Point bottom, middle, top;
    double nMin = 0;            // menor normal (maior compressão)
    double mh = 0, mb = 0;      // maiores momentos em módulo
    double resultant = 0;       // maior resultante dos dois
};

double zOf(const StructuralModel& m, NodeId node) { return m.point3d(node).z; }

bool upward(const StructuralModel& m, ElementId id) {
    const auto& e = m.elements().at(id);
    return zOf(m, e.end) >= zOf(m, e.start);
}

// Percorre as barras de baixo para cima. O sinal dos momentos depende do
// sentido em que cada barra foi desenhada: é acertado pela continuidade.
template <class Results, class Sampler>
Efforts effortsOf(const StructuralModel& m, const Results& results, const std::vector<ElementId>& elements,
                  Sampler sample) {
    std::vector<std::pair<double, Point>> along;  // cota, esforços
    double signH = 1, signB = 1;
    bool up = true;
    for (ElementId id : elements) {
        const auto& e = m.elements().at(id);
        const double length = m.length(id), z0 = zOf(m, e.start), z1 = zOf(m, e.end);
        std::vector<std::pair<double, Point>> own;
        for (const auto& piece : results.pieces) {
            if (piece.element != id) continue;
            for (int i = 0; i <= 8; ++i) {
                const double s = piece.s0 + (piece.s1 - piece.s0) * i / 8;
                own.push_back({z0 + (z1 - z0) * s / length, sample(piece, s)});
            }
        }
        std::stable_sort(own.begin(), own.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        if (own.empty()) continue;
        if (!along.empty() && upward(m, id) != up) {
            const Point& last = along.back().second;
            const Point& next = own.front().second;
            signH = last.mh * next.mh < 0 ? -1 : 1;
            signB = last.mb * next.mb < 0 ? -1 : 1;
        }
        for (auto& [z, q] : own) {
            q.mh *= signH, q.mb *= signB;
            along.push_back({z, q});
        }
        up = upward(m, id);
    }
    Efforts out;
    if (along.empty()) return out;
    out.bottom = along.front().second, out.top = along.back().second;
    out.nMin = out.bottom.n;
    const double mid = (along.front().first + along.back().first) / 2;
    double nearest = 1e30;
    for (const auto& [z, q] : along) {
        if (std::abs(z - mid) < nearest) nearest = std::abs(z - mid), out.middle = q;
        out.nMin = std::min(out.nMin, q.n);
        out.mh = std::max(out.mh, std::abs(q.mh));
        out.mb = std::max(out.mb, std::abs(q.mb));
        out.resultant = std::max(out.resultant, std::hypot(q.mh, q.mb));
    }
    return out;
}

// Coeficiente αb (NBR 6118, 15.8.2) a partir dos momentos nas pontas, com o
// sinal do diagrama: mesmo sinal é a mesma face tracionada.
double alphaB(double bottom, double top, double middle, double along, double minimum, bool cantilever) {
    const double ends = std::max(std::abs(bottom), std::abs(top));
    if (cantilever) {
        if (std::abs(bottom) < minimum || std::abs(bottom) <= 0) return 1;
        return std::clamp(0.8 + 0.2 * middle / bottom, 0.85, 1.0);
    }
    if (ends < minimum || ends <= 0) return 1;
    if (along > 1.05 * ends) return 1;  // cargas transversais no lance
    const bool atBottom = std::abs(bottom) >= std::abs(top);
    const double a = atBottom ? bottom : top, b = atBottom ? top : bottom;
    return std::clamp(0.6 + 0.4 * b / a, 0.4, 1.0);
}

struct Arrangement {
    int b = 0, h = 0;
    double area = 0;
};

// Arranjos que cabem na seção, do menor para o maior.
std::vector<Arrangement> arrangements(const Params& p, const Lance& l, double phi, double stirrup, int fixedB,
                                      int fixedH) {
    const double smallest = l.smallest();
    const double clear = std::max({0.020, phi, 1.2 * p.aggregate});
    const double farthest = std::min(2 * smallest, 0.40);
    const auto fits = [&](double side, int count) {
        const double free = side - 2 * (p.cover + stirrup);
        if (free < count * phi + (count - 1) * clear - kTolerance) return false;
        return (free - phi) / (count - 1) <= farthest + kTolerance;
    };
    std::vector<Arrangement> out;
    if (l.shape == ColumnShape::Circle) {
        // Em anel: no mínimo 6 barras (18.4.2.2).
        const double radius = l.b / 2 - p.cover - stirrup - phi / 2;
        for (int n = 6; n <= kMostRound && radius > 0; ++n) {
            if (fixedB && n != fixedB) continue;
            const double chord = 2 * radius * std::sin(std::numbers::pi / n);
            if (chord - phi < clear - kTolerance || chord > farthest + kTolerance) continue;
            out.push_back({n, 0, n * barArea(phi)});
        }
        return out;
    }
    if (l.shape == ColumnShape::Angle) {
        // Quatro barras no canto das abas, duas em cada ponta e pares no meio.
        const double inner = l.t - 2 * (p.cover + stirrup) - phi;
        if (inner - phi < clear - kTolerance) return out;
        const auto gap = [&](double side, int count) { return (side - l.t) / (count - 2); };
        const auto leg = [&](double side, int count) {
            return gap(side, count) - phi >= clear - kTolerance && gap(side, count) <= farthest + kTolerance;
        };
        for (int nb = 3; nb <= kMostPerFace; ++nb) {
            if ((fixedB && nb != fixedB) || !leg(l.b, nb)) continue;
            for (int nh = 3; nh <= kMostPerFace; ++nh)
                if ((!fixedH || nh == fixedH) && leg(l.h, nh))
                    out.push_back({nb, nh, (2 * nb + 2 * (nh - 2)) * barArea(phi)});
        }
        std::stable_sort(out.begin(), out.end(), [&](const Arrangement& x, const Arrangement& y) {
            if (std::abs(x.area - y.area) > 1e-9) return x.area < y.area;
            return std::abs(gap(l.b, x.b) - gap(l.h, x.h)) < std::abs(gap(l.b, y.b) - gap(l.h, y.h));
        });
        return out;
    }
    const int mostB = l.wall && l.b > l.h ? kMostWall : kMostPerFace, mostH = l.wall && l.h > l.b ? kMostWall : kMostPerFace;
    for (int nb = 2; nb <= mostB; ++nb) {
        if (fixedB && nb != fixedB) continue;
        if (!fits(l.b, nb)) continue;
        for (int nh = 2; nh <= mostH; ++nh) {
            if (fixedH && nh != fixedH) continue;
            if (!fits(l.h, nh)) continue;
            out.push_back({nb, nh, (2 * nb + 2 * (nh - 2)) * barArea(phi)});
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const Arrangement& x, const Arrangement& y) {
        if (std::abs(x.area - y.area) > 1e-9) return x.area < y.area;
        return std::abs(x.b - x.h) < std::abs(y.b - y.h);
    });
    return out;
}

double stirrupFor(const Params& p, double phi) {
    if (p.phiStirrup > 0) return p.phiStirrup;
    for (double t : stirrupDiameters())
        if (t >= std::max(0.005, phi / 4) - kTolerance) return t;
    return stirrupDiameters().back();
}

// Entre dois cantos de estribo afastados de "free", com count barras contando os cantos: a
// barra i precisa de gancho? Cada canto protege até duas barras a no máximo 20 φt dele.
bool needsTie(double free, double stirrup, int count, int i) {
    const double x = free * i / (count - 1);
    return std::min(x, free - x) > 20 * stirrup + kTolerance || std::min(i, count - 1 - i) > 2;
}

int unprotected(double free, double stirrup, int count) {
    int out = 0;
    for (int i = 1; i + 1 < count; ++i) out += needsTie(free, stirrup, count, i);
    return out;
}

// Aço transversal de pilar-parede: por metro de face, 25% do longitudinal (18.5). Maior
// espaçamento que cumpre.
double wallSpacing(const Lance& l, const Arrangement& a, double phi, double stirrup) {
    const double face = std::max(a.b, a.h) * barArea(phi) / std::max(l.b, l.h);
    return barArea(stirrup) / (0.25 * face);
}

void dress(const Params& p, Lance& l, const Arrangement& a, double phi, bool last) {
    l.barsB = a.b, l.barsH = a.h, l.phi = phi;
    l.phiStirrup = stirrupFor(p, phi);
    l.steelArea = a.area;
    l.rho = a.area / l.area;
    double spacing = std::min({0.20, l.smallest(), 12 * phi});
    if (l.wall) {
        for (double thicker : stirrupDiameters())
            if (!(p.phiStirrup > 0) && thicker > l.phiStirrup + kTolerance &&
                wallSpacing(l, a, phi, l.phiStirrup) < std::min(spacing, 0.10) - kTolerance)
                l.phiStirrup = thicker;
        spacing = std::max(0.05, std::min(spacing, wallSpacing(l, a, phi, l.phiStirrup)));
    }
    l.spacing = std::floor(spacing * 100 + 1e-6) / 100;
    l.stirrups = static_cast<int>(std::floor(l.length() / l.spacing + 1e-6)) + 1;
    const double edge = 2 * (p.cover + l.phiStirrup) + phi;
    int inB = 0, inH = 0;
    if (l.shape == ColumnShape::Rectangle)
        inB = unprotected(l.b - edge, l.phiStirrup, a.b), inH = unprotected(l.h - edge, l.phiStirrup, a.h);
    if (l.shape == ColumnShape::Angle)
        inB = unprotected(l.b - l.t, l.phiStirrup, a.b - 1), inH = unprotected(l.h - l.t, l.phiStirrup, a.h - 1);
    l.crossties = inB + inH;
    // Traspasse no pé do lance seguinte (9.5.2.3); no último, dobra no topo.
    l.lap = last ? 0 : std::ceil(std::max({anchorageLength(p, phi, true), 15 * phi, 0.20}) * 20 - 1e-6) / 20;
    l.barLength = l.length() + (last ? 12 * phi : l.lap);
    l.mass = l.bars() * l.barLength * barMass(phi);
    l.groups = {{last ? BarFate::End : BarFate::Straight, l.bars(), 0, last ? l.length() : l.barLength, last ? 12 * phi : 0}};
    l.closeBase = l.closeTop = l.closeSpacing = 0;
    const double hook = std::max(10 * l.phiStirrup, 0.07);
    const auto loop = [&](double a_, double b_) {
        const double x = a_ - 2 * p.cover, y = b_ - 2 * p.cover;
        l.loops.push_back({x, y, 2 * (x + y) + 2 * hook});
    };
    l.loops.clear();
    if (l.shape == ColumnShape::Circle) {
        const double d = l.b - 2 * p.cover;
        l.loops.push_back({d, 0, std::numbers::pi * d + 2 * hook});
    } else if (l.shape == ColumnShape::Angle) {
        loop(l.t, l.h), loop(l.b, l.t);
    } else {
        loop(l.b, l.h);
    }
    double closed = 0;
    for (const auto& one : l.loops) closed += one.length;
    l.tieCount = {inB, inH};
    const double acrossB = l.shape == ColumnShape::Angle ? l.t : l.h, acrossH = l.shape == ColumnShape::Angle ? l.t : l.b;
    l.tieLength = {acrossB - 2 * p.cover + 2 * hook, acrossH - 2 * p.cover + 2 * hook};
    const double ties = inB * l.tieLength[0] + inH * l.tieLength[1];
    l.stirrupMass = l.stirrups * (closed + ties) * barMass(l.phiStirrup);
}

// Tira os casos que outro cobre: mesmo lugar, quase a mesma normal e momentos
// iguais ou maiores. Com muitas combinações sobram poucos. No L, sem simetria, só saem os
// praticamente iguais.
void prune(std::vector<ColumnCase>& cases, bool symmetric) {
    const auto size = [](const ColumnCase& c) { return std::abs(c.mh) + std::abs(c.mb); };
    std::stable_sort(cases.begin(), cases.end(),
                     [&](const ColumnCase& a, const ColumnCase& b) { return size(a) > size(b); });
    std::vector<ColumnCase> kept;
    for (const auto& c : cases) {
        const bool covered = std::any_of(kept.begin(), kept.end(), [&](const ColumnCase& k) {
            if (k.name != c.name || k.strip != c.strip) return false;
            if (!symmetric) {
                const double near = 0.002 * size(k) + 1;
                return std::abs(k.n - c.n) <= 0.002 * std::abs(k.n) + 10 && std::abs(k.mh - c.mh) <= near &&
                       std::abs(k.mb - c.mb) <= near;
            }
            return std::abs(k.n - c.n) <= 0.005 * std::max(std::abs(k.n), 1000.0) && c.mh <= k.mh * 1.001 + 1 &&
                   c.mb <= k.mb * 1.001 + 1;
        });
        if (!covered) kept.push_back(c);
    }
    cases = std::move(kept);
}

// Ordem de apresentação: base, topo, meio, mínimo e faixa.
void sortCases(std::vector<ColumnCase>& cases) {
    const auto place = [](const std::string& name) {
        return name == "base" ? 0 : name == "topo" ? 1 : name == "meio" ? 2 : name == "mínimo" ? 3 : 4;
    };
    std::stable_sort(cases.begin(), cases.end(),
                     [&](const ColumnCase& a, const ColumnCase& b) { return place(a.name) < place(b.name); });
}

// O lance mostra os esforços da combinação do caso mais solicitado.
void govern(Lance& l) {
    const ColumnCase* worst = nullptr;
    for (const auto& c : l.cases)
        if (!worst || c.ratio > worst->ratio) worst = &c;
    if (!worst || l.efforts.empty()) return;
    l.combination = worst->combination;
    const LanceEfforts& e = l.efforts.at(static_cast<std::size_t>(l.combination));
    l.nBase = e.nBase, l.nTop = e.nTop, l.direction = e.direction;
}

// Maior razão entre os casos; para de calcular no primeiro que reprova, se pedido.
double check(const Params& p, Lance& l, bool stopEarly) {
    const Section2d section = sectionOf(l, p.cover);
    Section2d strip;
    std::vector<std::pair<double, std::vector<std::array<double, 2>>>> contours;  // do L, por normal
    double worst = 0;
    for (std::size_t i = 0; i < l.cases.size(); ++i) {
        auto& c = l.cases[i];
        if (l.shape == ColumnShape::Circle) {
            c.ratio = roundRatio(p, section, c.n, c.mh);
        } else if (l.shape == ColumnShape::Angle) {
            const std::vector<std::array<double, 2>>* contour = nullptr;
            for (const auto& [n, known] : contours)
                if (std::abs(n - c.n) < 1) contour = &known;
            if (!contour) contour = &contours.emplace_back(c.n, interaction(p, section, c.n)).second;
            c.ratio = contourRatio(*contour, c.mh, c.mb);
        } else if (c.strip > 0) {
            if (strip.outline.empty()) strip = sectionOf(l, p.cover, c.strip);
            c.ratio = symmetricRatio(p, strip, c.n, c.mh, c.mb);
        } else {
            c.ratio = symmetricRatio(p, section, c.n, c.mh, c.mb);
        }
        worst = std::max(worst, c.ratio);
        if (stopEarly && worst > 1 + 1e-6) {
            // O caso que reprovou vai para a frente: costuma reprovar também o
            // próximo arranjo, e aí não é preciso calcular os outros.
            std::rotate(l.cases.begin(), l.cases.begin() + static_cast<std::ptrdiff_t>(i),
                        l.cases.begin() + static_cast<std::ptrdiff_t>(i) + 1);
            break;
        }
    }
    return worst;
}

// O arranjo mais leve que passa, com uma bitola. Devolve falso com o motivo.
bool choose(const Params& p, Lance& l, double phi, int fixedB, int fixedH, bool last, std::string& reason) {
    const double smallest = l.smallest();
    if (phi < 0.010 - kTolerance) {
        reason = "em pilar, a barra deve ter pelo menos 10 mm";
        return false;
    }
    if (phi > smallest / 8 + kTolerance) {
        reason = "bitola maior que 1/8 do menor lado";
        return false;
    }
    const double stirrup = stirrupFor(p, phi);
    const auto all = arrangements(p, l, phi, stirrup, fixedB, fixedH);
    if (all.empty() && (fixedB || fixedH)) {
        reason = "o número de barras escolhido não serve a esta seção; volte para Automático";
        return false;
    }
    if (all.empty()) {
        reason = "as barras não cabem na seção com os espaçamentos da norma";
        return false;
    }
    const double most = 0.04 * l.area;
    Lance trial = l;
    const Arrangement* last_ = nullptr;
    for (const auto& a : all) {
        if (a.area < l.minimumArea - 1e-9) continue;
        if (a.area > most + 1e-9) break;
        last_ = &a;
        dress(p, trial, a, phi, last);
        if (const double worst = check(p, trial, true); worst <= 1 + 1e-6) {
            trial.worst = worst;  // sem parar antes, já é o maior de todos
            sortCases(trial.cases);
            govern(trial);
            l = trial;
            return true;
        }
    }
    reason = last_ ? "nem com a armadura máxima a seção resiste" : "não há arranjo entre a armadura mínima e a máxima";
    return false;
}

// Quanto do aço o topo do lance realmente usa, por caso: a menor fração das barras com que ele ainda passa.
double steelShare(const Params& p, const Lance& l, const ColumnCase& c) {
    Section2d section = sectionOf(l, p.cover);
    const auto whole = section.bars;
    const auto holds = [&](double share) {
        for (std::size_t i = 0; i < whole.size(); ++i) section.bars[i].area = whole[i].area * share;
        const double ratio = l.shape == ColumnShape::Circle  ? roundRatio(p, section, c.n, c.mh)
                             : l.shape == ColumnShape::Angle ? contourRatio(interaction(p, section, c.n), c.mh, c.mb)
                                                             : symmetricRatio(p, section, c.n, c.mh, c.mb);
        return ratio <= 1 + 1e-6;
    };
    if (!holds(1)) return 1;
    double low = 0, high = 1;
    if (holds(0.02)) return 0.02;
    for (int i = 0; i < 6; ++i) (holds((low + high) / 2) ? high : low) = (low + high) / 2;
    return high;
}

// O último lance entrega a força das barras à viga ou à laje de cima. Tracionadas, ancoram com o gancho; se
// não couber, com dobra comprida, como as da viga. Comprimidas, só o trecho reto conta.
void anchorTop(const StructuralModel& m, const Params& p, ColumnDesign& out) {
    Lance& l = out.lances.back();
    if (!l.bars()) return;
    const ElementId last = l.elements.back();
    const NodeId node = upward(m, last) ? m.elements().at(last).end : m.elements().at(last).start;
    TopAnchor& a = out.top;
    double low = 1e9;  // o topo mais baixo entre as vigas: a dobra fica dentro dele
    const auto steel = [&](ElementId id) {  // a viga ou a tesoura de aço só pousa no topo: nenhuma barra entra nela
        const auto found = m.materials().find(m.elements().at(id).material);
        return found != m.materials().end() && model::looksSteel(found->second);
    };
    for (ElementId id : m.elementsOf(node))
        if (m.level(id) && !steel(id))
            if (const double depth = beamDepth(m, id); depth > a.depth) a.depth = depth, low = std::max(0.0, beamDrop(m, id));
    if (!(a.depth > 0))
        if (slabs::touchesSlab(m, node))
            for (const auto& [id, slab] : m.slabs())
                if (const auto r = slabs::region(m, slab); r && std::abs(r->z - l.z1) < 1e-4) a.depth = std::max(a.depth, slab.thickness);
    if (!(a.depth > 0) || low > a.depth / 2) return a = {}, void();
    a.checked = true;
    a.available = a.depth - p.cover;
    const double basic = anchorageLength(p, l.phi, true), least = std::max({0.3 * basic, 10 * l.phi, 0.10});
    bool straight = false;
    // O pior caso primeiro com o aço todo; se já couber, não é preciso saber quanto trabalha.
    for (const auto& c : l.cases) {
        if (c.name != "topo") continue;
        const double away = c.n > 1 ? std::abs(c.mh) / c.n / l.h + std::abs(c.mb) / c.n / l.b : 1;
        const bool pulled = away > 1.0 / 6;
        const double factor = pulled ? 0.7 : 1.0;
        double share = std::min(1.0, c.ratio);
        if (std::max(factor * basic, least) > a.available) share = steelShare(p, l, c);
        const double needed = std::max(factor * basic * share, least);
        if (needed <= a.needed) continue;
        a.needed = needed, a.share = share, straight = !pulled;
    }
    if (!(a.needed > 0)) a.needed = least;
    if (a.available >= a.needed - 1e-9) return;
    const double bend = 8.5 * l.phi, leg = 35 * l.phi;
    a.longBend = !straight, a.ok = !straight && a.available >= bend - 1e-9;
    const std::string need = fixed(std::ceil(a.needed * 100 - 1e-6), 0) + " cm", has = fixed(a.available * 100, 0) + " cm";
    if (!a.ok) {
        out.failures.push_back("Topo do pilar: as barras φ" + millimetres(l.phi) + " pedem " + need + " dentro da viga ou laje de cima" + (straight ? ", retas," : "") + " e há " + has +
                               ". Use barras mais finas ou viga mais alta.");
        a.longBend = false;
        return;
    }
    for (auto& g : l.groups)
        if (g.fate == BarFate::End) l.mass += g.count * (leg - g.hook) * barMass(l.phi), l.barLength += leg - g.hook, g.hook = leg;
    out.notes.push_back("Topo do pilar: a ancoragem pede " + need + " e a peça de cima dá " + has + ". As barras terminam com dobra de " + fixed(std::ceil(leg * 100 - 1e-6), 0) +
                        " cm (35φ) para dentro da viga ou da laje.");
}

// Onde o lance de cima fica em relação ao de baixo e o que cada barra faz ali.
void passages(const StructuralModel& m, const Params& p, ColumnDesign& out) {
    constexpr double kSlope = 6, kMostCrank = 0.075, kMostApart = 0.10;
    const auto round5 = [](double x) { return std::ceil(x * 20 - 1e-6) / 20; };
    for (std::size_t n = 0; n + 1 < out.lances.size(); ++n) {
        Lance &low = out.lances[n], &up = out.lances[n + 1];
        if (!low.bars() || !up.bars()) continue;
        const bool resized = low.shape != up.shape || std::abs(low.b - up.b) > kTolerance || std::abs(low.h - up.h) > kTolerance ||
                             std::abs(low.t - up.t) > kTolerance;
        const bool same = low.barsB == up.barsB && low.barsH == up.barsH && std::abs(low.phi - up.phi) < kTolerance;
        if (!resized && same) continue;
        Transition t;
        t.lower = n, t.z = low.z1, t.resized = resized;
        const auto& e = m.elements().at(low.elements.back());
        const NodeId node = upward(m, low.elements.back()) ? e.end : e.start;
        t.floor = m.supports().count(node) > 0;
        for (ElementId id : m.elementsOf(node))
            if (m.level(id)) t.floor = true, t.depth = std::max(t.depth, beamDepth(m, id));
        if (!t.floor && slabs::touchesSlab(m, node)) {
            t.floor = true;
            for (const auto& [id, slab] : m.slabs())
                if (const auto r = slabs::region(m, slab); r && std::abs(r->z - low.z1) < 1e-4) t.depth = std::max(t.depth, slab.thickness);
        }
        if (low.shape != ColumnShape::Angle && up.shape != ColumnShape::Angle)
            t.shift = {out.alignB * (low.b - up.b) / 2, out.alignH * (low.h - up.h) / 2};
        const auto below = barsOf(low, p.cover), above = barsOf(up, p.cover);
        // A barra de baixo cabe reta dentro dos estribos de cima?
        const auto inside = [&](const SteelBar& bar) {
            const double z = bar.z - t.shift[0], y = bar.y - t.shift[1], edge = p.cover + up.phiStirrup + low.phi / 2 - 0.002;
            if (up.shape == ColumnShape::Circle) return std::hypot(z, y) <= up.b / 2 - edge;
            if (up.shape == ColumnShape::Angle) {
                const auto corner = angleSection(up.b, up.h, up.t).outline.front();
                const double u = z - corner[0], v = y - corner[1];
                return u >= edge && v >= edge && u <= up.b - edge && v <= up.h - edge && (u <= up.t - edge || v <= up.t - edge);
            }
            return std::abs(z) <= up.b / 2 - edge && std::abs(y) <= up.h / 2 - edge;
        };
        struct Pair { double apart; int lower, upper; };
        std::vector<Pair> pairs;
        for (std::size_t i = 0; i < below.size(); ++i)
            for (std::size_t j = 0; j < above.size(); ++j)
                pairs.push_back({std::hypot(below[i].z - t.shift[0] - above[j].z, below[i].y - t.shift[1] - above[j].y),
                                 static_cast<int>(i), static_cast<int>(j)});
        std::stable_sort(pairs.begin(), pairs.end(), [](const Pair& a, const Pair& b) { return a.apart < b.apart - 1e-9; });
        const double room = t.floor && t.depth > 0 ? t.depth : low.length() / 2;  // altura para a inclinação
        std::vector<BarLink> links(below.size());
        for (std::size_t i = 0; i < links.size(); ++i) links[i].lower = static_cast<int>(i);
        std::vector<bool> taken(above.size(), false);
        double apart = 0, passing = 0, crank = 0;
        for (const auto& pair : pairs) {
            BarLink& link = links[static_cast<std::size_t>(pair.lower)];
            if (link.upper >= 0 || taken[static_cast<std::size_t>(pair.upper)]) continue;
            if (inside(below[static_cast<std::size_t>(pair.lower)])) {
                if (pair.apart > kMostApart) continue;
                link.fate = BarFate::Straight;
                apart = std::max(apart, pair.apart - (low.phi + up.phi) / 2);
            } else {
                if (pair.apart > std::min(kMostCrank, room / kSlope)) continue;
                link.fate = BarFate::Crank, link.offset = pair.apart;
                crank = std::max(crank, pair.apart);
            }
            link.upper = pair.upper, taken[static_cast<std::size_t>(pair.upper)] = true;
            passing += barArea(low.phi);
        }
        // Traspasse da barra de baixo; mais de 4φ entre as emendadas soma a distância (9.5.2.1).
        const double free = std::max(0.0, apart), thin = std::min(low.phi, up.phi);
        t.lap = round5(low.lap + (free > 4 * thin ? free : 0));
        for (std::size_t j = 0; j < above.size(); ++j)
            if (!taken[j]) links.push_back({-1, static_cast<int>(j), BarFate::Straight, 0}), ++t.starters;
        // O que segue de baixo, com os arranques, precisa valer a armadura do pé do lance de cima.
        const double lacking = up.steelArea - passing - t.starters * barArea(up.phi);
        if (lacking > 1e-9) t.starters += static_cast<int>(std::ceil(lacking / barArea(up.phi) - 1e-6));
        t.links = std::move(links);
        if (t.starters) {
            const double basic = anchorageLength(p, up.phi, true);
            t.starterDiameter = up.phi;
            t.starterDown = round5(basic), t.starterUp = round5(std::max({basic, 15 * up.phi, 0.20}));
        }

        // As barras de baixo, pelo que fazem.
        low.groups.clear();
        const double crankRun = std::hypot(1.0, 1 / kSlope) - 1;
        if (const int count = t.count(BarFate::Straight))
            low.groups.push_back({BarFate::Straight, count, 0, low.length() + t.lap, 0});
        if (const int count = t.count(BarFate::Crank))
            low.groups.push_back({BarFate::Crank, count, crank, low.length() + t.lap + kSlope * crank * crankRun, 0});
        if (const int count = t.count(BarFate::Stop))
            low.groups.push_back({BarFate::Stop, count, 0, low.length() - p.cover, 12 * low.phi});
        low.lap = t.lap, low.barLength = low.length() + t.lap;
        low.mass = 0;
        for (const auto& g : low.groups) low.mass += g.count * g.length() * barMass(low.phi);

        if (t.count(BarFate::Stop) > 0) {
            // Presas a partir do fundo da viga: em compressão o gancho não conta.
            double used = 0;
            for (const auto& c : low.cases)
                if (c.name == "topo") used = std::max(used, c.ratio);
            const double basic = anchorageLength(p, low.phi, true);
            const double needed = std::max({basic * std::min(1.0, used), 0.3 * basic, 10 * low.phi, 0.10});
            const double available = t.depth - p.cover;
            if (t.floor && t.depth > 0 && available < needed)
                out.notes.push_back("Topo do lance " + std::to_string(n + 1) + ": as barras que param pedem " +
                                    fixed(std::ceil(needed * 100), 0) + " cm de ancoragem a partir do fundo da viga, que tem " +
                                    fixed(t.depth * 100, 0) + " cm. O gancho ajuda pouco em barra comprimida: prefira manter mais "
                                    "barras até em cima ou bitola menor.");
        }
        if (resized) {
            // Estribos mais juntos junto à passagem, na extensão do maior lado do pilar.
            const double reach = std::max({low.b, low.h, up.b, up.h});
            for (Lance* l : {&low, &up}) {
                const double close = std::floor(0.6 * l->spacing * 100 + 1e-6) / 100, zone = std::min(reach, l->length() / 2);
                (l == &low ? l->closeTop : l->closeBase) = zone;
                l->closeSpacing = close;
                const double each = l->stirrupMass / l->stirrups, tight = l->closeBase + l->closeTop;
                l->stirrups = static_cast<int>(std::floor((l->length() - tight) / l->spacing + 1e-6)) +
                              static_cast<int>(std::ceil(l->closeBase / close - 1e-6)) + static_cast<int>(std::ceil(l->closeTop / close - 1e-6)) + 1;
                l->stirrupMass = l->stirrups * each;
            }
            if (crank > 0) {
                // Empuxo na dobra: 1,5 vezes a componente horizontal das barras (ACI 318, 10.7.4.1).
                const double push = 1.5 * t.count(BarFate::Crank) * barArea(low.phi) * fyd(p) / kSlope;
                const double each = 2 * barArea(low.phiStirrup) * fywd(p);
                const int already = static_cast<int>(std::floor(0.15 / low.closeSpacing + 1e-6)) + 1;
                t.crankStirrups = std::max(0, static_cast<int>(std::ceil(push / each - 1e-6)) - already);
                const double one = low.stirrupMass / low.stirrups;
                low.stirrups += t.crankStirrups, low.stirrupMass += t.crankStirrups * one;
            }
        }
        out.transitions.push_back(std::move(t));
    }
    anchorTop(m, p, out);
    out.steelMass = out.stirrupMass = 0;
    for (const auto& l : out.lances) out.steelMass += l.mass, out.stirrupMass += l.stirrupMass;
    for (const auto& t : out.transitions) out.steelMass += t.starters * t.starterLength() * barMass(t.starterDiameter);
}

template <class R, class Sampler>
ColumnDesign designFrom(const StructuralModel& m, const std::vector<LoadCase<R>>& cases, const BeamDetail& detail,
                        Sampler sample) {
    ColumnDesign out;
    out.elements.assign(detail.elements.begin(), detail.elements.end());
    if (auto error = checkColumn(m, out.elements); !error.empty()) {
        out.errors.push_back(error);
        return out;
    }
    const Params& p = detail.params;
    if (auto error = paramError(p); !error.empty()) {
        out.errors.push_back(error);
        return out;
    }
    out.cover = p.cover;

    // Lances: separados onde há viga, outra barra ou apoio, ou a seção muda. A longarina (barra com telha presa) não segura o pilar:
    // ela só leva o vento da parede até ele.
    const auto held = [&](NodeId node, ElementId below, ElementId above) {
        if (m.supports().count(node)) return true;
        const auto around = m.elementsOf(node);
        return std::any_of(around.begin(), around.end(), [&](ElementId id) { return id != below && id != above && !m.elements().at(id).steel.sheeted; }) || slabs::touchesSlab(m, node);
    };
    const auto topNode = [&](ElementId id) {
        const auto& e = m.elements().at(id);
        return upward(m, id) ? e.end : e.start;
    };
    const auto bottomNode = [&](ElementId id) {
        const auto& e = m.elements().at(id);
        return upward(m, id) ? e.start : e.end;
    };
    // Só viga, laje ou apoio trava o pilar: onde apenas a seção muda começa outro lance, mas o
    // pavimento, que é o comprimento de flambagem, continua.
    std::vector<std::vector<ElementId>> spans, storeys;
    std::vector<int> storeyOf;
    for (std::size_t i = 0; i < out.elements.size(); ++i) {
        const ElementId id = out.elements[i];
        const bool level = spans.empty() || held(bottomNode(id), out.elements[i - 1], id);
        if (level) storeys.emplace_back();
        if (level || m.elements().at(id).section != m.elements().at(out.elements[i - 1]).section) {
            spans.emplace_back();
            storeyOf.push_back(static_cast<int>(storeys.size()) - 1);
        }
        spans.back().push_back(id), storeys.back().push_back(id);
    }
    out.base = zOf(m, bottomNode(out.elements.front()));
    // Topo solto (sem viga, laje nem apoio): o último pavimento fica em balanço.
    bool freeTop = !m.supports().count(topNode(out.elements.back())) && !slabs::touchesSlab(m, topNode(out.elements.back()));
    for (const auto& [id, e] : m.elements())
        if (id != out.elements.back() && (e.start == topNode(out.elements.back()) || e.end == topNode(out.elements.back())))
            freeTop = false;

    if (cases.empty()) {
        out.errors.push_back("Não há resultados para este pilar: calcule a estrutura.");
        return out;
    }
    for (const auto& c : cases) out.combinations.push_back(c.name);
    bool slender = false, reduced = false, walls = false, angles = false;
    std::vector<Lance> pieces;
    std::vector<std::array<double, 2>> slenderSides;
    const auto whereIs = [&](std::size_t n) { return spans.size() > 1 ? "Lance " + std::to_string(n + 1) + ": " : std::string(); };
    for (std::size_t n = 0; n < spans.size(); ++n) {
        Lance l;
        l.elements = spans[n];
        const auto& section = m.sections().at(m.elements().at(l.elements.front()).section);
        l.b = section.dimensions.front();
        l.h = section.shape == "rectangle" ? section.dimensions.at(1) : l.b;
        if (section.shape == "circle") l.shape = ColumnShape::Circle;
        if (section.shape == "l") {
            l.shape = ColumnShape::Angle, angles = true;
            l.h = section.dimensions[0], l.b = section.dimensions[1], l.t = section.dimensions[2];
        }
        const auto shape = sections::compute(section.shape, section.dimensions);
        l.area = shape->area;
        l.z0 = zOf(m, bottomNode(l.elements.front()));
        l.z1 = zOf(m, topNode(l.elements.back()));
        l.storey = storeyOf[n];
        const auto& storey = storeys[static_cast<std::size_t>(l.storey)];
        const double high = zOf(m, topNode(storey.back())) - zOf(m, bottomNode(storey.front()));
        l.cantilever = freeTop && l.storey + 1 == static_cast<int>(storeys.size());
        l.le = l.cantilever ? 2 * high : high;
        const double smallest = l.smallest(), largest = std::max(l.b, l.h);
        const std::string where = whereIs(n);
        if (smallest < 0.14 - kTolerance) {
            out.errors.push_back(where + "menor lado com " + fixed(smallest * 100, 1) +
                                 " cm: a NBR 6118 não admite pilar com menos de 14 cm.");
            return out;
        }
        if (smallest < 0.19 - kTolerance) l.gammaN = 1.95 - 0.05 * smallest * 100, reduced = true;
        if (l.area < 0.036 - 1e-9)
            out.failures.push_back(where + "a seção tem menos de 360 cm², o mínimo da norma.");
        if (largest > 5 * smallest + kTolerance) {
            if (l.shape == ColumnShape::Angle)
                out.failures.push_back(where + "uma aba passa de 5 vezes a espessura (pilar-parede composto), não "
                                               "coberto. Aumente a espessura ou lance paredes separadas.");
            else l.wall = walls = true;
        }
        // Raio de giração como lado de um retângulo equivalente. No L vale a menor inércia, a do
        // eixo inclinado, nas duas direções.
        std::array<double, 2> slenderSide{l.h, l.b};
        if (l.shape == ColumnShape::Circle) slenderSide.fill(l.b / 4 * std::sqrt(12.0));
        if (l.shape == ColumnShape::Angle) {
            const auto s = angleSection(l.b, l.h, l.t);
            const double z0 = s.outline[0][0], y0 = s.outline[0][1];
            const double product = l.t * l.h * (z0 + l.t / 2) * (y0 + l.h / 2) +
                                   (l.b - l.t) * l.t * (z0 + (l.b + l.t) / 2) * (y0 + l.t / 2);
            const double mean = (shape->inertia + shape->inertiaWeak) / 2, half = (shape->inertia - shape->inertiaWeak) / 2;
            slenderSide.fill(std::sqrt(12 * (mean - std::hypot(half, product)) / l.area));
        }
        pieces.push_back(std::move(l)), slenderSides.push_back(slenderSide);
    }

    // Esbeltez e 2ª ordem de um lance em uma direção. O segundo valor é a excentricidade de 2ª
    // ordem; 0 se ela é dispensada.
    const auto bend = [&](std::size_t n, int axis, double force, double mBase, double mTop, double mMiddle, double along) {
        const Lance& l = pieces[n];
        ColumnDirection d;
        d.side = axis == 0 ? l.h : l.b;
        d.base = std::abs(mBase), d.top = std::abs(mTop);
        d.minimum = force * (0.015 + 0.03 * d.side);
        d.alphaB = alphaB(mBase, mTop, mMiddle, along, d.minimum, l.cantilever);
        d.slender = slenderSides[n][static_cast<std::size_t>(axis)];
        d.lambda = l.le * std::sqrt(12.0) / d.slender;
        const double e1 = force > 1 ? std::max(d.base, d.top) / force : 0;
        d.lambda1 = std::clamp((25 + 12.5 * e1 / d.side) / d.alphaB, 35.0, 90.0);
        double away = 0;
        if (d.lambda > d.lambda1 + 1e-9 && force > 1) {
            const double nu = force / (l.area * fcd(p));
            const double curvature = 0.005 / (std::min(d.side, l.shape == ColumnShape::Angle ? d.slender : d.side) *
                                              std::max(nu + 0.5, 1.0));
            away = l.le * l.le / 10 * curvature;
        }
        return std::pair{d, away};
    };
    for (std::size_t n = 0; n < pieces.size(); ++n) {
        Lance& l = pieces[n];
        const std::string where = whereIs(n);
        const auto& storey = storeys[static_cast<std::size_t>(l.storey)];
        const bool split = storey.size() > l.elements.size();  // a seção muda no meio do pavimento
        const bool lowest = storey.front() == l.elements.front(), highest = storey.back() == l.elements.back();
        const bool symmetric = l.shape != ColumnShape::Angle;

        // Esforços de cálculo, uma combinação de cada vez.
        const double fc = fcd(p), ac = l.area;
        double slenderest = 0;
        for (std::size_t k = 0; k < cases.size(); ++k) {
            const int index = static_cast<int>(k);
            const double factor = cases[k].factor * l.gammaN;
            const Efforts e = effortsOf(m, *cases[k].results, l.elements, sample);
            Point bottom = e.bottom, top = e.top, middle = e.middle;
            double alongH = e.mh, alongB = e.mb;
            // Do pavimento inteiro: é nele que valem αb e os momentos das pontas do pilar-padrão.
            const Efforts whole = split ? effortsOf(m, *cases[k].results, storey, sample) : e;
            Point storeyBottom = whole.bottom, storeyTop = whole.top;
            if (l.shape == ColumnShape::Circle) {
                // Vale o momento resultante, medido na direção do maior dos dois das pontas.
                const Point& main = std::hypot(bottom.mh, bottom.mb) >= std::hypot(top.mh, top.mb) ? bottom : top;
                const double size = std::hypot(main.mh, main.mb), uh = size > 0 ? main.mh / size : 1,
                             ub = size > 0 ? main.mb / size : 0;
                for (Point* q : {&bottom, &top, &middle, &storeyBottom, &storeyTop}) {
                    const double size_ = std::hypot(q->mh, q->mb);
                    q->mh = q->mh * uh + q->mb * ub < 0 ? -size_ : size_, q->mb = 0;
                }
                alongH = e.resultant, alongB = 0;
            }
            LanceEfforts own;
            own.nBase = -bottom.n * factor, own.nTop = -top.n * factor;
            own.nMax = std::max(0.0, -e.nMin * factor);
            for (int axis = 0; axis < 2; ++axis) {
                ColumnDirection& d = own.direction[static_cast<std::size_t>(axis)];
                double away = 0;
                std::tie(d, away) = bend(n, axis, own.nMax, (axis == 0 ? storeyBottom.mh : storeyBottom.mb) * factor,
                                         (axis == 0 ? storeyTop.mh : storeyTop.mb) * factor,
                                         (axis == 0 ? middle.mh : middle.mb) * factor, (axis == 0 ? alongH : alongB) * factor);
                // Os trechos de um mesmo pavimento se deslocam juntos: vale a maior flecha entre eles.
                if (split)
                    for (std::size_t o = 0; o < pieces.size(); ++o) {
                        if (o == n || pieces[o].storey != l.storey) continue;
                        const double f = cases[k].factor * pieces[o].gammaN;
                        const Efforts q = effortsOf(m, *cases[k].results, pieces[o].elements, sample);
                        const bool round = l.shape == ColumnShape::Circle;
                        away = std::max(away, bend(o, axis, std::max(0.0, -q.nMin * f),
                                                   (axis == 0 ? storeyBottom.mh : storeyBottom.mb) * f,
                                                   (axis == 0 ? storeyTop.mh : storeyTop.mb) * f,
                                                   (axis == 0 ? q.middle.mh : q.middle.mb) * f,
                                                   (round ? q.resultant : axis == 0 ? q.mh : q.mb) * f)
                                                  .second);
                    }
                if (away > 0) d.second = own.nMax * away, slender = true;
                if (own.nMax > 0.1 * ac * fc) slenderest = std::max(slenderest, d.lambda);
            }
            // Casos. Nas pontas valem os momentos das pontas; no meio, a parcela deles que chega lá
            // (αb) somada à 2ª ordem. O mínimo entra em uma direção de cada vez, e a envoltória
            // mínima (11.3.3.4.3) cobre as direções inclinadas.
            const auto& H = own.direction[0];
            const auto& B = own.direction[1];
            const auto least = [](double force, const ColumnDirection& d) {
                return std::max(force, 0.0) * (0.015 + 0.03 * d.side);
            };
            // No L o sentido importa: o momento guarda o sinal e, se for menor que o mínimo, a
            // excentricidade mínima vai para os dois lados.
            const auto ways = [&](double real, double minimum) {
                if (symmetric) return std::vector<double>{1};
                if (std::abs(real) >= minimum) return std::vector<double>{real < 0 ? -1.0 : 1.0};
                return std::vector<double>{1, -1};
            };
            const auto sign = [&](double real) { return symmetric || real >= 0 ? 1.0 : -1.0; };
            const auto end = [&](const char* name, double force, double mh, double mb) {
                const double minH = least(force, H), minB = least(force, B);
                for (double w : ways(mh, minH))
                    l.cases.push_back({name, force, w * std::max(std::abs(mh), minH), sign(mb) * std::abs(mb), 0, index});
                if (l.shape == ColumnShape::Circle) return;
                for (double w : ways(mb, minB))
                    l.cases.push_back({name, force, sign(mh) * std::abs(mh), w * std::max(std::abs(mb), minB), 0, index});
            };
            const double baseH = bottom.mh * factor, baseB = bottom.mb * factor, topH = top.mh * factor, topB = top.mb * factor;
            end("base", own.nBase, baseH, baseB);
            end("topo", own.nTop, topH, topB);
            // A 2ª ordem entra na direção do momento mínimo do caso e nas que têm
            // momento de 1ª ordem de verdade.
            const auto middleMoment = [&](const ColumnDirection& d, bool minimum, double along) {
                const double first = std::max(d.base, d.top);
                if (!minimum && first <= 0.1 * d.minimum && along <= 0.1 * d.minimum) return first;
                double inside = std::max(d.alphaB * first, along);
                if (minimum) inside = std::max(inside, d.minimum);
                // Em balanço o efeito de 2ª ordem é todo na base, com o momento de lá.
                return l.cantilever ? std::max(inside + d.second, first) : inside + d.second;
            };
            double inH = alongH * factor > 1.05 * std::max(H.base, H.top) ? alongH * factor : 0;
            double inB = alongB * factor > 1.05 * std::max(B.base, B.top) ? alongB * factor : 0;
            // Onde a seção muda no meio do pavimento, o momento de lá se soma à 2ª ordem.
            if (split && !lowest) inH = std::max(inH, std::abs(baseH)), inB = std::max(inB, std::abs(baseB));
            if (split && !highest) inH = std::max(inH, std::abs(topH)), inB = std::max(inB, std::abs(topB));
            const double nMid = std::max(own.nMax, 0.0);
            const double mainH = std::abs(baseH) >= std::abs(topH) ? baseH : topH,
                         mainB = std::abs(baseB) >= std::abs(topB) ? baseB : topB;
            for (double w : ways(H.alphaB * mainH, H.minimum))
                l.cases.push_back({"meio", nMid, w * middleMoment(H, true, inH), sign(mainB) * middleMoment(B, false, inB), 0, index});
            if (l.shape != ColumnShape::Circle) {
                for (double w : ways(B.alphaB * mainB, B.minimum))
                    l.cases.push_back({"meio", nMid, sign(mainH) * middleMoment(H, false, inH), w * middleMoment(B, true, inB), 0, index});
                const double half = std::numbers::sqrt2 / 2;
                const double minH = half * (H.minimum + H.second), minB = half * (B.minimum + B.second);
                for (double u : symmetric ? std::vector<double>{1} : std::vector<double>{1, -1})
                    for (double w : symmetric ? std::vector<double>{1} : std::vector<double>{1, -1})
                        l.cases.push_back({"mínimo", nMid, u * minH, w * minB, 0, index});
            }
            if (l.wall) {
                // Efeito localizado de 2ª ordem (15.9): dispensado com a parede presa nas lajes em
                // cima e embaixo e λi < 35; senão, faixas de até 3 vezes a espessura e 1 m, cada uma
                // com a maior tensão normal do seu trecho, como pilares isolados.
                const bool tall = l.h > l.b;
                const double thick = std::min(l.b, l.h), length = std::max(l.b, l.h);
                const double lambda = l.le * std::sqrt(12.0) / thick;
                if (lambda >= 35 || l.cantilever) {
                    l.strips = static_cast<int>(std::ceil(length / std::min(3 * thick, 1.0) - 1e-6));
                    const double width = length / l.strips, share = 1.0 / l.strips;
                    const double strong = std::max({tall ? H.base : B.base, tall ? H.top : B.top, tall ? inH : inB});
                    const double mBase = (tall ? baseB : baseH) * share, mTop = (tall ? topB : topH) * share;
                    const double mMid = (tall ? middle.mb : middle.mh) * factor * share,
                                 mAlong = (tall ? alongB : alongH) * factor * share;
                    for (int i = 0; i < l.strips; ++i) {
                        const double edge = length / 2 - i * width;
                        const double n = (nMid / ac + strong * edge * 12 / (thick * length * length * length)) * width * thick;
                        if (n <= 0) break;
                        ColumnDirection d;
                        d.side = thick, d.base = std::abs(mBase), d.top = std::abs(mTop);
                        d.minimum = n * (0.015 + 0.03 * thick);
                        d.alphaB = alphaB(mBase, mTop, mMid, mAlong, d.minimum, l.cantilever);
                        const double first = std::max(d.base, d.top);
                        d.lambda1 = std::clamp((25 + 12.5 * first / n / thick) / d.alphaB, 35.0, 90.0);
                        if (lambda > d.lambda1 + 1e-9)
                            d.second = n * l.le * l.le / 10 * 0.005 / (thick * std::max(n / (width * thick * fc) + 0.5, 1.0));
                        const double along = mAlong > 1.05 * first ? mAlong : 0;
                        const double moment = std::max(first, middleMoment(d, true, along));
                        l.cases.push_back({"faixa", n, tall ? 0 : moment, tall ? moment : 0, 0, index, width});
                    }
                }
            }
            l.nMax = std::max(l.nMax, own.nMax);
            l.efforts.push_back(own);
        }
        if (slenderest > 200) {
            out.errors.push_back(where + "esbeltez λ = " + fixed(slenderest, 0) +
                                 ": a NBR 6118 não admite pilar com λ acima de 200.");
            return out;
        }
        if (slenderest > 90)
            out.failures.push_back(where + "esbeltez λ = " + fixed(slenderest, 0) +
                                   " acima de 90: o método aproximado não vale; aumente a seção.");
        if (cases.size() > 1 || l.wall) prune(l.cases, symmetric);
        govern(l);
        l.minimumArea = std::max(0.15 * l.nMax / fyd(p), 0.004 * ac);
    }
    out.lances = std::move(pieces);

    // Uma opção por bitola; a escolha automática é a mais leve em cada lance.
    std::vector<Lance> chosen = out.lances;
    std::vector<bool> done(out.lances.size(), false);
    std::vector<std::string> why(out.lances.size());
    for (double phi : barDiameters()) {
        if (phi < 0.010 - kTolerance) continue;
        ColumnOption option;
        option.diameter = phi;
        option.feasible = true;
        for (std::size_t n = 0; n < out.lances.size(); ++n) {
            Lance trial = out.lances[n];
            std::string reason;
            const bool last = n + 1 == out.lances.size();
            if (!choose(p, trial, phi, detail.barsB, detail.barsH, last, reason)) {
                option.feasible = false;
                option.reason = reason;
                if (p.phiBottom <= 0 || why[n].empty() || std::abs(phi - p.phiBottom) < kTolerance)
                    why[n] = "φ" + millimetres(phi) + ": " + reason;
                continue;
            }
            option.mass += trial.mass + trial.stirrupMass;
            option.worst = std::max(option.worst, trial.worst);
            const bool wanted = p.phiBottom > 0 ? std::abs(phi - p.phiBottom) < kTolerance
                                                : !done[n] || trial.mass + trial.stirrupMass <
                                                                  chosen[n].mass + chosen[n].stirrupMass - 1e-9;
            if (wanted) chosen[n] = trial, done[n] = true;
        }
        out.options.push_back(option);
    }
    for (std::size_t n = 0; n < chosen.size(); ++n) {
        const std::string where = chosen.size() > 1 ? "Lance " + std::to_string(n + 1) + ": " : std::string();
        if (!done[n]) {
            // Mostra o maior arranjo que cabe, para dar a medida do que falta.
            Lance& l = chosen[n];
            const double phi = p.phiBottom > 0 ? p.phiBottom : std::min(0.025, std::floor(l.smallest() / 8 * 1000) / 1000);
            double diameter = 0.010;
            for (double d : barDiameters())
                if (d <= phi + kTolerance) diameter = std::max(diameter, d);
            const auto all = arrangements(p, l, diameter, stirrupFor(p, diameter), detail.barsB, detail.barsH);
            const Arrangement* largest = nullptr;
            for (const auto& a : all)
                if (a.area <= 0.04 * l.area + 1e-9) largest = &a;
            if (largest) {
                dress(p, l, *largest, diameter, n + 1 == chosen.size());
                l.worst = check(p, l, false);
                govern(l);
            }
            out.failures.push_back(where + "nenhuma armadura atende (" + why[n] +
                                   "). Aumente a seção ou o fck.");
        }
        out.worst = std::max(out.worst, chosen[n].worst);
        out.steelMass += chosen[n].mass;
        out.stirrupMass += chosen[n].stirrupMass;
    }
    out.lances = std::move(chosen);
    out.alignB = detail.alignB, out.alignH = detail.alignH;
    passages(m, p, out);
    for (const auto& l : out.lances)
        if (l.phi > 0 && p.phiStirrup > 0 && p.phiStirrup < std::max(0.005, l.phi / 4) - kTolerance) {
            out.failures.push_back("Estribo de " + millimetres(p.phiStirrup) + " mm fino demais para barra de " +
                                   millimetres(l.phi) + " mm (mínimo φ/4).");
            break;
        }

    out.notes.push_back("Pilar-padrão com curvatura aproximada (NBR 6118, 15.8.3.3.2), comprimento de flambagem "
                        "igual à distância entre os pavimentos (em balanço, o dobro). A Emenda 1:2026 não foi "
                        "incorporada.");
    out.notes.push_back("Os momentos das pontas valem nas pontas; no meio do lance vale αb vezes o maior deles, nunca "
                        "abaixo do momento mínimo, mais a 2ª ordem local. A envoltória mínima (11.3.3.4.3) também é "
                        "verificada fora dos eixos.");
    if (walls)
        out.notes.push_back("Pilar-parede (um lado maior que 5 vezes o outro): além do pilar inteiro, cada faixa vertical "
                            "é verificada como pilar isolado quando λi ≥ 35 (15.9.3), e o aço transversal tem pelo menos "
                            "25% do longitudinal por metro de face (18.5). Supõe a parede presa nas lajes em cima e embaixo.");
    if (angles)
        out.notes.push_back("Pilar em L: flexão oblíqua com o sinal dos momentos e esbeltez pela menor inércia da seção. "
                            "O pórtico usa os eixos das abas e ignora o produto de "
                            "inércia.");
    if (slender) out.notes.push_back("Há lance esbelto (λ > λ1): o momento de 2ª ordem local foi somado.");
    if (reduced)
        out.notes.push_back("Menor lado abaixo de 19 cm: esforços majorados por γn = 1,95 − 0,05·b (13.2.3).");
    out.notes.push_back("Traspasse das barras no pé de cada pavimento, calculado com a ancoragem básica em boa "
                        "aderência; no último, dobra no topo (12φ, ou 35φ onde a altura da viga não ancora). Os arranques da fundação saem no detalhamento da sapata ou do bloco.");
    if (std::any_of(out.transitions.begin(), out.transitions.end(), [](const Transition& t) { return t.resized; })) {
        out.notes.push_back("Onde a seção muda, as barras que cabem na seção de cima seguem retas; as que ficam perto dela "
                            "desviam com inclinação de até 1:6 (limite do ACI 318, 10.7.4.1; a NBR 6118 não fixa um); "
                            "as outras param com gancho e as que faltam entram como arranques. Os estribos "
                            "ficam a 0,6 do espaçamento junto à passagem (EN 1992-1-1, 9.5.3 (4)).");
        for (const auto& l : out.lances)
            if (std::count_if(out.lances.begin(), out.lances.end(), [&](const Lance& o) { return o.storey == l.storey; }) > 1) {
                out.notes.push_back("A seção muda no meio de um pavimento: a flambagem usa a altura do pavimento inteiro em "
                                    "todos os trechos, com a maior flecha entre eles.");
                break;
            }
    }
    return out;
}

// γz acima de 1,1 com análise linear: os efeitos globais ficaram de fora.
template <class R>
void globalNote(const std::vector<LoadCase<R>>& cases, ColumnDesign& out) {
    double largest = 0;
    bool second = false;
    for (const auto& c : cases) {
        for (const auto& g : c.results->gammaZ)
            if (g) largest = std::max(largest, g->value);
        second = second || c.results->type == solver::AnalysisType::PDelta ||
                 c.results->type == solver::AnalysisType::LargeDisplacement;
    }
    if (largest > 1.1 && !second)
        out.notes.push_back("γz = " + fixed(largest, 2) +
                            " (estrutura de nós móveis) e a análise é linear: calcule em segunda ordem (P-Delta) "
                            "antes de aceitar os pilares.");
}
}

const Lance* ColumnDesign::lanceAt(double z) const {
    const Lance* out = lances.empty() ? nullptr : &lances.front();
    for (const auto& l : lances)
        if (z >= l.z0 - kTolerance) out = &l;
    return out;
}

int Transition::count(BarFate fate) const {
    return static_cast<int>(std::count_if(links.begin(), links.end(), [&](const BarLink& l) { return l.lower >= 0 && l.fate == fate; }));
}

const Transition* ColumnDesign::transitionAbove(std::size_t lance) const {
    for (const auto& t : transitions)
        if (t.lower == lance) return &t;
    return nullptr;
}

const Lance* ColumnDesign::lanceOf(ElementId element) const {
    for (const auto& l : lances)
        if (std::find(l.elements.begin(), l.elements.end(), element) != l.elements.end()) return &l;
    return nullptr;
}

std::vector<SteelBar> columnBars(double b, double h, double cover, double phiStirrup, double phi, int barsB,
                                 int barsH) {
    std::vector<SteelBar> out;
    if (barsB < 2 || barsH < 2) return out;
    const double edge = cover + phiStirrup + phi / 2, area = barArea(phi);
    const double z0 = -b / 2 + edge, y0 = -h / 2 + edge, dz = (b - 2 * edge) / (barsB - 1),
                 dy = (h - 2 * edge) / (barsH - 1);
    for (int i = 0; i < barsB; ++i) {
        out.push_back({z0 + dz * i, y0, area});
        out.push_back({z0 + dz * i, -y0, area});
    }
    for (int i = 1; i + 1 < barsH; ++i) {
        out.push_back({z0, y0 + dy * i, area});
        out.push_back({-z0, y0 + dy * i, area});
    }
    return out;
}

std::vector<SteelBar> barsOf(const Lance& l, double cover) {
    if (!l.bars()) return {};
    if (l.shape == ColumnShape::Rectangle) return columnBars(l.b, l.h, cover, l.phiStirrup, l.phi, l.barsB, l.barsH);
    std::vector<SteelBar> out;
    const double edge = cover + l.phiStirrup + l.phi / 2, area = barArea(l.phi);
    if (l.shape == ColumnShape::Circle) {
        for (int i = 0; i < l.barsB; ++i) {
            const double a = 2 * std::numbers::pi * i / l.barsB;
            out.push_back({(l.b / 2 - edge) * std::sin(a), (l.b / 2 - edge) * std::cos(a), area});
        }
        return out;
    }
    const auto corner = angleSection(l.b, l.h, l.t).outline.front();
    const auto add = [&](double z, double y) { out.push_back({corner[0] + z, corner[1] + y, area}); };
    for (double across : {edge, l.t - edge}) {
        add(across, edge), add(across, l.t - edge);
        for (int i = 1; i <= l.barsH - 2; ++i) add(across, l.t - edge + (l.h - l.t) * i / (l.barsH - 2));
        for (int i = 1; i <= l.barsB - 2; ++i) add(l.t - edge + (l.b - l.t) * i / (l.barsB - 2), across);
    }
    return out;
}

std::vector<std::array<std::array<double, 2>, 2>> tiesOf(const Lance& l, double cover) {
    std::vector<std::array<std::array<double, 2>, 2>> out;
    if (!l.bars() || l.shape == ColumnShape::Circle) return out;
    const double edge = cover + l.phiStirrup + l.phi / 2, inset = cover + l.phiStirrup / 2;
    const bool angle = l.shape == ColumnShape::Angle;
    const std::array<double, 2> corner = angle ? angleSection(l.b, l.h, l.t).outline.front()
                                               : std::array<double, 2>{-l.b / 2, -l.h / 2};
    const auto side = [&](double whole, double across, int count, bool along) {
        // Cantos do estribo entre os quais ficam as barras.
        const double from = angle ? l.t - edge : edge, free = whole - edge - from;
        for (int i = 1; i + 1 < count; ++i) {
            if (!needsTie(free, l.phiStirrup, count, i)) continue;
            const double x = from + free * i / (count - 1);
            if (along) out.push_back({{{corner[0] + x, corner[1] + inset}, {corner[0] + x, corner[1] + across - inset}}});
            else out.push_back({{{corner[0] + inset, corner[1] + x}, {corner[0] + across - inset, corner[1] + x}}});
        }
    };
    side(l.b, angle ? l.t : l.h, l.barsB - (angle ? 1 : 0), true);
    side(l.h, angle ? l.t : l.b, l.barsH - (angle ? 1 : 0), false);
    return out;
}

Section2d sectionOf(const Lance& l, double cover, double strip) {
    Section2d out = l.shape == ColumnShape::Circle  ? circleSection(l.b)
                    : l.shape == ColumnShape::Angle ? angleSection(l.b, l.h, l.t)
                                                    : rectangleSection(l.b, l.h);
    if (!(strip > 0)) {
        out.bars = barsOf(l, cover);
        return out;
    }
    // Faixa: a parte do aço das duas faces grandes que cabe a ela, uniforme.
    const bool tall = l.h > l.b;
    const double thick = std::min(l.b, l.h), length = std::max(l.b, l.h);
    const double at = thick / 2 - cover - l.phiStirrup - l.phi / 2;
    const double face = std::max(l.barsB, l.barsH) * barArea(l.phi) * strip / length;
    out = tall ? rectangleSection(thick, strip) : rectangleSection(strip, thick);
    for (double way : {-1.0, 1.0})
        for (double along : {-strip / 4, strip / 4})
            out.bars.push_back(tall ? SteelBar{way * at, along, face / 2} : SteelBar{along, way * at, face / 2});
    return out;
}

std::string sizeText(const Lance& l) {
    const auto cm = [](double v) { return fixed(v * 100, std::abs(v * 100 - std::round(v * 100)) < 1e-6 ? 0 : 1); };
    if (l.shape == ColumnShape::Circle) return "D " + cm(l.b);
    if (l.shape == ColumnShape::Angle) return "L " + cm(l.b) + " × " + cm(l.h) + " × " + cm(l.t);
    return cm(l.b) + " × " + cm(l.h);
}

bool columnShape(const std::string& shape) {
    return shape == "rectangle" || shape == "square" || shape == "circle" || shape == "l";
}

std::vector<ElementId> columnThrough(const StructuralModel& m, ElementId element) {
    std::vector<ElementId> out{element};
    if (!m.elements().count(element) || !m.vertical(element)) return out;
    for (std::size_t i = 0; i < out.size(); ++i) {
        const auto& from = m.elements().at(out[i]);
        for (const auto& [id, e] : m.elements()) {
            const bool touches = e.start == from.start || e.start == from.end || e.end == from.start || e.end == from.end;
            if (!touches || !m.vertical(id) || m.detailOf(id) || !e.section ||
                std::count(out.begin(), out.end(), id))
                continue;
            if (columnShape(m.sections().at(e.section).shape)) out.push_back(id);
        }
    }
    return out;
}

std::string checkColumn(const StructuralModel& m, std::vector<ElementId>& elements) {
    if (elements.empty()) return "Selecione as barras do pilar.";
    for (ElementId id : elements) {
        if (!m.elements().count(id)) return "Uma barra do detalhamento não existe mais.";
        if (!m.vertical(id)) return "Só pilares verticais são detalhados (há viga ou barra inclinada).";
    }
    const auto low = [&](ElementId id) {
        return std::min(zOf(m, m.elements().at(id).start), zOf(m, m.elements().at(id).end));
    };
    std::sort(elements.begin(), elements.end(), [&](ElementId a, ElementId b) { return low(a) < low(b); });
    elements.erase(std::unique(elements.begin(), elements.end()), elements.end());
    const auto first = m.point3d(m.elements().at(elements.front()).start);
    for (std::size_t i = 0; i < elements.size(); ++i) {
        const auto& e = m.elements().at(elements[i]);
        const auto at = m.point3d(e.start);
        if (std::hypot(at.x - first.x, at.y - first.y) > 1e-6)
            return "As barras selecionadas não estão no mesmo prumo: detalhe um pilar de cada vez.";
        if (i > 0) {
            const auto& below = m.elements().at(elements[i - 1]);
            const NodeId top = upward(m, elements[i - 1]) ? below.end : below.start;
            const NodeId bottom = upward(m, elements[i]) ? e.start : e.end;
            if (top != bottom) return "As barras selecionadas não formam um pilar contínuo.";
        }
        if (!e.section) return "Defina a seção das barras antes de detalhar.";
        const auto& s = m.sections().at(e.section);
        if (!columnShape(s.shape))
            return "O detalhamento de pilar exige seção Retangular, Quadrada, Circular ou L, com as medidas.";
        if (s.shape == "l" && upward(m, elements[i]) != upward(m, elements.front()))
            return "As barras do pilar em L foram desenhadas em sentidos opostos, e a aba muda de lado: desenhe todas "
                   "de baixo para cima.";
        if (!sections::compute(s.shape, s.dimensions)) return "A seção está sem as medidas.";
    }
    return {};
}

double tieTop(ColumnDesign& design, double area) {
    if (design.lances.empty() || area <= 0) return 0;
    constexpr double kZone = 0.15, kStep = 0.05;  // três estribos nos 15 cm de cima
    Lance& l = design.lances.back();
    const auto enough = [&](double phi) { return 3 * 2 * barArea(phi) >= area * (1 - 1e-9); };
    if (!enough(l.phiStirrup)) {
        for (double phi : stirrupDiameters())
            if (phi > l.phiStirrup && enough(phi)) return phi;
        return -1;
    }
    if (l.spacing > kStep + kTolerance && l.stirrups > 0) {
        const double each = l.stirrupMass / l.stirrups, before = l.stirrupMass;
        l.closeTop = std::max(l.closeTop, std::min(kZone, l.length() / 2)), l.closeSpacing = l.closeSpacing > 0 ? std::min(l.closeSpacing, kStep) : kStep;
        const double tight = l.closeBase + l.closeTop;
        l.stirrups = static_cast<int>(std::floor((l.length() - tight) / l.spacing + 1e-6)) + static_cast<int>(std::ceil(l.closeBase / l.closeSpacing - 1e-6)) +
                     static_cast<int>(std::ceil(l.closeTop / l.closeSpacing - 1e-6)) + 1;
        l.stirrupMass = l.stirrups * each;
        design.stirrupMass += l.stirrupMass - before;
    }
    design.notes.push_back("Estribos φ" + fixed(l.phiStirrup * 1000, 1) + " a cada " + fixed(std::min(l.spacing, kStep) * 100, 0) + " cm nos 15 cm de cima: eles seguram a borda do concreto contra a força horizontal da ligação de aço que assenta aqui.");
    return 0;
}

ColumnDesign designColumn(const StructuralModel& m, const std::vector<LoadCase<solver::Results>>& cases,
                          const BeamDetail& detail) {
    ColumnDesign out = designFrom(m, cases, detail, [](const solver::Piece& piece, double s) {
        return Point{piece.axial(s), piece.moment(s), 0};
    });
    globalNote(cases, out);
    if (out.errors.empty())
        out.notes.push_back("Estrutura plana: fora do plano do desenho valem só os momentos mínimos e a 2ª ordem, com "
                            "o mesmo comprimento de flambagem.");
    return out;
}

ColumnDesign designColumn(const StructuralModel& m, const std::vector<LoadCase<solver::Results3d>>& cases,
                          const BeamDetail& detail) {
    using solver::Effort;
    ColumnDesign out = designFrom(m, cases, detail, [](const solver::Piece3d& piece, double s) {
        return Point{piece.at(Effort::Axial, s), piece.at(Effort::MomentZ, s), piece.at(Effort::MomentY, s)};
    });
    globalNote(cases, out);
    double torsion = 0;
    for (const auto& c : cases)
        for (const auto& piece : c.results->pieces)
            if (std::count(out.elements.begin(), out.elements.end(), piece.element))
                torsion = std::max(torsion, c.factor * std::abs(piece.at(Effort::Torsion, piece.s0)));
    if (out.errors.empty() && torsion > 1000 * detail.params.gammaF)
        out.notes.push_back("Há torção no pilar (até " + fixed(torsion / 1000, 1) +
                            " kN·m, de cálculo), que o detalhamento não verifica.");
    return out;
}

ColumnDesign designColumn(const StructuralModel& m, const solver::Results& results, const BeamDetail& detail) {
    return designColumn(m, std::vector<LoadCase<solver::Results>>{{&results, detail.params.gammaF, {}}}, detail);
}

ColumnDesign designColumn(const StructuralModel& m, const solver::Results3d& results, const BeamDetail& detail) {
    return designColumn(m, std::vector<LoadCase<solver::Results3d>>{{&results, detail.params.gammaF, {}}}, detail);
}
}
