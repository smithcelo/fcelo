#include "core/concrete/Column.h"

#include "core/concrete/Formulas.h"
#include "core/sections/Shapes.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

namespace viga::concrete {
namespace {
using model::ElementId;
using model::NodeId;
using model::StructuralModel;

constexpr double kTolerance = 1e-6;
const int kMostPerFace = 12;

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
        if (!along.empty()) {
            const Point& last = along.back().second;
            const Point& next = own.front().second;
            signH = last.mh * next.mh < 0 ? -1 : 1;
            signB = last.mb * next.mb < 0 ? -1 : 1;
        }
        for (auto& [z, q] : own) {
            q.mh *= signH, q.mb *= signB;
            along.push_back({z, q});
        }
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
    const double smallest = std::min(l.b, l.h);
    const double clear = std::max({0.020, phi, 1.2 * p.aggregate});
    const double farthest = std::min(2 * smallest, 0.40);
    const auto fits = [&](double side, int count) {
        const double free = side - 2 * (p.cover + stirrup);
        if (free < count * phi + (count - 1) * clear - kTolerance) return false;
        return (free - phi) / (count - 1) <= farthest + kTolerance;
    };
    std::vector<Arrangement> out;
    for (int nb = 2; nb <= kMostPerFace; ++nb) {
        if (fixedB && nb != fixedB) continue;
        if (!fits(l.b, nb)) continue;
        for (int nh = 2; nh <= kMostPerFace; ++nh) {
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

// Barras de um lado que ficam a mais de 20 φt dos cantos pedem gancho.
int unprotected(double side, double cover, double stirrup, double phi, int count) {
    const double free = side - 2 * (cover + stirrup) - phi;
    int out = 0;
    for (int i = 1; i + 1 < count; ++i) {
        // Cada canto protege até duas barras a no máximo 20 φt dele.
        const double x = free * i / (count - 1);
        if (std::min(x, free - x) > 20 * stirrup + kTolerance || std::min(i, count - 1 - i) > 2) ++out;
    }
    return out;
}

void dress(const Params& p, Lance& l, const Arrangement& a, double phi, bool last) {
    l.barsB = a.b, l.barsH = a.h, l.phi = phi;
    l.phiStirrup = stirrupFor(p, phi);
    l.steelArea = a.area;
    l.rho = a.area / (l.b * l.h);
    const double smallest = std::min(l.b, l.h);
    l.spacing = std::floor(std::min({0.20, smallest, 12 * phi}) * 100 + 1e-6) / 100;
    l.stirrups = static_cast<int>(std::floor(l.length() / l.spacing + 1e-6)) + 1;
    const int inB = unprotected(l.b, p.cover, l.phiStirrup, phi, a.b);
    const int inH = unprotected(l.h, p.cover, l.phiStirrup, phi, a.h);
    l.crossties = inB + inH;
    // Traspasse no pé do lance seguinte (9.5.2.3); no último, dobra no topo.
    l.lap = last ? 0 : std::ceil(std::max({anchorageLength(p, phi, true), 15 * phi, 0.20}) * 20 - 1e-6) / 20;
    l.barLength = l.length() + (last ? 12 * phi : l.lap);
    l.mass = l.bars() * l.barLength * barMass(phi);
    const double hook = std::max(10 * l.phiStirrup, 0.07);
    const double closed = 2 * (l.b - 2 * p.cover + l.h - 2 * p.cover) + 2 * hook;
    l.stirrupLength = closed;
    l.tieCount = {inB, inH};
    l.tieLength = {l.h - 2 * p.cover + 2 * hook, l.b - 2 * p.cover + 2 * hook};
    const double ties = inB * l.tieLength[0] + inH * l.tieLength[1];
    l.stirrupMass = l.stirrups * (closed + ties) * barMass(l.phiStirrup);
}

// Tira os casos que outro cobre: mesmo lugar, quase a mesma normal e momentos
// iguais ou maiores. Com muitas combinações sobram poucos.
void prune(std::vector<ColumnCase>& cases) {
    std::stable_sort(cases.begin(), cases.end(),
                     [](const ColumnCase& a, const ColumnCase& b) { return a.mh + a.mb > b.mh + b.mb; });
    std::vector<ColumnCase> kept;
    for (const auto& c : cases) {
        const bool covered = std::any_of(kept.begin(), kept.end(), [&](const ColumnCase& k) {
            return k.name == c.name && std::abs(k.n - c.n) <= 0.005 * std::max(std::abs(k.n), 1000.0) &&
                   c.mh <= k.mh * 1.001 + 1 && c.mb <= k.mb * 1.001 + 1;
        });
        if (!covered) kept.push_back(c);
    }
    cases = std::move(kept);
}

// Ordem de apresentação: base, topo e meio.
void sortCases(std::vector<ColumnCase>& cases) {
    const auto place = [](const std::string& name) { return name == "base" ? 0 : name == "topo" ? 1 : 2; };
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
    double worst = 0;
    for (std::size_t i = 0; i < l.cases.size(); ++i) {
        auto& c = l.cases[i];
        c.ratio = symmetricRatio(p, section, c.n, c.mh, c.mb);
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
    const double smallest = std::min(l.b, l.h);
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
    if (all.empty()) {
        reason = "as barras não cabem na seção com os espaçamentos da norma";
        return false;
    }
    const double most = 0.04 * l.b * l.h;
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

    // Lances: separados onde há viga, outra barra ou apoio, ou a seção muda.
    const auto joint = [&](NodeId node, ElementId below, ElementId above) {
        if (m.supports().count(node)) return true;
        for (const auto& [id, e] : m.elements())
            if (id != below && id != above && (e.start == node || e.end == node)) return true;
        return m.elements().at(below).section != m.elements().at(above).section;
    };
    const auto topNode = [&](ElementId id) {
        const auto& e = m.elements().at(id);
        return upward(m, id) ? e.end : e.start;
    };
    const auto bottomNode = [&](ElementId id) {
        const auto& e = m.elements().at(id);
        return upward(m, id) ? e.start : e.end;
    };
    std::vector<std::vector<ElementId>> spans;
    for (std::size_t i = 0; i < out.elements.size(); ++i) {
        if (spans.empty() || joint(bottomNode(out.elements[i]), out.elements[i - 1], out.elements[i]))
            spans.emplace_back();
        spans.back().push_back(out.elements[i]);
    }
    out.base = zOf(m, bottomNode(out.elements.front()));
    // Topo solto (sem viga nem apoio): pilar em balanço.
    bool freeTop = !m.supports().count(topNode(out.elements.back()));
    for (const auto& [id, e] : m.elements())
        if (id != out.elements.back() && (e.start == topNode(out.elements.back()) || e.end == topNode(out.elements.back())))
            freeTop = false;

    if (cases.empty()) {
        out.errors.push_back("Não há resultados para este pilar: calcule a estrutura.");
        return out;
    }
    for (const auto& c : cases) out.combinations.push_back(c.name);
    bool slender = false, reduced = false;
    for (std::size_t n = 0; n < spans.size(); ++n) {
        Lance l;
        l.elements = spans[n];
        const auto& section = m.sections().at(m.elements().at(l.elements.front()).section);
        l.b = section.dimensions.front();
        l.h = section.shape == "square" ? l.b : section.dimensions.at(1);
        l.z0 = zOf(m, bottomNode(l.elements.front()));
        l.z1 = zOf(m, topNode(l.elements.back()));
        l.cantilever = freeTop && spans.size() == 1;
        l.le = l.cantilever ? 2 * l.length() : l.length();
        const double smallest = std::min(l.b, l.h), largest = std::max(l.b, l.h);
        const std::string where = spans.size() > 1 ? "Lance " + std::to_string(n + 1) + ": " : std::string();
        if (smallest < 0.14 - kTolerance) {
            out.errors.push_back(where + "menor lado com " + fixed(smallest * 100, 1) +
                                 " cm: a NBR 6118 não admite pilar com menos de 14 cm.");
            return out;
        }
        if (smallest < 0.19 - kTolerance) l.gammaN = 1.95 - 0.05 * smallest * 100, reduced = true;
        if (l.b * l.h < 0.036 - 1e-9)
            out.failures.push_back(where + "a seção tem menos de 360 cm², o mínimo da norma.");
        if (largest > 5 * smallest + kTolerance)
            out.failures.push_back(where + "um lado passa de 5 vezes o outro (pilar-parede), não coberto.");

        // Esforços de cálculo, uma combinação de cada vez.
        const double fc = fcd(p), ac = l.b * l.h;
        double slenderest = 0;
        for (std::size_t k = 0; k < cases.size(); ++k) {
            const int index = static_cast<int>(k);
            const double factor = cases[k].factor * l.gammaN;
            const Efforts e = effortsOf(m, *cases[k].results, l.elements, sample);
            const Point bottom = e.bottom, top = e.top, middle = e.middle;
            const double alongH = e.mh, alongB = e.mb;
            LanceEfforts own;
            own.nBase = -bottom.n * factor, own.nTop = -top.n * factor;
            own.nMax = std::max(0.0, -e.nMin * factor);
            const double nu = own.nMax / (ac * fc);
            for (int axis = 0; axis < 2; ++axis) {
                ColumnDirection& d = own.direction[static_cast<std::size_t>(axis)];
                d.side = axis == 0 ? l.h : l.b;
                const double mBase = (axis == 0 ? bottom.mh : bottom.mb) * factor;
                const double mTop = (axis == 0 ? top.mh : top.mb) * factor;
                const double mMiddle = (axis == 0 ? middle.mh : middle.mb) * factor;
                const double along = (axis == 0 ? alongH : alongB) * factor;
                d.base = std::abs(mBase), d.top = std::abs(mTop);
                d.minimum = own.nMax * (0.015 + 0.03 * d.side);
                d.alphaB = alphaB(mBase, mTop, mMiddle, along, d.minimum, l.cantilever);
                d.lambda = l.le * std::sqrt(12.0) / d.side;
                const double e1 = own.nMax > 1 ? std::max(d.base, d.top) / own.nMax : 0;
                d.lambda1 = std::clamp((25 + 12.5 * e1 / d.side) / d.alphaB, 35.0, 90.0);
                if (d.lambda > d.lambda1 + 1e-9 && own.nMax > 1) {
                    const double curvature = 0.005 / (d.side * std::max(nu + 0.5, 1.0));
                    d.second = own.nMax * l.le * l.le / 10 * curvature;
                    slender = true;
                }
                if (own.nMax > 0.1 * ac * fc) slenderest = std::max(slenderest, d.lambda);
            }
            // Casos: nas pontas, o mínimo vale em uma direção de cada vez; no meio
            // entra a 2ª ordem.
            const auto& H = own.direction[0];
            const auto& B = own.direction[1];
            const auto end = [&](const char* name, double force, double mh, double mb) {
                const double compression = std::max(force, 0.0);
                const double minH = compression * (0.015 + 0.03 * H.side),
                             minB = compression * (0.015 + 0.03 * B.side);
                l.cases.push_back({name, force, std::max(mh, minH), mb, 0, index});
                l.cases.push_back({name, force, mh, std::max(mb, minB), 0, index});
            };
            end("base", own.nBase, H.base, B.base);
            end("topo", own.nTop, H.top, B.top);
            // A 2ª ordem entra na direção do momento mínimo do caso e nas que têm
            // momento de 1ª ordem de verdade.
            const auto middleMoment = [&](const ColumnDirection& d, bool minimum, double along) {
                double first = std::max(d.base, d.top);
                if (minimum) first = std::max(first, d.minimum);
                else if (first <= 0.1 * d.minimum && along <= 0.1 * d.minimum) return first;
                const double inside = std::max(d.alphaB * first, along);
                return std::max(inside + d.second, first);
            };
            const double inH = alongH * factor > 1.05 * std::max(H.base, H.top) ? alongH * factor : 0;
            const double inB = alongB * factor > 1.05 * std::max(B.base, B.top) ? alongB * factor : 0;
            const double nMid = std::max(own.nMax, 0.0);
            l.cases.push_back({"meio", nMid, middleMoment(H, true, inH), middleMoment(B, false, inB), 0, index});
            l.cases.push_back({"meio", nMid, middleMoment(H, false, inH), middleMoment(B, true, inB), 0, index});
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
        if (cases.size() > 1) prune(l.cases);
        govern(l);
        l.minimumArea = std::max(0.15 * l.nMax / fyd(p), 0.004 * ac);
        out.lances.push_back(std::move(l));
    }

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
            const double phi = p.phiBottom > 0 ? p.phiBottom : std::min(0.025, std::floor(std::min(l.b, l.h) / 8 * 1000) / 1000);
            double diameter = 0.010;
            for (double d : barDiameters())
                if (d <= phi + kTolerance) diameter = std::max(diameter, d);
            const auto all = arrangements(p, l, diameter, stirrupFor(p, diameter), detail.barsB, detail.barsH);
            const Arrangement* largest = nullptr;
            for (const auto& a : all)
                if (a.area <= 0.04 * l.b * l.h + 1e-9) largest = &a;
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
    for (const auto& l : out.lances)
        if (l.phi > 0 && p.phiStirrup > 0 && p.phiStirrup < std::max(0.005, l.phi / 4) - kTolerance) {
            out.failures.push_back("Estribo de " + millimetres(p.phiStirrup) + " mm fino demais para barra de " +
                                   millimetres(l.phi) + " mm (mínimo φ/4).");
            break;
        }

    out.notes.push_back("Pilar-padrão com curvatura aproximada (NBR 6118, 15.8.3.3.2), comprimento de flambagem "
                        "igual à distância entre os pavimentos (em balanço, o dobro). A Emenda 1:2026 não foi "
                        "incorporada.");
    if (slender) out.notes.push_back("Há lance esbelto (λ > λ1): o momento de 2ª ordem local foi somado.");
    if (reduced)
        out.notes.push_back("Menor lado abaixo de 19 cm: esforços majorados por γn = 1,95 − 0,05·b (13.2.3).");
    out.notes.push_back("Traspasse das barras no pé de cada pavimento, calculado com a ancoragem básica em boa "
                        "aderência; no último, dobra de 12φ no topo. Arranques da fundação não são detalhados.");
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

Section2d sectionOf(const Lance& l, double cover) {
    Section2d out = rectangleSection(l.b, l.h);
    out.bars = columnBars(l.b, l.h, cover, l.phiStirrup, l.phi, l.barsB, l.barsH);
    return out;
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
            const auto& shape = m.sections().at(e.section).shape;
            if (shape == "rectangle" || shape == "square") out.push_back(id);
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
        if (s.shape != "rectangle" && s.shape != "square")
            return "O detalhamento de pilar exige seção Retangular ou Quadrada, com as medidas.";
        if (!sections::compute(s.shape, s.dimensions)) return "A seção está sem as medidas.";
    }
    return {};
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
