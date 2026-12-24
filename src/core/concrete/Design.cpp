#include "core/concrete/Design.h"

#include "core/concrete/Formulas.h"
#include "core/concrete/Schedule.h"
#include "core/concrete/Section.h"
#include "core/materials/Presets.h"
#include "core/results/Checks.h"
#include "core/sections/Shapes.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <map>
#include <numbers>
#include <optional>

namespace viga::concrete {
namespace {
using model::ElementId;
using model::StructuralModel;

constexpr double kStep = 0.02;       // distância máxima entre estações (m)
constexpr double kHanger = 0.008;    // porta-estribos
constexpr double kStock = 12.0;      // comprimento comercial das barras (m)
constexpr double kShortZone = 0.5;   // zona de estribos mais curta que se mantém (m)
const double kSpacings[] = {0.30, 0.25, 0.20, 0.175, 0.15, 0.125, 0.10, 0.09, 0.08, 0.07};

std::string fixed(double value, int places) {
    char text[64];
    std::snprintf(text, sizeof text, "%.*f", places, value);
    for (char* c = text; *c; ++c)
        if (*c == '.') *c = ',';
    return text;
}
std::string millimetres(double diameter) {
    const double mm = diameter * 1000;
    return fixed(mm, std::abs(mm - std::round(mm)) < 1e-6 ? 0 : 1);
}

// Esforços de cálculo de uma combinação em um ponto.
struct Acting {
    double m = 0, v = 0, n = 0;
    double t = 0, my = 0;  // torção e momento lateral (3D)
};

// Envoltória em um ponto da viga (valores de cálculo), com a combinação que manda.
struct Sample {
    double x = 0;
    double high = 0, low = 0;    // maior e menor momento (0 se não troca de sinal)
    double v = 0;                // o maior em módulo, com sinal
    double vHigh = 0, vLow = 0;
    double n = 0, tension = 0;   // n: o maior em módulo; tension: a maior tração
    double t = 0, my = 0;        // em módulo
    int highCase = 0, lowCase = 0, shearCase = 0;
    std::vector<Acting> cases;   // um por combinação
    double quasi = 0;                      // momentos de serviço
    double crackHigh = 0, crackLow = 0;
    double largest() const { return std::max(std::abs(high), std::abs(low)); }
    void add(const Acting& a) {
        const int index = static_cast<int>(cases.size());
        if (index == 0 || a.m > high) high = a.m, highCase = index;
        if (index == 0 || a.m < low) low = a.m, lowCase = index;
        if (index == 0 || std::abs(a.v) > std::abs(v)) v = a.v, shearCase = index;
        vHigh = index == 0 ? a.v : std::max(vHigh, a.v);
        vLow = index == 0 ? a.v : std::min(vLow, a.v);
        if (index == 0 || std::abs(a.n) > std::abs(n)) n = a.n;
        tension = std::max(tension, a.n);
        t = std::max(t, std::abs(a.t));
        my = std::max(my, std::abs(a.my));
        cases.push_back(a);
    }
};

struct Geometry {
    double length = 0, bw = 0, h = 0;
    double bf = 0, hf = 0;   // mesa (bf = bw em seção retangular)
    bool flangeTop = true;
    double beff = 0;         // largura colaborante
    double area = 0, inertia = 0, yBottom = 0, yTop = 0;
    bool flanged() const { return bf > bw * (1 + 1e-9); }
    double box() const { return std::max(bf, bw); }
};

// Torção em cada estação (valores de cálculo).
struct Twist {
    double td = 0;
    double leg = 0;   // A90/s por ramo externo (m²/m)
    double asl = 0;   // armadura longitudinal total (m²)
};

// Flexão composta: confere cada estação com as barras ali ancoradas. Calcula a
// cada poucos pontos, nos picos e onde as barras mudam; entre eles vale o maior.
// Onde a compressão é alta somam-se o momento mínimo e a 2ª ordem local, como
// em pilar, com o vão como comprimento de flambagem. Devolve a maior esbeltez
// desses trechos.
double checkCombined(const Params& p, const Geometry& g, const std::vector<Sample>& samples, Design& out) {
    double slenderest = 0;
    const auto spanAt = [&](double x) {
        double from = 0, to = g.length;
        for (double s : out.supports) {
            if (s <= x + 1e-6) from = std::max(from, s);
            if (s >= x - 1e-6) to = std::min(to, s);
        }
        if (to - from < 1e-6) to = g.length, from = 0;
        return out.supports.size() < 2 ? 2 * g.length : to - from;
    };
    Section2d section;
    const double yc = g.yBottom, bw = g.bw / 2, be = g.beff / 2;
    if (!g.flanged()) {
        section.outline = {{-bw, -yc}, {bw, -yc}, {bw, g.h - yc}, {-bw, g.h - yc}};
    } else if (g.flangeTop) {
        const double under = g.h - g.hf - yc;
        section.outline = {{-bw, -yc},      {bw, -yc},   {bw, under},  {be, under},
                           {be, g.h - yc}, {-be, g.h - yc}, {-be, under}, {-bw, under}};
    } else {
        const double over = g.hf - yc;
        section.outline = {{-be, -yc},      {be, -yc},      {be, over},  {bw, over},
                           {bw, g.h - yc}, {-bw, g.h - yc}, {-bw, over}, {-be, over}};
    }
    auto& stations = out.stations;
    std::vector<std::vector<const Bar*>> present(stations.size());
    for (std::size_t i = 0; i < stations.size(); ++i)
        for (const auto& bar : out.bars)
            if (stations[i].x >= bar.effective0 - 1e-9 && stations[i].x <= bar.effective1 + 1e-9)
                present[i].push_back(&bar);
    const auto peak = [&](std::size_t i, double Station::* value) {
        const double here = std::abs(stations[i].*value);
        return here > std::abs(stations[i - 1].*value) + 1e-9 && here >= std::abs(stations[i + 1].*value);
    };
    std::vector<double> ratio(stations.size(), -1);
    for (std::size_t i = 0; i < stations.size(); ++i) {
        const bool edge = i == 0 || i + 1 == stations.size();
        const bool wanted = edge || i % 5 == 0 || present[i] != present[i - 1] || present[i] != present[i + 1] ||
                            peak(i, &Station::mdMax) || peak(i, &Station::mdMin) || peak(i, &Station::nd) ||
                            peak(i, &Station::myd);
        if (!wanted) continue;
        Station& st = stations[i];
        section.bars.clear();
        for (const Bar* bar : present[i]) {
            double area = barArea(bar->diameter);
            // A parte reservada à torção não conta para a flexão.
            if (bar->face == Face::Bottom && st.steelBottom > 0)
                area *= std::max(0.0, st.steelBottom - st.torsionBottom) / st.steelBottom;
            if (bar->face == Face::Top && st.steelTop > 0)
                area *= std::max(0.0, st.steelTop - st.torsionTop) / st.steelTop;
            section.bars.push_back({bar->across - g.box() / 2, bar->height - yc, area});
        }
        // Momentos resistentes mostrados: os menores entre a maior tração e a maior
        // compressão do ponto.
        double most = -1e30, least = 1e30;  // compressão positiva
        for (const Acting& q : samples[i].cases) most = std::max(most, -q.n), least = std::min(least, -q.n);
        bool started = false;
        for (double n : {most, least}) {
            if (started && n == most) break;
            const auto limits = interaction(p, section, n, 2);
            const double up = limits.empty() ? 0 : std::max(limits[0][0], 0.0);
            const double down = limits.empty() ? 0 : std::max(-limits[1][0], 0.0);
            st.mrdPositive = started ? std::min(st.mrdPositive, up) : up;
            st.mrdNegative = started ? std::min(st.mrdNegative, down) : down;
            started = true;
        }
        const double length = spanAt(st.x);
        // O contorno só depende da normal: vale para todas as combinações do ponto.
        const InteractionTable table(p, section, least, most, 72);
        std::vector<std::size_t> kept;  // combinações quase iguais contam uma vez
        for (std::size_t c = 0; c < samples[i].cases.size(); ++c) {
            const Acting& q = samples[i].cases[c];
            const bool covered = std::any_of(kept.begin(), kept.end(), [&](std::size_t k) {
                const Acting& o = samples[i].cases[k];
                return std::abs(q.n - o.n) <= 0.005 * std::max(std::abs(o.n), 1000.0) && q.m * o.m >= 0 &&
                       std::abs(q.m) <= std::abs(o.m) * 1.001 + 1 && std::abs(q.my) <= std::abs(o.my) * 1.001 + 1;
            });
            if (covered) continue;
            kept.push_back(c);
            const double n = -q.n;  // compressão positiva
            double value = 0;
            if (n <= 0.1 * g.area * fcd(p)) {
                value = contourRatio(table.at(n), q.m, q.my);
            } else {
                const auto contour = table.at(n);
                const double nu = n / (g.area * fcd(p));
                const auto eccentricity = [&](double side) {
                    const double slenderness = length * std::sqrt(12.0) / side;
                    slenderest = std::max(slenderest, slenderness);
                    const double second =
                        slenderness > 35 ? length * length / 10 * 0.005 / (side * std::max(nu + 0.5, 1.0)) : 0;
                    return std::pair{n * (0.015 + 0.03 * side), n * second};
                };
                // Um mínimo de cada vez, como no pilar.
                const auto [minimumH, secondH] = eccentricity(g.h);
                const auto [minimumB, secondB] = eccentricity(g.bw);
                const double sign = q.m < 0 ? -1 : 1;
                value = std::max(
                    contourRatio(contour, sign * (std::max(std::abs(q.m), minimumH) + secondH), q.my),
                    contourRatio(contour, q.m, std::max(std::abs(q.my), minimumB) + secondB));
            }
            if (value <= ratio[i]) continue;
            ratio[i] = value;
            st.md = q.m, st.nd = q.n, st.myd = q.my, st.momentCase = static_cast<int>(c);
        }
    }
    double before = 0;
    std::vector<double> previous(stations.size(), 0);
    for (std::size_t i = 0; i < stations.size(); ++i) previous[i] = before = ratio[i] >= 0 ? ratio[i] : before;
    double after = 0;
    std::size_t next = stations.size();
    for (std::size_t i = stations.size(); i-- > 0;) {
        if (ratio[i] >= 0) after = ratio[i], next = i;
        stations[i].combined = ratio[i] >= 0 ? ratio[i] : std::max(previous[i], after);
        // Os momentos resistentes traçados acompanham o ponto calculado mais próximo.
        if (ratio[i] < 0 && next < stations.size()) {
            stations[i].mrdPositive = stations[next].mrdPositive;
            stations[i].mrdNegative = stations[next].mrdNegative;
        }
    }
    return slenderest;
}

// Uma face (inferior ou superior) armada com uma bitola.
struct Layout {
    std::vector<Bar> bars;
    std::vector<double> required;  // m² por estação
    Option option;
    double d = 0;                  // altura útil no ponto mais armado
    std::vector<double> pressed;   // m² comprimidos que pede à outra face, por estação
};

int ceilCount(double area, double bar) { return static_cast<int>(std::ceil(area / bar - 1e-9)); }

// Posição das barras de uma camada: primeiro os cantos, depois para dentro.
std::vector<double> acrossPositions(int count, double inner, double bw) {
    if (count == 1) return {bw / 2};
    std::vector<double> slots(count), out;
    for (int i = 0; i < count; ++i) slots[i] = inner + (bw - 2 * inner) * i / (count - 1);
    for (int left = 0, right = count - 1; left <= right; ++left, --right) {
        out.push_back(slots[left]);
        if (left != right) out.push_back(slots[right]);
    }
    return out;
}

// Diagrama deslocado: em cada ponto vale o maior momento a até al de distância.
std::vector<double> shifted(const std::vector<Sample>& s, double al, bool positive) {
    std::vector<double> out(s.size(), 0);
    std::size_t first = 0;
    for (std::size_t i = 0; i < s.size(); ++i) {
        while (s[first].x < s[i].x - al - 1e-9) ++first;
        for (std::size_t j = first; j < s.size() && s[j].x <= s[i].x + al + 1e-9; ++j)
            out[i] = std::max(out[i], positive ? s[j].high : -s[j].low);
    }
    return out;
}

struct Context {
    const Params& p;
    const std::vector<Sample>& samples;
    const Geometry& g;
    const std::vector<double>& torsion;  // m² por estação, em cada face (inferior e superior)
    double phiStirrup;
    double shift;       // al
    double endShear;    // maior Vd nas extremidades apoiadas
    double noise;       // momento desprezível (N·m)
    bool combined;      // normal alta ou momento lateral: flexão composta
    std::array<double, 2> extra;  // aço a mais, embaixo e em cima, pelas fissuras
    // Armadura dupla: o que a outra face pede de aço comprimido em cada estação, e a
    // distância do centro das barras de cada face à borda.
    std::array<std::vector<double>, 2> pressed;
    std::array<double, 2> edge;
};

Layout layout(const Context& c, Face face, double phi) {
    Layout out;
    out.option.diameter = phi;
    const Params& p = c.p;
    const double bw = c.g.bw, h = c.g.h, length = c.g.length;
    const bool bottom = face == Face::Bottom;
    // A mesa comprime quando está do lado oposto à face armada; quando está do
    // mesmo lado, as barras podem se espalhar por ela.
    const Flange compressed =
        c.g.flanged() && bottom == c.g.flangeTop ? Flange{c.g.beff, c.g.hf} : Flange{};
    const bool spread = p.flangeBars && c.g.flanged() && bottom != c.g.flangeTop;
    const std::size_t own = bottom ? 0 : 1, other = 1 - own;
    const auto& pressed = c.pressed[own];
    const bool carries = std::any_of(pressed.begin(), pressed.end(), [](double a) { return a > 0; });
    // Em cima, as barras comprimidas vão nos cantos e servem também de porta-estribos.
    const double area = barArea(phi), hangerDiameter = carries ? phi : std::min(kHanger, phi),
                 hanger = barArea(hangerDiameter);
    const double gap = std::max({0.02, phi, 1.2 * p.aggregate});
    const double rowGap = std::max({0.02, phi, 0.5 * p.aggregate});
    const int inWeb = static_cast<int>(std::floor((bw - 2 * p.cover - 2 * c.phiStirrup + gap) / (phi + gap) + 1e-9));
    // Fora da alma, em cada lado da mesa, cabem mais algumas.
    const double outstand = spread ? (c.g.beff - bw) / 2 : 0;
    const int perSide =
        spread ? std::max(0, static_cast<int>(std::floor((outstand - p.cover + c.phiStirrup) / (phi + gap) + 1e-9))) : 0;
    const int perLayer = inWeb + 2 * perSide;
    if (inWeb < 2) {
        out.option.reason = "não cabem duas barras na largura";
        return out;
    }

    if (carries && phi > 4 * c.phiStirrup + 1e-9) {
        out.option.reason = "barra comprimida pede estribo de pelo menos φ/4";
        return out;
    }
    const auto moments = shifted(c.samples, c.shift, bottom);
    double minimum = minimumRatio(p.fck) * bw * h;
    if (c.g.flanged()) {
        // NBR 6118, 17.3.5.2: Md,mín = 0,8 W0 fctk,sup, e não menos que 0,15% Ac.
        const double w0 = c.g.inertia / (bottom ? c.g.yBottom : c.g.yTop);
        const double steel = requiredSteel(p, bw, h - p.cover - c.phiStirrup - phi / 2,
                                           0.8 * w0 * 1.3 * fctm(p.fck), compressed);
        minimum = std::max(steel, 0.0015 * c.g.area);
    }
    // Altura útil a partir do número de barras; começa com uma camada.
    const double face0 = p.cover + c.phiStirrup + phi / 2;
    double d = h - face0;
    int total = 2, continuous = 2;
    std::vector<int> need;
    for (int iteration = 0; iteration < 8; ++iteration) {
        out.required.assign(c.samples.size(), 0);
        out.pressed.assign(c.samples.size(), 0);
        double largest = 0;
        for (std::size_t i = 0; i < moments.size(); ++i) {
            double moment = moments[i], tension = 0, lateral = 0;
            bool bothFaces = false;  // tração com pequena excentricidade
            if (c.combined) {
                // Tração: momento em relação à armadura tracionada, mais N/fyd. A
                // compressão fica a favor da segurança aqui e é conferida depois.
                tension = c.samples[i].tension;
                lateral = c.samples[i].my / (0.8 * bw * fyd(p));
                if (moment > c.noise) {
                    moment -= tension * (d - (bottom ? c.g.yTop : c.g.yBottom));
                    bothFaces = moment <= c.noise;
                }
            }
            if (moment > c.noise) {
                double steel = requiredSteel(p, bw, d, moment, compressed);
                if (steel < 0 && p.doubleSteel) {
                    const auto both = requiredDouble(p, bw, d, c.edge[other], moment, compressed);
                    steel = both.tension, out.pressed[i] = both.compression;
                }
                if (steel < 0) {
                    out.option.reason = "seção insuficiente para o momento (x/d > 0,45): aumente h ou fck";
                    return out;
                }
                out.required[i] = std::max(steel + tension / fyd(p) + lateral, minimum);
            } else if (c.combined && (tension > 1000 || lateral > 0.2 * minimum)) {
                // As duas faces tracionadas: a normal se reparte pela distância
                // entre as armaduras e o momento puxa mais a sua face.
                const double couple = bothFaces ? moments[i] / (fyd(p) * std::max(2 * d - h, 0.5 * h)) : 0;
                out.required[i] = std::max(tension / (2 * fyd(p)) + couple + lateral, minimum);
            }
            out.required[i] *= c.extra[own];
            if (carries) out.required[i] = std::max(out.required[i], pressed[i]);
            out.required[i] += c.torsion[i];  // a parcela da torção soma-se à da flexão
            largest = std::max(largest, out.required[i]);
        }
        // Barras que seguem até as pontas: pelo menos 1/3 da armadura do vão
        // e o necessário para a força no apoio extremo (al/d · Vd).
        continuous = 2;
        if (bottom) {
            const double support = c.shift / d * c.endShear / fyd(p);
            continuous = std::max({2, ceilCount(largest / 3, area), ceilCount(support, area)});
        }
        need.assign(c.samples.size(), 0);
        total = continuous;
        for (std::size_t i = 0; i < need.size(); ++i) {
            if (bottom) need[i] = out.required[i] > 0 ? ceilCount(out.required[i], area) : 0;
            else need[i] = out.required[i] > 2 * hanger + 1e-12 ? 2 + ceilCount(out.required[i] - 2 * hanger, area) : 0;
            total = std::max(total, need[i]);
        }
        const int layers = (total + perLayer - 1) / perLayer;
        if (layers > 3) {
            out.option.reason = "exigiria mais de três camadas";
            return out;
        }
        // Centro de gravidade no ponto mais armado.
        double sum = 0, weight = 0;
        for (int i = 0; i < total; ++i) {
            const double a = !bottom && i < 2 ? hanger : area;
            sum += a * (face0 + (i / perLayer) * (phi + rowGap));
            weight += a;
        }
        const double next = h - sum / weight;
        if (std::abs(next - d) < 1e-6) break;
        d = std::min(d, next);
    }
    out.d = d;
    const int layers = (total + perLayer - 1) / perLayer;

    // Posições: primeiro dentro da alma (cantos do estribo), depois na mesa.
    std::vector<double> across;
    const double webLeft = (c.g.box() - bw) / 2;
    for (int layer = 0; layer < layers; ++layer) {
        const int count = std::min(perLayer, total - layer * perLayer);
        const int web = std::min(count, inWeb), outside = count - web;
        for (double x : acrossPositions(web, p.cover + c.phiStirrup + phi / 2, bw)) across.push_back(webLeft + x);
        const int sides = (outside + 1) / 2;
        for (int i = 0; i < outside; ++i) {
            const double out_ = (i / 2 + 1) * (outstand - p.cover + c.phiStirrup) / (sides + 0.5);
            across.push_back(i % 2 == 0 ? webLeft - out_ : webLeft + bw + out_);
        }
    }

    const bool good = bottom;  // barras de cima: má aderência (a favor da segurança)
    const auto place = [&](int index, double diameter, double x0, double x1, double e0, double e1) {
        Bar bar;
        bar.face = face;
        bar.diameter = diameter;
        bar.layer = index / perLayer + 1;
        bar.hanger = !bottom && index < 2 && !carries;
        bar.across = across[index];
        const double offset = p.cover + c.phiStirrup + diameter / 2 + (bar.layer - 1) * (phi + rowGap);
        bar.height = bottom ? offset : h - offset;
        bar.x0 = x0;
        bar.x1 = x1;
        bar.hook0 = x0 <= p.cover + 1e-9;
        bar.hook1 = x1 >= length - p.cover - 1e-9;
        bar.effective0 = bar.hook0 ? 0 : e0;
        bar.effective1 = bar.hook1 ? length : e1;
        out.bars.push_back(bar);
    };
    if (p.straightBars) continuous = total;
    for (int i = 0; i < std::min(continuous, total); ++i)
        place(i, !bottom && i < 2 ? hangerDiameter : phi, p.cover, length - p.cover, 0, length);

    // Demais barras: aos pares (a seção fica simétrica e há menos comprimentos para
    // cortar), cada par só onde faz falta, mais a ancoragem.
    const double basic = anchorageLength(p, phi, good);
    const double least = std::max({0.3 * basic, 10 * phi, 0.1});
    for (int j = continuous + 1; j <= total; j += 2) {
        struct Region { double from, to, x0, x1, anchorage; };
        std::vector<Region> regions;
        for (std::size_t i = 0; i < need.size();) {
            if (need[i] < j) {
                ++i;
                continue;
            }
            std::size_t end = i;
            int most = 0;
            double steel = 0;
            while (end < need.size() && need[end] >= j) {
                most = std::max(most, need[end]);
                steel = std::max(steel, out.required[end]);
                ++end;
            }
            const double supplied = bottom ? most * area : 2 * hanger + (most - 2) * area;
            const double anchorage = std::max(basic * std::min(steel / supplied, 1.0), least);
            const Region region{c.samples[i].x, c.samples[end - 1].x, c.samples[i].x - anchorage,
                                c.samples[end - 1].x + anchorage, anchorage};
            if (!regions.empty() && region.x0 <= regions.back().x1 + 2 * phi) {
                auto& last = regions.back();
                last.x1 = std::max(last.x1, region.x1);
                last.to = region.to;
                last.anchorage = std::max(last.anchorage, anchorage);
            } else {
                regions.push_back(region);
            }
            i = end;
        }
        for (const auto& r : regions) {
            // Comprimentos arredondados para cima, de 5 em 5 cm.
            const double x0 = std::max(p.cover, std::floor(r.x0 * 20 + 1e-6) / 20);
            const double x1 = std::min(length - p.cover, std::ceil(r.x1 * 20 - 1e-6) / 20);
            for (int index = j - 1; index < std::min(j + 1, total); ++index)
                place(index, phi, x0, x1, std::min(r.from, x0 + r.anchorage), std::max(r.to, x1 - r.anchorage));
        }
    }

    out.option.bars = total;
    out.option.layers = layers;
    out.option.area = bottom ? total * area : 2 * hanger + (total - 2) * area;
    for (const auto& bar : out.bars) out.option.mass += bar.length() * barMass(bar.diameter);
    out.option.feasible = true;
    return out;
}

double score(const Option& o) {
    // Menos aço, penalizando muitas barras e mais camadas.
    return o.mass * (1 + 0.03 * std::max(0, o.bars - 4) + 0.05 * (o.layers - 1));
}

struct Stirrups {
    std::vector<StirrupZone> zones;
    std::vector<std::size_t> last;  // última estação de cada trecho
    Option option;
    int legs = 2, count = 0;
    double mass = 0, length = 0;
};

Stirrups stirrups(const Params& p, const std::vector<Sample>& samples, const Geometry& g,
                  const std::vector<Twist>& twist, double d, double phi,
                  const std::vector<double>& most = {}) {  // maior espaçamento por estação
    Stirrups out;
    out.option.diameter = phi;
    if (phi > g.bw / 10 + 1e-9) {
        out.option.reason = "bitola maior que bw/10";
        return out;
    }
    const double vrd2 = shearCrushing(p, g.bw, d);
    double largest = 0;
    for (const auto& s : samples) largest = std::max(largest, std::abs(s.v));
    const double legGap = g.bw - 2 * p.cover - phi;
    const double maximumLegGap = largest <= 0.2 * vrd2 ? std::min(d, 0.8) : std::min(0.6 * d, 0.35);
    out.legs = legGap > maximumLegGap ? 4 : 2;

    std::vector<double> spacing;
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const double vd = std::abs(samples[i].v);
        double limit = vd <= 0.67 * vrd2 ? std::min(0.6 * d, 0.3) : std::min(0.3 * d, 0.2);
        if (!most.empty()) limit = std::min(limit, most[i]);
        // Aço por ramo: cortante dividido entre os ramos, mais a torção no ramo externo.
        const double shear = std::max(vd - shearConcrete(p, g.bw, d), 0.0) / (0.9 * d * fywd(p)) / out.legs;
        const double perLeg = std::max(shear + twist[i].leg, minimumStirrups(p, g.bw) / out.legs);
        const double wanted = std::min(limit, barArea(phi) / perLeg);
        double chosen = 0;
        for (double option : kSpacings)
            if (option <= wanted + 1e-9) {
                chosen = option;
                break;
            }
        if (chosen == 0) {
            out.option.reason = "espaçamento ficaria menor que 7 cm";
            return out;
        }
        spacing.push_back(chosen);
    }
    if (p.uniformStirrups) std::fill(spacing.begin(), spacing.end(), *std::min_element(spacing.begin(), spacing.end()));

    for (std::size_t i = 0; i < samples.size(); ++i) {
        if (out.zones.empty()) out.zones.push_back({samples[i].x, samples[i].x, spacing[i]}), out.last.push_back(i);
        else if (std::abs(spacing[i] - out.zones.back().spacing) < 1e-9) out.zones.back().x1 = samples[i].x, out.last.back() = i;
        else out.zones.push_back({out.zones.back().x1, samples[i].x, spacing[i]}), out.last.push_back(i);
    }
    // Zonas curtas se juntam à vizinha, sempre com o menor espaçamento.
    while (out.zones.size() > 1) {
        std::size_t shortest = 0;
        for (std::size_t i = 1; i < out.zones.size(); ++i)
            if (out.zones[i].x1 - out.zones[i].x0 < out.zones[shortest].x1 - out.zones[shortest].x0) shortest = i;
        if (out.zones[shortest].x1 - out.zones[shortest].x0 >= kShortZone) break;
        std::size_t other;
        if (shortest == 0) other = 1;
        else if (shortest + 1 == out.zones.size()) other = shortest - 1;
        else other = out.zones[shortest - 1].spacing <= out.zones[shortest + 1].spacing ? shortest - 1 : shortest + 1;
        const auto first = std::min(shortest, other);
        out.zones[first] = {out.zones[first].x0, out.zones[first + 1].x1,
                            std::min(out.zones[first].spacing, out.zones[first + 1].spacing)};
        out.zones.erase(out.zones.begin() + first + 1);
        out.last.erase(out.last.begin() + first);
        for (std::size_t i = 0; i + 1 < out.zones.size();)
            if (std::abs(out.zones[i].spacing - out.zones[i + 1].spacing) < 1e-9) {
                out.zones[i].x1 = out.zones[i + 1].x1;
                out.zones.erase(out.zones.begin() + i + 1);
                out.last.erase(out.last.begin() + i);
            } else {
                ++i;
            }
    }
    out.option.spacing = std::numeric_limits<double>::max();
    for (const auto& z : out.zones) {
        out.option.spacing = std::min(out.option.spacing, z.spacing);
        out.count += static_cast<int>(std::ceil((z.x1 - z.x0) / z.spacing - 1e-6));
    }
    ++out.count;
    const double hook = std::max(10 * phi, 0.07);
    const double length = 2 * (g.bw - 2 * p.cover + g.h - 2 * p.cover) + 2 * hook;
    out.length = length;
    out.mass = out.count * (out.legs / 2) * length * barMass(phi);
    out.option.mass = out.mass;
    out.option.bars = out.count;
    out.option.feasible = true;
    return out;
}

// A bitola mais leve que não exija estribos a menos de 10 cm.
const Option* bestStirrup(const std::vector<Option>& options) {
    const Option* best = nullptr;
    for (const bool comfortable : {true, false}) {
        for (const auto& o : options)
            if (o.feasible && (!comfortable || o.spacing >= 0.1 - 1e-9) && (!best || o.mass < best->mass)) best = &o;
        if (best) break;
    }
    return best;
}

}

double Bar::length() const {
    const double hook = 15 * diameter;  // gancho a 90°, aproximado
    return x1 - x0 + (hook0 ? hook : 0) + (hook1 ? hook : 0);
}

bool Station::momentUnresisted() const {
    if (combined >= 0) return combined >= kBeyond;
    return (mrdPositive <= 0 && std::max(md, mdMax) > 500) || (mrdNegative <= 0 && std::min(md, mdMin) < -500);
}

double Station::momentRatio() const {
    if (combined >= 0) return combined;
    const double up = std::max({md, mdMax, 0.0}), down = std::max({-md, -mdMin, 0.0});
    return std::max(mrdPositive > 0 ? up / mrdPositive : 0, mrdNegative > 0 ? down / mrdNegative : 0);
}

const Station& Design::at(double x) const {
    auto it = std::lower_bound(stations.begin(), stations.end(), x,
                               [](const Station& s, double value) { return s.x < value; });
    if (it == stations.end()) return stations.back();
    if (it != stations.begin() && x - std::prev(it)->x < it->x - x) --it;
    return *it;
}

std::vector<const Bar*> Design::barsAt(double x) const {
    std::vector<const Bar*> out;
    if (bars.empty()) return out;
    // Nas extremidades, dentro do cobrimento, vale a primeira (ou última) seção armada.
    double first = bars.front().x0, last = bars.front().x1;
    for (const auto& bar : bars) first = std::min(first, bar.x0), last = std::max(last, bar.x1);
    x = std::clamp(x, first, last);
    for (const auto& bar : bars)
        if (x >= bar.x0 - 1e-9 && x <= bar.x1 + 1e-9) out.push_back(&bar);
    return out;
}

std::string checkBeam(const StructuralModel& m, std::vector<ElementId>& elements) {
    if (elements.empty()) return "Selecione as barras da viga.";
    for (ElementId id : elements) {
        if (!m.elements().count(id)) return "Uma barra do detalhamento não existe mais.";
        if (!m.level(id)) return "Só vigas horizontais são detalhadas (há barra inclinada ou pilar).";
    }
    // Direção da primeira barra, em planta.
    const auto span = [&](ElementId id) {
        const auto& e = m.elements().at(id);
        const auto a = m.point3d(e.start), b = m.point3d(e.end);
        return std::pair{b.x - a.x, b.y - a.y};
    };
    const auto [dx, dy] = span(elements.front());
    const double n = std::hypot(dx, dy);
    const double ux = dx / n, uy = dy / n;
    for (ElementId id : elements) {
        const auto [ex, ey] = span(id);
        if (std::abs(ux * ey - uy * ex) > 1e-6 * std::hypot(ex, ey))
            return "As barras selecionadas não estão alinhadas: cada viga reta é detalhada separadamente.";
    }
    const auto along = [&](ElementId id) {
        const auto a = m.point3d(m.elements().at(id).start);
        return a.x * ux + a.y * uy;
    };
    std::sort(elements.begin(), elements.end(), [&](ElementId a, ElementId b) { return along(a) < along(b); });
    elements.erase(std::unique(elements.begin(), elements.end()), elements.end());
    for (std::size_t i = 1; i < elements.size(); ++i)
        if (m.elements().at(elements[i - 1]).end != m.elements().at(elements[i]).start)
            return "As barras selecionadas não formam uma viga contínua: selecione barras emendadas em linha.";
    const int section = m.elements().at(elements.front()).section;
    for (ElementId id : elements) {
        if (m.elements().at(id).section != section) return "Todas as barras da viga precisam ter a mesma seção.";
        if (std::abs(std::remainder(m.elements().at(id).roll, 2 * std::numbers::pi)) > 1e-6)
            return "Viga com a seção girada em torno do eixo não é detalhada.";
    }
    if (!section) return "Defina a seção das barras antes de detalhar.";
    const auto& s = m.sections().at(section);
    if (s.shape != "rectangle" && s.shape != "square" && s.shape != "t" && s.shape != "t_inverted")
        return "O detalhamento exige seção Retangular, Quadrada, T ou T invertido, com as medidas.";
    if (!sections::compute(s.shape, s.dimensions)) return "A seção está sem as medidas.";
    return {};
}

namespace {
// O que o detalhamento precisa do cálculo, igual para 2D e 3D.
struct BeamInput {
    std::vector<Sample> samples;
    std::vector<double> starts;    // x do início de cada elemento
    std::vector<double> supports;  // x de cada apoio
    double length = 0;
    std::array<double, 2> extra{1, 1};
    std::vector<ServiceSpan> spans;
    bool service = false;
    std::vector<Hanging> hangings;  // só o cruzamento e a força
};

// Largura colaborante (NBR 6118, 14.6.2.2): 10% da distância entre pontos de
// momento nulo para cada lado; vale o vão mais curto, a favor da segurança.
double effectiveWidth(const Geometry& g, const BeamInput& in, double largestMoment) {
    std::vector<double> at = in.supports;
    double a = g.length;
    const auto held = [&](double x) {
        return std::any_of(at.begin(), at.end(), [x](double s) { return std::abs(s - x) < 1e-6; });
    };
    // Engaste numa ponta também reduz a distância entre momentos nulos.
    const auto fixedEnd = [&](const Sample& s) { return s.largest() > 0.05 * largestMoment; };
    if (!at.empty()) {
        if (at.front() > 0.01) a = std::min(a, 2 * at.front());
        if (g.length - at.back() > 0.01) a = std::min(a, 2 * (g.length - at.back()));
        for (std::size_t i = 1; i < at.size(); ++i) {
            const bool left = i > 1 || !held(0) || fixedEnd(in.samples.front());
            const bool right = i + 1 < at.size() || !held(g.length) || fixedEnd(in.samples.back());
            const double share = left && right ? 0.6 : left || right ? 0.75 : 1.0;
            a = std::min(a, share * (at[i] - at[i - 1]));
        }
    }
    return std::min(g.bf, g.bw + 2 * 0.1 * a);
}

// Aço de uma face em x: área, distância do centro à face e a maior bitola.
struct FaceSteel {
    double area = 0, cover = 0, diameter = 0, farthest = 0;
    int first = 0;  // barras na camada de fora
};
FaceSteel steelAt(const Design& design, Face face, double h, double x) {
    FaceSteel out;
    for (const auto& bar : design.bars) {
        if (bar.face != face || x < bar.effective0 - 1e-9 || x > bar.effective1 + 1e-9) continue;
        const double a = barArea(bar.diameter), at = face == Face::Bottom ? bar.height : h - bar.height;
        out.area += a, out.cover += a * at;
        out.diameter = std::max(out.diameter, bar.diameter);
        out.farthest = std::max(out.farthest, at);
        out.first += bar.layer == 1;
    }
    if (out.area > 0) out.cover /= out.area;
    return out;
}

// Flecha com fissuração (Branson, 17.3.2.1.1) e fluência (17.3.2.1.2), e abertura de
// fissuras (17.3.3.2), com as barras escolhidas.
void checkService(const Params& p, const Geometry& g, const std::vector<Sample>& samples,
                  const std::vector<ServiceSpan>& spans, bool combined, Design& out) {
    if (out.phiBottom <= 0 || out.phiTop <= 0) return;  // sem barras não há o que verificar
    if (combined) {
        out.notes.push_back("Flecha com fissuração e abertura de fissuras não verificadas: a viga está em flexão "
                            "composta.");
        return;
    }
    const double alphaE = kSteelModulus / model::concreteSecantModulus(p.fck / 1e6);
    // positive: traciona embaixo.
    const auto stageTwo = [&](bool positive, double x, FaceSteel& pulled) {
        pulled = steelAt(out, positive ? Face::Bottom : Face::Top, g.h, x);
        const FaceSteel other = steelAt(out, positive ? Face::Top : Face::Bottom, g.h, x);
        const Flange flange = g.flanged() && positive == g.flangeTop ? Flange{g.beff, g.hf} : Flange{};
        return crackedSection(g.bw, flange, g.h - pulled.cover, pulled.area, other.cover, other.area, alphaE);
    };
    // 1,5 em seção retangular; nas T, 1,2 ou 1,3 conforme a mesa (17.3.1).
    const auto cracking = [&](bool positive, double fct) {
        const double alpha = !g.flanged() ? 1.5 : g.flangeTop ? 1.2 : 1.3;
        return alpha * fct * g.inertia / (positive ? g.yBottom : g.yTop);
    };
    const auto inertiaAt = [&](bool positive, double x, double moment) {
        FaceSteel pulled;
        const auto section = stageTwo(positive, x, pulled);
        return equivalentInertia(g.inertia, section.inertia, moment, cracking(positive, fctm(p.fck)));
    };
    for (ServiceSpan span : spans) {
        // Momento quase permanente nas pontas e o maior positivo, com o ponto.
        double left = 0, right = 0, most = 0, at = (span.x0 + span.x1) / 2, a1 = 0, a2 = 0;
        bool first = true, rising = true;
        for (const auto& s : samples) {
            if (s.x < span.x0 - 1e-9 || s.x > span.x1 + 1e-9) continue;
            if (first) left = s.quasi;
            first = false;
            right = s.quasi;
            if (s.quasi > most) most = s.quasi, at = s.x;
            if (rising && s.quasi < 0) a1 = s.x - span.x0;
            else rising = false;
        }
        bool open = false;
        for (const auto& s : samples)
            if (s.x >= span.x0 - 1e-9 && s.x <= span.x1 + 1e-9) {
                if (s.quasi >= 0) open = false;
                else if (!open) open = true, a2 = span.x1 - s.x;
            }
        if (!open) a2 = 0;
        const double length = span.x1 - span.x0;
        double inertia = g.inertia, critical = at;
        bool positive = true;
        if (span.cantilever || most <= 0) {
            // Balanço (ou vão todo com tração em cima): manda a seção do apoio.
            const bool start = std::abs(left) >= std::abs(right);
            const double moment = start ? left : right;
            critical = start ? span.x0 : span.x1;
            positive = moment > 0;
            span.moment = std::abs(moment);
            inertia = inertiaAt(positive, critical, span.moment);
        } else {
            // Média ponderada dos trechos de momento negativo e positivo.
            span.moment = most;
            a1 = std::min(a1, length), a2 = std::min(a2, length - a1);
            const double middle = inertiaAt(true, at, most);
            const double begin = a1 > 0 ? inertiaAt(false, span.x0, -left) : middle;
            const double end = a2 > 0 ? inertiaAt(false, span.x1, -right) : middle;
            inertia = (begin * a1 + middle * (length - a1 - a2) + end * a2) / length;
        }
        span.cracking = cracking(positive, fctm(p.fck));
        span.inertiaRatio = g.inertia / inertia;
        const FaceSteel pressed = steelAt(out, positive ? Face::Top : Face::Bottom, g.h, critical);
        const FaceSteel pulled = steelAt(out, positive ? Face::Bottom : Face::Top, g.h, critical);
        span.creep = kCreepGrowth / (1 + 50 * pressed.area / (g.bw * (g.h - pulled.cover)));
        span.total = span.elastic * span.inertiaRatio * (1 + span.creep);
        // NBR 6118, 13.3: a contraflecha compensa parte da flecha, sem passar de vão/350.
        const double most_ = length / 350;
        if (span.total > span.limit && p.camber > 0) span.camber = std::min(p.camber, most_);
        if (!span.ok())
            out.failures.push_back("Flecha de " + fixed(span.total * 1000, 1) + " mm no vão de " + fixed(length, 2) +
                                   " m, com fissuração e fluência (limite " + fixed(span.limit * 1000, 1) +
                                   " mm): " +
                                   (span.total - most_ <= span.limit
                                        ? "aumente a altura da viga ou use contraflecha de " +
                                              fixed(std::ceil((span.total - span.limit) * 200 - 1e-9) / 2, 1) + " cm."
                                        : std::string("aumente a altura da viga.")));
        if (span.camber > 0)
            out.notes.push_back("Contraflecha de " + fixed(span.camber * 100, 1) + " cm no vão de " + fixed(length, 2) +
                                " m: precisa constar no desenho de fôrmas.");
        out.spans.push_back(std::move(span));
    }

    out.crackLimit = p.crackLimit;
    if (!(p.crackLimit > 0)) return;
    // Só abre fissura onde a tração passa da resistência inferior do concreto.
    for (const auto& s : samples)
        for (const bool positive : {true, false}) {
            const double moment = positive ? s.crackHigh : -s.crackLow;
            if (moment <= cracking(positive, 0.7 * fctm(p.fck))) continue;
            FaceSteel pulled;
            const auto section = stageTwo(positive, s.x, pulled);
            if (!(pulled.area > 0)) continue;  // já é falha na resistência
            const double stress = alphaE * moment * (g.h - pulled.cover - section.x) / section.inertia;
            const double reach = 7.5 * pulled.diameter;
            const double width = std::min(g.bw, std::max(1, pulled.first) * 2 * reach);
            const double height = std::min(pulled.farthest + reach, g.h / 2);
            const double opening = crackWidth(pulled.diameter, stress, pulled.area / (width * height), fctm(p.fck));
            auto& worst = out.cracks[positive ? 0 : 1];
            if (opening > worst.width) worst = {s.x, positive ? moment : -moment, stress, opening};
        }
    for (int face = 0; face < 2; ++face) {
        const auto& crack = out.cracks[static_cast<std::size_t>(face)];
        if (crack.width > p.crackLimit * (1 + 1e-6))
            out.failures.push_back("Fissura de " + fixed(crack.width * 1000, 2) + " mm " +
                                   (face ? "em cima" : "embaixo") + ", em x = " + fixed(crack.x, 2) + " m (limite " +
                                   fixed(p.crackLimit * 1000, 2) + " mm): use barras mais finas ou aumente a seção.");
    }
}

Design designBeam(const StructuralModel& m, const BeamDetail& detail, Design out, BeamInput in) {
    const Params& p = detail.params;
    const auto& section = m.sections().at(m.elements().at(out.elements.front()).section);
    const auto properties = sections::compute(section.shape, section.dimensions);
    const auto& dims = section.dimensions;
    Geometry g;
    const bool tee = section.shape == "t" || section.shape == "t_inverted";
    if (tee) {
        g.h = dims[0], g.bf = dims[1], g.bw = dims[2], g.hf = dims[3];
        g.flangeTop = section.shape == "t";
    } else {
        g.bw = dims[0];
        g.h = section.shape == "square" ? g.bw : dims[1];
        g.bf = g.bw;
    }
    g.length = in.length;
    g.area = properties->area, g.inertia = properties->inertia;
    g.yBottom = properties->bottom, g.yTop = properties->top;
    if (g.bw < 0.12 - 1e-9) out.notes.push_back("Largura menor que 12 cm, o mínimo para vigas.");

    std::vector<Sample>& samples = in.samples;
    if (samples.empty()) {
        out.errors.push_back("Não há resultados para esta viga: calcule a estrutura.");
        return out;
    }
    std::stable_sort(samples.begin(), samples.end(), [](const Sample& a, const Sample& b) { return a.x < b.x; });
    std::sort(in.supports.begin(), in.supports.end());
    out.length = g.length;
    out.width = g.bw;
    out.height = g.h;
    out.joints.assign(in.starts.begin() + 1, in.starts.end());
    out.supports = in.supports;

    double largestMoment = 0, largestShear = 0, largestAxial = 0, largestTorsion = 0, largestLateral = 0,
           endShear = 0;
    for (const auto& s : samples) {
        largestMoment = std::max(largestMoment, s.largest());
        largestShear = std::max(largestShear, std::abs(s.v));
        largestAxial = std::max(largestAxial, std::abs(s.n));
        largestTorsion = std::max(largestTorsion, s.t);
        largestLateral = std::max(largestLateral, s.my);
    }
    for (double x : out.supports) {
        const bool first = x < 1e-6, last = x > g.length - 1e-6;
        const auto& s = first ? samples.front() : samples.back();
        // Apoio extremo sem momento: a armadura de baixo recebe al/d · Vd.
        if ((first || last) && s.largest() <= 0.02 * largestMoment) endShear = std::max(endShear, std::abs(s.v));
    }

    const double guess = g.h - p.cover - 0.0063 - 0.008;
    if (guess <= 0.05) {
        out.errors.push_back("A seção é baixa demais para o cobrimento escolhido (b = " + fixed(g.bw * 100, 1) +
                             " cm, h = " + fixed(g.h * 100, 1) + " cm: confira as medidas e a unidade).");
        return out;
    }
    if (g.flanged()) {
        if (g.hf < 2 * p.cover + 0.02 - 1e-9) {
            out.errors.push_back("A mesa (hf = " + fixed(g.hf * 100, 1) +
                                 " cm) é fina demais para o cobrimento escolhido: não cabem as barras.");
            return out;
        }
        g.beff = p.effectiveFlange ? effectiveWidth(g, in, largestMoment) : g.bf;
        out.flangeWidth = g.bf;
        out.flangeThickness = g.hf;
        out.flangeTop = g.flangeTop;
        out.effectiveWidth = g.beff;
    } else {
        g.beff = g.bw;
    }
    if (largestShear > shearCrushing(p, g.bw, guess))
        out.failures.push_back("Cortante acima de VRd2 (esmagamento do concreto): aumente a seção ou o fck.");

    // Torção (NBR 6118, 17.5): só no retângulo da alma, com bielas a 45°.
    const bool twisted = largestTorsion > 500;
    Tube tube;
    double trd2 = 0;
    std::vector<Twist> twist(samples.size());
    std::vector<double> faceShare(samples.size(), 0);
    if (twisted) {
        const double c1 = p.cover + 0.0063 + (p.phiBottom > 0 ? p.phiBottom : 0.0125) / 2;
        if (g.bw - 2 * c1 < 0.03 || g.h - 2 * c1 < 0.03) {
            out.failures.push_back("Seção estreita demais para resistir à torção com este cobrimento.");
        } else {
            tube = torsionTube(g.bw, g.h, c1);
            trd2 = torsionCrushing(p, tube);
            bool crushed = false;
            const double minimum = torsionRatioMinimum(p);
            for (std::size_t i = 0; i < samples.size(); ++i) {
                Twist& w = twist[i];
                w.td = samples[i].t;
                if (w.td <= 500) continue;
                const double steel = w.td / (2 * tube.area * fywd(p));
                w.leg = std::max(steel, minimum * g.bw);
                w.asl = std::max(steel, minimum * tube.he) * tube.perimeter();
                faceShare[i] = w.asl * tube.width / tube.perimeter();
                out.torsionSteel = std::max(out.torsionSteel, w.asl);
                if (w.td / trd2 + std::abs(samples[i].v) / shearCrushing(p, g.bw, guess) > 1 + 1e-9)
                    crushed = true;
            }
            out.torsionCrushes = crushed;
            if (crushed)
                out.failures.push_back("Torção com cortante esmaga a biela (VSd/VRd2 + TSd/TRd2 > 1): aumente a "
                                       "largura, a altura ou o fck.");
        }
    }

    // Estribos: primeiro a bitola, porque ela muda a largura útil.
    for (double phi : stirrupDiameters())
        out.stirrupOptions.push_back(stirrups(p, samples, g, twist, guess, phi).option);
    out.phiStirrup = p.phiStirrup;
    if (out.phiStirrup == 0) {
        const Option* best = bestStirrup(out.stirrupOptions);
        out.phiStirrup = best ? best->diameter : 0.0063;
    }

    // Decalagem do modelo I (entre d/2 e d).
    const double vc = shearConcrete(p, g.bw, guess);
    out.shift = largestShear > vc ? std::clamp(guess * largestShear / (2 * (largestShear - vc)), 0.5 * guess, guess)
                                  : guess;

    // Normal ou momento lateral que mudam a conta: dimensiona e confere em
    // flexão composta.
    const double lateralStress = largestLateral / (properties->inertiaWeak / (g.box() / 2));
    const double mainStress = largestMoment / (g.inertia / std::max(g.yTop, g.yBottom));
    const bool lateral = largestLateral > 1000 && lateralStress > 0.1 * mainStress;
    const bool axial = largestAxial > 0.1 * g.area * fcd(p);
    const bool combined = lateral || axial;
    const double edge = p.cover + out.phiStirrup + 0.010;
    Context context{p, samples, g, faceShare, out.phiStirrup, out.shift, endShear,
                    std::max(1.0, 1e-3 * largestMoment), combined, in.extra, {}, {edge, edge}};
    Layout faces[2];
    std::vector<std::string> refused;
    const auto arrange = [&] {
        refused.clear();
        faces[0] = faces[1] = {};
        for (const Face face : {Face::Bottom, Face::Top}) {
            auto& options = face == Face::Bottom ? out.bottomOptions : out.topOptions;
            options.clear();
            const double chosen = face == Face::Bottom ? p.phiBottom : p.phiTop;
            const Flange compressed =
                g.flanged() && (face == Face::Bottom) == g.flangeTop ? Flange{g.beff, g.hf} : Flange{};
            const bool carries = !context.pressed[static_cast<std::size_t>(face)].empty();
            std::optional<Layout> best;
            std::string reason;
            for (double phi : barDiameters()) {
                Layout candidate = layout(context, face, phi);
                options.push_back(candidate.option);
                if (!candidate.option.feasible) {
                    reason = candidate.option.reason;
                    if (chosen != phi) continue;
                }
                // Aço comprimido longe da borda trabalha pouco: menos camadas valem mais aço.
                const auto value = [&](const Option& o) { return score(o) * (carries ? 1 + 0.2 * (o.layers - 1) : 1); };
                if (chosen == phi || (chosen == 0 && (!best || value(candidate.option) < value(best->option))))
                    best = std::move(candidate);
            }
            const char* const name = face == Face::Bottom ? "inferior" : "superior";
            if (!best || !best->option.feasible) {
                // Passando do limite da seção, diz quanto falta e o que mudar.
                const double sign = face == Face::Bottom ? 1 : -1;
                double acting = 0;
                for (const auto& s : samples) acting = std::max(acting, sign > 0 ? s.high : -s.low);
                const double limit = resistingMoment(p, g.bw, guess, 1.0, compressed);  // área sobrando: trava em x/d = 0,45
                std::string why = best ? "φ" + millimetres(chosen) + " não serve (" + best->option.reason + ")."
                                       : reason + ".";
                if (acting > limit) {
                    const bool allowed = p.doubleSteel;
                    why = "o momento de cálculo (" + fixed(acting / 1000, 0) +
                          " kN·m) passa do que esta seção aguenta com armadura simples (cerca de " +
                          fixed(limit / 1000, 0) + " kN·m)" +
                          (allowed ? ", e a armadura dupla também não serve (" +
                                         (best ? best->option.reason : reason) + "). "
                                   : std::string(". "));
                    double needed = std::ceil(g.h * 20 + 1e-6) / 20;
                    while (needed < 3 &&
                           resistingMoment(p, g.bw, needed - p.cover - 0.0063 - 0.02, 1.0, compressed) < 1.05 * acting)
                        needed += 0.05;
                    why += needed < 3 ? "Aumente a altura para uns " + fixed(needed * 100, 0) + " cm ou mais, ou o fck."
                                      : std::string("Aumente a seção.");
                    if (!p.doubleSteel) why += " Ou permita armadura dupla.";
                }
                else if (carries) {
                    why = "as barras comprimidas da armadura dupla não cabem (" + (best ? best->option.reason : reason) +
                          "). Aumente a altura ou a largura.";
                }
                refused.push_back(std::string("Armadura ") + name + ": " + why);
                continue;
            }
            faces[static_cast<int>(face)] = std::move(*best);
        }
    };
    arrange();
    // Armadura dupla: cada face pede aço comprimido à outra, o que pode mudar as camadas
    // e as alturas úteis. Poucas voltas bastam.
    for (int pass = 0; pass < 10; ++pass) {
        std::array<std::vector<double>, 2> wanted;
        for (std::size_t face = 0; face < 2; ++face) {
            const auto& from = faces[1 - face].pressed;
            if (std::any_of(from.begin(), from.end(), [](double a) { return a > 0; })) wanted[face] = from;
        }
        if (wanted[0].empty() && wanted[1].empty() && context.pressed[0].empty() && context.pressed[1].empty()) break;
        const auto edges = std::array{faces[0].d > 0 ? g.h - faces[0].d : edge, faces[1].d > 0 ? g.h - faces[1].d : edge};
        const bool settled = wanted == context.pressed && edges == context.edge;
        if (settled) break;
        // Nas últimas voltas só cresce, para não ficar oscilando entre duas bitolas.
        if (pass >= 3)
            for (std::size_t face = 0; face < 2; ++face) {
                if (wanted[face].empty()) wanted[face] = context.pressed[face];
                for (std::size_t i = 0; i < context.pressed[face].size(); ++i)
                    wanted[face][i] = std::max(wanted[face][i], context.pressed[face][i]);
            }
        context.pressed = std::move(wanted);
        context.edge = edges;
        arrange();
    }
    out.failures.insert(out.failures.end(), refused.begin(), refused.end());
    const auto pressedAt = [&](std::size_t face, std::size_t i) {
        return context.pressed[face].empty() ? 0.0 : context.pressed[face][i];
    };
    for (std::size_t i = 0; i < samples.size(); ++i) {
        out.pressedBottom = std::max(out.pressedBottom, pressedAt(0, i));
        out.pressedTop = std::max(out.pressedTop, pressedAt(1, i));
    }
    const Layout& bottom = faces[0];
    const Layout& top = faces[1];
    out.phiBottom = bottom.option.feasible ? bottom.option.diameter : 0;
    out.phiTop = top.option.feasible ? top.option.diameter : 0;
    out.phiHanger = !top.option.feasible ? 0 : out.pressedTop > 0 ? out.phiTop : std::min(kHanger, out.phiTop);
    out.d = bottom.option.feasible ? bottom.d : guess;
    out.dTop = top.option.feasible ? top.d : guess;

    const double d = std::min(out.d, out.dTop);
    // Barras comprimidas: estribos a no máximo 12φ (e 20 cm), para não flambarem.
    std::vector<double> closest;
    if (out.doubled())
        for (std::size_t i = 0; i < samples.size(); ++i)
            closest.push_back(std::min({pressedAt(0, i) > 0 ? std::min(12 * out.phiBottom, 0.2) : 1.0,
                                        pressedAt(1, i) > 0 ? std::min(12 * out.phiTop, 0.2) : 1.0}));
    const Stirrups web = stirrups(p, samples, g, twist, d, out.phiStirrup, closest);
    if (web.option.feasible) {
        out.zones = web.zones;
        out.legs = web.legs;
        out.stirrupCount = web.count;
        out.stirrupMass = web.mass;
        out.stirrupLength = web.length;
        for (Hanging hanging : in.hangings) {
            hanging.x0 = std::max(0.0, hanging.x - g.h / 2), hanging.x1 = std::min(g.length, hanging.x + g.h / 2);
            hanging.area = hanging.force * hanging.ratio / fywd(p);
            // Metade de cada lado do cruzamento.
            const int sides = (hanging.x - hanging.x0 > 0.05) + (hanging.x1 - hanging.x > 0.05);
            const int each = ceilCount(hanging.area / std::max(sides, 1), web.legs * barArea(out.phiStirrup));
            hanging.count = std::max(1, each) * std::max(sides, 1);
            double spacing = 1;
            for (const auto& z : web.zones)
                if (z.x1 > hanging.x0 + 1e-9 && z.x0 < hanging.x1 - 1e-9) spacing = std::min(spacing, z.spacing);
            const double room = hanging.x1 - hanging.x0;
            if (room / (room / spacing + hanging.count) < 0.05 - 1e-9)
                out.failures.push_back("Armadura de suspensão em x = " + fixed(hanging.x, 2) +
                                       " m: os estribos não cabem no cruzamento. Use estribos de bitola maior.");
            out.stirrupMass += hanging.count * (web.legs / 2) * web.length * barMass(out.phiStirrup);
            out.hangings.push_back(std::move(hanging));
        }
    } else {
        out.failures.push_back("Estribos φ" + millimetres(out.phiStirrup) + " não servem (" + web.option.reason + ").");
    }

    for (const Layout* face : {&bottom, &top}) out.bars.insert(out.bars.end(), face->bars.begin(), face->bars.end());

    // Barras nas laterais da alma: armadura de pele (vigas com mais de 60 cm) e
    // a parcela lateral da torção, com no máximo 35 cm entre barras.
    const double webLeft = (g.box() - g.bw) / 2;
    const bool deep = g.h > 0.6 + 1e-9;
    const double sideTorsion = out.torsionSteel > 0 ? out.torsionSteel * tube.height / tube.perimeter() : 0;
    if (deep || sideTorsion > 0) {
        const double area = std::max(sideTorsion, deep ? 0.001 * g.bw * g.h : 0.0);
        int least = 1;
        if (deep)
            least = std::max(least, static_cast<int>(std::ceil((g.h - 2 * p.cover) / std::min(d / 3, 0.2))) - 1);
        if (sideTorsion > 0)
            least = std::max(least, static_cast<int>(std::ceil((g.h - 2 * p.cover) / 0.35 - 1e-9)) - 1);
        double phi = 0.008;
        for (double option : {0.008, 0.010, 0.0125, 0.016}) {
            phi = option;
            if (ceilCount(area, barArea(option)) <= std::max(least, 4)) break;
        }
        const int count = std::max(least, ceilCount(area, barArea(phi)));
        for (int i = 1; i <= count; ++i)
            for (const bool right : {false, true}) {
                Bar bar;
                bar.face = Face::Skin;
                bar.diameter = phi;
                bar.x0 = p.cover;
                bar.x1 = g.length - p.cover;
                bar.effective1 = g.length;
                const double inset = p.cover + out.phiStirrup + phi / 2;
                bar.across = webLeft + (right ? g.bw - inset : inset);
                bar.height = p.cover + (g.h - 2 * p.cover) * i / (count + 1);
                out.bars.push_back(bar);
            }
    }

    // Ligação entre a mesa e a alma (NBR 6118, 18.3.7).
    if (g.flanged()) {
        const double b1 = (g.beff - g.bw) / 2;
        const double flow = largestShear / (0.9 * d) * b1 / g.beff;  // N/m em cada lado
        const double required = std::max(flow / fywd(p), 1.5e-4);
        const double strut = 0.5 * 0.6 * (1 - p.fck / 1e6 / 250) * fcd(p) * g.hf;
        if (flow > strut)
            out.failures.push_back("Ligação mesa-alma: a biela da mesa não resiste; aumente hf ou o fck.");
        for (double phi : {0.0063, 0.008, 0.010, 0.0125}) {
            double spacing = 0;
            for (double option : kSpacings)
                if (option <= 0.20 + 1e-9 && barArea(phi) / option >= required - 1e-12) {
                    spacing = option;
                    break;
                }
            if (spacing < 0.08 - 1e-9) continue;
            FlangeSteel& f = out.flange;
            f.diameter = phi, f.spacing = spacing, f.required = required;
            f.count = static_cast<int>(std::floor((g.length - 2 * p.cover) / spacing + 1e-9)) + 1;
            f.length = g.bf - 2 * p.cover + 2 * std::max(g.hf - 2 * p.cover, 0.05);
            f.mass = f.count * f.length * barMass(phi);
            break;
        }
        if (!out.flange.count) out.failures.push_back("Ligação mesa-alma: a armadura transversal não cabe na mesa.");
        // Barras construtivas nas pontas da mesa, para amarrar as transversais.
        for (const bool right : {false, true}) {
            Bar bar;
            bar.face = Face::Flange;
            bar.diameter = 0.008;
            bar.x0 = p.cover;
            bar.x1 = g.length - p.cover;
            bar.effective1 = g.length;
            const double inset = p.cover + bar.diameter / 2;
            bar.across = right ? g.box() - inset : inset;
            const double depth = p.cover + 0.0063 + bar.diameter / 2;
            bar.height = g.flangeTop ? g.h - depth : depth;
            out.bars.push_back(bar);
        }
    }

    // Relação de aço: barras iguais recebem o mesmo número.
    for (auto& bar : out.bars) {
        auto same = std::find_if(out.positions.begin(), out.positions.end(), [&](const Position& o) {
            return o.face == bar.face && std::abs(o.diameter - bar.diameter) < 1e-9 && std::abs(o.x0 - bar.x0) < 1e-6 &&
                   std::abs(o.x1 - bar.x1) < 1e-6 && o.hanger == bar.hanger;
        });
        if (same == out.positions.end()) {
            out.positions.push_back({static_cast<int>(out.positions.size()) + 1, bar.face, bar.diameter, 0, bar.x0,
                                     bar.x1, bar.length(), 0, bar.hanger});
            same = std::prev(out.positions.end());
        }
        ++same->quantity;
        same->mass += bar.length() * barMass(bar.diameter);
        bar.position = same->number;
        out.steelMass += bar.length() * barMass(bar.diameter);
    }
    out.steelMass += out.flange.mass;
    for (const auto& position : out.positions) {
        const double lap = lapLength(p, position.diameter, position.face == Face::Bottom);
        const int splices = position.quantity * splicesOf(position.length, lap, kStockLength);
        out.splices += splices;
        out.lapMass += splices * lap * barMass(position.diameter);
    }

    // Estações: o que a viga aguenta em cada ponto.
    std::size_t zone = 0;
    bool excess = false, ductility = false, shortTorsion = false;
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const auto& s = samples[i];
        Station st;
        st.x = s.x;
        st.mdMax = s.high, st.mdMin = s.low;
        st.vd = s.v, st.vdMax = s.vHigh, st.vdMin = s.vLow, st.shearCase = s.shearCase;
        st.nd = s.n;
        st.td = s.t;
        st.myd = s.my;
        st.torsionBottom = st.torsionTop = faceShare[i];
        if (bottom.option.feasible) st.requiredBottom = bottom.required[i];
        if (top.option.feasible) st.requiredTop = top.required[i];
        double firstBottom = 0, firstTop = 0;  // área × distância à face
        for (const auto& bar : out.bars) {
            if (bar.face == Face::Skin || bar.face == Face::Flange || s.x < bar.effective0 - 1e-9 ||
                s.x > bar.effective1 + 1e-9)
                continue;
            const double a = barArea(bar.diameter);
            if (bar.face == Face::Bottom) {
                st.steelBottom += a;
                firstBottom += a * bar.height;
            } else {
                st.steelTop += a;
                firstTop += a * (g.h - bar.height);
            }
        }
        // Só o que sobra da torção resiste à flexão.
        const Flange above = g.flanged() && g.flangeTop ? Flange{g.beff, g.hf} : Flange{};
        const Flange below = g.flanged() && !g.flangeTop ? Flange{g.beff, g.hf} : Flange{};
        st.pressedBottom = pressedAt(0, i), st.pressedTop = pressedAt(1, i);
        const double edgeBottom = st.steelBottom > 0 ? firstBottom / st.steelBottom : 0;
        const double edgeTop = st.steelTop > 0 ? firstTop / st.steelTop : 0;
        if (st.steelBottom > 0) {
            const double depth = g.h - edgeBottom, free = st.steelBottom - faceShare[i];
            st.mrdPositive = st.pressedTop > 0 ? resistingDouble(p, g.bw, depth, free, edgeTop,
                                                                 st.steelTop - faceShare[i], above)
                                               : resistingMoment(p, g.bw, depth, free, above);
            if (st.pressedTop <= 0 && st.mdMax > st.mrdPositive * 0.98 && neutralAxisRatio(p, g.bw, depth, free, above) > 0.45 + 1e-6)
                ductility = true;
        }
        if (st.steelTop > 0)
            st.mrdNegative = st.pressedBottom > 0
                                 ? resistingDouble(p, g.bw, g.h - edgeTop, st.steelTop - faceShare[i], edgeBottom,
                                                   st.steelBottom - faceShare[i], below)
                                 : resistingMoment(p, g.bw, g.h - edgeTop, st.steelTop - faceShare[i], below);
        if (faceShare[i] > 0 && (st.steelBottom < faceShare[i] - 1e-9 || st.steelTop < faceShare[i] - 1e-9))
            shortTorsion = true;
        double total = st.steelBottom + st.steelTop;
        if (total > 0.04 * g.area) excess = true;
        // Pela estação, não pela posição: na divisa, o cortante de cada lado do salto é do seu trecho.
        while (zone + 1 < out.zones.size() && i > web.last[zone]) ++zone;
        if (!out.zones.empty()) {
            st.spacing = out.zones[zone].spacing;
            const double leg = barArea(out.phiStirrup) / st.spacing;  // m²/m por ramo
            const double twisting = twist[i].asl > 0 ? twist[i].td / (2 * tube.area * fywd(p)) : 0;
            const double free = std::max(0.0, out.legs * leg - 2 * twisting);
            const double crushing = shearCrushing(p, g.bw, d);
            const double share = trd2 > 0 ? std::max(0.0, 1 - twist[i].td / trd2) : 1;
            st.vrd = std::min(crushing * share, shearConcrete(p, g.bw, d) + free * 0.9 * d * fywd(p));
            if (twist[i].asl > 0) {
                const double shear = std::max(std::abs(st.vd) - shearConcrete(p, g.bw, d), 0.0) /
                                     (0.9 * d * fywd(p)) / out.legs;
                st.trd = std::min(trd2 * std::max(0.0, 1 - std::abs(st.vd) / crushing),
                                  2 * tube.area * fywd(p) * std::max(0.0, leg - shear));
            }
        }
        // O momento mostrado é o que mais aproveita a sua armadura.
        const auto use = [](double moment, double resisting) {
            return moment <= 0 ? 0 : resisting > 0 ? moment / resisting : 1e9 * moment;
        };
        const bool below_ = use(st.mdMax, st.mrdPositive) >= use(-st.mdMin, st.mrdNegative);
        st.md = below_ ? st.mdMax : st.mdMin;
        st.momentCase = below_ ? s.highCase : s.lowCase;
        out.stations.push_back(st);
    }
    const double slenderness = combined ? checkCombined(p, g, samples, out) : 0;
    for (const auto& st : out.stations) {
        out.momentUnresisted = out.momentUnresisted || st.momentUnresisted();
        out.shearUnresisted = out.shearUnresisted || st.shearUnresisted();
        out.torsionUnresisted = out.torsionUnresisted || st.torsionUnresisted();
        out.momentRatio = std::max(out.momentRatio, st.momentRatio());
        out.shearRatio = std::max(out.shearRatio, st.shearRatio());
        out.torsionRatio = std::max(out.torsionRatio, st.torsionRatio());
    }
    if (out.momentRatio > 1 + 1e-6 && !combined)
        out.failures.push_back("Há ponto com momento acima do resistente.");
    if (out.shearRatio > 1 + 1e-6 && !out.zones.empty() && !out.torsionCrushes)
        out.failures.push_back("Há ponto com cortante acima do resistente.");
    if (out.torsionRatio > 1 + 1e-6) out.failures.push_back("Há ponto com torção acima da resistente.");
    if (shortTorsion) out.failures.push_back("Falta armadura longitudinal para a torção em parte da viga.");
    if (excess) out.failures.push_back("A armadura passa de 4% da seção: aumente a seção.");
    for (const bool top_ : {true, false}) {
        const double area = top_ ? out.pressedTop : out.pressedBottom;
        if (!(area > 0)) continue;
        double from = g.length, to = 0;
        for (const auto& st : out.stations)
            if ((top_ ? st.pressedTop : st.pressedBottom) > 0) from = std::min(from, st.x), to = std::max(to, st.x);
        out.notes.push_back(std::string("Armadura dupla: o momento que traciona ") + (top_ ? "embaixo" : "em cima") +
                            " passa do limite de x/d = 0,45 entre x = " + fixed(from, 2) + " e " + fixed(to, 2) +
                            " m. Até " + fixed(area * 1e4, 2) + " cm² " + (top_ ? "em cima" : "embaixo") +
                            " trabalham comprimidos, com estribos a no máximo 12φ. Uma seção mais alta costuma sair "
                            "mais barata.");
    }
    if (!out.hangings.empty())
        out.notes.push_back("Armadura de suspensão (NBR 6118, 18.3.6) somada aos estribos onde outra viga se apoia "
                            "nesta, supondo os topos das duas no mesmo nível.");
    if (ductility) out.notes.push_back("O arredondamento das barras leva x/d acima de 0,45: prefira outra bitola.");

    if (combined) {
        const std::string what = "N até " + fixed(largestAxial / 1000, 0) + " kN e My até " +
                                 fixed(largestLateral / 1000, 1) + " kN·m, de cálculo";
        if (out.momentRatio > 1 + 1e-6)
            out.failures.push_back("Há ponto em flexão composta acima do resistente (" + what +
                                   "): aumente a seção, o fck ou a bitola.");
        if (slenderness > 90)
            out.failures.push_back("Viga comprimida e esbelta (λ = " + fixed(slenderness, 0) +
                                   "): a força normal pede um cálculo de 2ª ordem que este detalhamento não faz.");
        out.notes.push_back("Verificada em flexão composta" + std::string(lateral ? " oblíqua" : "") + " (" + what +
                            ") com as barras desenhadas." +
                            (slenderness > 0 ? " Onde há compressão alta foram somados o momento mínimo e a 2ª ordem "
                                               "local, com o vão como comprimento de flambagem."
                                             : ""));
    }
    if (!axial && largestAxial > 1000 && !combined)
        out.notes.push_back("A força normal da viga é pequena e foi desprezada.");

    if (in.service) checkService(p, g, samples, in.spans, combined, out);

    // Recados sobre ancoragem, emendas e o que não é verificado.
    if (twisted && trd2 > 0) {
        out.notes.push_back("Torção dimensionada pela NBR 6118 (17.5), bielas a 45°: estribos fechados, barras nos "
                            "cantos e nas faces. A ancoragem delas nos apoios não está desenhada.");
        if (g.flanged())
            out.notes.push_back("Em seção T a torção foi toda atribuída ao retângulo da alma (a favor da segurança).");
        out.notes.push_back("Se a torção for só de compatibilidade, a norma permite reduzir a rigidez à torção no "
                            "cálculo (menu Analisar). Confira o item na norma antes de usar.");
    }
    if (g.flanged()) {
        if (g.beff < g.bf - 1e-9)
            out.notes.push_back("Largura colaborante da mesa: " + fixed(g.beff * 100, 0) + " cm de " +
                                fixed(g.bf * 100, 0) + " cm (NBR 6118, 14.6.2.2).");
        if (!g.flangeTop)
            out.notes.push_back("T invertido: se lajes ou peças se apoiam na aba, a armadura de suspensão é "
                                "necessária e não é calculada aqui.");
    }
    if (endShear > 0 && bottom.option.feasible) {
        double end = 0;
        for (const auto& bar : bottom.bars)
            if (bar.hook0) end += barArea(bar.diameter);
        const double phi = out.phiBottom;
        const double calculated = out.shift / out.d * endShear / fyd(p);
        const double anchorage = std::max({0.7 * anchorageLength(p, phi, true) * std::min(calculated / end, 1.0),
                                           8 * phi, 0.06});
        out.notes.push_back("Apoio extremo: as barras de baixo precisam entrar pelo menos " + fixed(anchorage * 100, 0) +
                            " cm no apoio, com gancho. Confira a largura do apoio.");
    }
    if (samples.front().largest() > 0.05 * largestMoment || samples.back().largest() > 0.05 * largestMoment)
        out.notes.push_back("Há momento na extremidade (engaste ou pórtico): as barras precisam ancorar dentro do "
                            "apoio com " + fixed(anchorageLength(p, std::max(out.phiTop, out.phiBottom), false) * 100, 0) +
                            " cm, comprimento que não está desenhado.");
    if (std::any_of(out.bars.begin(), out.bars.end(), [](const Bar& b) { return b.length() > kStock; }))
        out.notes.push_back("Há barras com mais de 12 m: preveja emendas, que não são detalhadas.");
    return out;
}

// Vigas que se apoiam nesta: num nó sem apoio nem pilar, com viga transversal, o cortante
// cai o que ela descarrega. Se sobe, é esta que se apoia na outra.
std::vector<Hanging> hangingsOf(const StructuralModel& m, const Design& beam, const BeamInput& in,
                                const std::vector<std::size_t>& firsts) {
    std::vector<Hanging> out;
    const auto depthOf = [&](ElementId id) {
        const auto section = m.sections().find(m.elements().at(id).section);
        if (section == m.sections().end() || section->second.dimensions.empty()) return 0.0;
        const auto& s = section->second;
        return s.shape == "rectangle" && s.dimensions.size() > 1 ? s.dimensions[1] : s.dimensions[0];
    };
    const double height = depthOf(beam.elements.front());
    for (std::size_t k = 0; k <= beam.elements.size(); ++k) {
        const auto& e = m.elements().at(beam.elements[std::min(k, beam.elements.size() - 1)]);
        const auto node = k < beam.elements.size() ? e.start : e.end;
        if (m.supports().count(node)) continue;
        Hanging hanging;
        bool held = false;
        for (ElementId id : m.elementsOf(node)) {
            if (std::find(beam.elements.begin(), beam.elements.end(), id) != beam.elements.end()) continue;
            if (!m.level(id)) held = true;
            else hanging.carried.push_back(id);
        }
        if (held || hanging.carried.empty()) continue;
        const Sample* before = k > 0 ? &in.samples[k < firsts.size() ? firsts[k] - 1 : in.samples.size() - 1] : nullptr;
        const Sample* after = k < firsts.size() ? &in.samples[firsts[k]] : nullptr;
        for (std::size_t c = 0; c < beam.cases.size(); ++c) {
            const double drop = (before ? before->cases[c].v : 0) - (after ? after->cases[c].v : 0);
            if (drop > hanging.force) hanging.force = drop, hanging.name = beam.cases[c];
        }
        if (hanging.force < 1000) continue;
        double deepest = 0;
        for (ElementId id : hanging.carried) deepest = std::max(deepest, depthOf(id));
        if (deepest > 0 && height > 0) hanging.ratio = std::min(1.0, deepest / height);
        hanging.x = k < in.starts.size() ? in.starts[k] : in.length;
        out.push_back(std::move(hanging));
    }
    return out;
}

// Junta esforços e apoios ao longo da viga. holds diz se o nó é um apoio.
template <class R, class Sampler, class Holds>
Design designFrom(const StructuralModel& m, const std::vector<LoadCase<R>>& cases, const BeamDetail& detail,
                  const ServiceLoads<R>& service, Sampler sample, Holds holds) {
    Design out;
    out.elements.assign(detail.elements.begin(), detail.elements.end());
    if (auto error = checkBeam(m, out.elements); !error.empty()) {
        out.errors.push_back(error);
        return out;
    }
    if (auto error = paramError(detail.params); !error.empty()) {
        out.errors.push_back(error);
        return out;
    }
    BeamInput in;
    std::vector<std::size_t> firsts;  // primeira amostra de cada elemento
    for (ElementId id : out.elements) {
        in.starts.push_back(in.length);
        firsts.push_back(in.samples.size());
        // Os trechos são os mesmos em todas as combinações.
        std::vector<std::vector<const typename decltype(R::pieces)::value_type*>> own(cases.size());
        for (std::size_t c = 0; c < cases.size(); ++c)
            for (const auto& piece : cases[c].results->pieces)
                if (piece.element == id) own[c].push_back(&piece);
        // Serviço: a quase permanente e, depois, as das fissuras.
        std::vector<std::vector<const typename decltype(R::pieces)::value_type*>> used;
        if (service.quasi) {
            used.resize(1 + service.crack.size());
            for (std::size_t c = 0; c < used.size(); ++c)
                for (const auto& piece : (c ? service.crack[c - 1].results : service.quasi)->pieces)
                    if (piece.element == id) used[c].push_back(&piece);
        }
        if (cases.empty() || std::any_of(own.begin(), own.end(), [&](const auto& list) {
                return list.empty() || list.size() != own.front().size();
            })) {
            out.errors.push_back("Os resultados não cobrem esta viga: calcule de novo.");
            return out;
        }
        for (std::size_t k = 0; k < own.front().size(); ++k) {
            const auto& piece = *own.front()[k];
            const int steps = std::max(2, static_cast<int>(std::ceil((piece.s1 - piece.s0) / kStep - 1e-9)));
            for (int i = 0; i <= steps; ++i) {
                const double s = piece.s0 + (piece.s1 - piece.s0) * i / steps;
                Sample point;
                point.x = in.length + s;
                point.cases.reserve(cases.size());
                for (std::size_t c = 0; c < cases.size(); ++c) {
                    Acting value = sample(*own[c][k], s);
                    for (double* part : {&value.m, &value.v, &value.n, &value.t, &value.my}) *part *= cases[c].factor;
                    point.add(value);
                }
                for (std::size_t c = 0; c < used.size(); ++c) {
                    if (k >= used[c].size()) continue;
                    const double moment = sample(*used[c][k], s).m;
                    if (c == 0) point.quasi = moment;
                    else point.crackHigh = std::max(point.crackHigh, moment),
                         point.crackLow = std::min(point.crackLow, moment);
                }
                in.samples.push_back(std::move(point));
            }
        }
        in.length += m.length(id);
    }
    for (const auto& c : cases) out.cases.push_back(c.name);
    // Apoios: nós da viga seguros por apoio, pilar ou (no 3D) viga principal.
    for (std::size_t i = 0; i <= out.elements.size(); ++i) {
        const ElementId id = out.elements[std::min(i, out.elements.size() - 1)];
        const auto& e = m.elements().at(id);
        if (holds(m, i < out.elements.size() ? e.start : e.end, id))
            in.supports.push_back(i < out.elements.size() ? in.starts[i] : in.length);
    }
    in.hangings = hangingsOf(m, out, in, firsts);
    in.service = service.quasi != nullptr;
    if (service.quasi)
        for (const auto& w : service.quasi->spans) {
            ServiceSpan span;
            span.elements = w.elements, span.cantilever = w.cantilever, span.limit = w.limit;
            span.elastic = (w.elastic > 0 ? w.elastic : w.deflection) * service.stretch;
            span.x0 = HUGE_VAL;
            bool inside = true;
            for (int id : w.elements) {
                const auto at = std::find(out.elements.begin(), out.elements.end(), id);
                if (at == out.elements.end()) {
                    inside = false;
                    break;
                }
                const double start = in.starts[static_cast<std::size_t>(at - out.elements.begin())];
                span.x0 = std::min(span.x0, start), span.x1 = std::max(span.x1, start + m.length(id));
            }
            if (inside) in.spans.push_back(std::move(span));
        }
    const Design plain = designBeam(m, detail, out, in);
    // Fissura acima do limite: mais barras, em passos, enquanto isso resolver.
    const auto beyond = [&](const Design& d, int face) {
        return d.crackLimit > 0 ? d.cracks[static_cast<std::size_t>(face)].width / d.crackLimit : 0.0;
    };
    if (std::max(beyond(plain, 0), beyond(plain, 1)) <= 1 + 1e-6) return plain;
    Design tried = plain;
    for (int step = 0; step < 8; ++step) {
        for (int face = 0; face < 2; ++face)
            if (const double ratio = beyond(tried, face); ratio > 1 + 1e-6)
                in.extra[static_cast<std::size_t>(face)] *= std::clamp(std::pow(ratio, 0.7), 1.08, 1.5);
        if (in.extra[0] > 2.5 || in.extra[1] > 2.5) break;
        tried = designBeam(m, detail, out, in);
        if (tried.phiBottom <= 0 || tried.phiTop <= 0) break;
        if (std::max(beyond(tried, 0), beyond(tried, 1)) > 1 + 1e-6) continue;
        // Mais aço não pode ter criado outro problema.
        if (tried.failures.size() >= plain.failures.size()) break;
        tried.crackSteel = true;
        tried.notes.push_back("Aço aumentado para limitar a abertura das fissuras.");
        return tried;
    }
    return plain;
}
}

Design design(const StructuralModel& m, const std::vector<LoadCase<solver::Results>>& cases,
              const BeamDetail& detail, const ServiceLoads<solver::Results>& service) {
    return designFrom(
        m, cases, detail, service,
        [](const solver::Piece& piece, double s) {
            return Acting{piece.moment(s), piece.shear(s), piece.axial(s)};
        },
        solver::holds);
}

Design design(const StructuralModel& m, const std::vector<LoadCase<solver::Results3d>>& cases,
              const BeamDetail& detail, const ServiceLoads<solver::Results3d>& service) {
    using solver::Effort;
    return designFrom(
        m, cases, detail, service,
        [](const solver::Piece3d& piece, double s) {
            return Acting{piece.at(Effort::MomentZ, s), piece.at(Effort::ShearY, s), piece.at(Effort::Axial, s),
                          piece.at(Effort::Torsion, s), piece.at(Effort::MomentY, s)};
        },
        solver::holdsInSpace);
}

Design design(const StructuralModel& m, const solver::Results& results, const BeamDetail& detail) {
    return design(m, std::vector<LoadCase<solver::Results>>{{&results, detail.params.gammaF, {}}}, detail);
}

Design design(const StructuralModel& m, const solver::Results3d& results, const BeamDetail& detail) {
    return design(m, std::vector<LoadCase<solver::Results3d>>{{&results, detail.params.gammaF, {}}}, detail);
}
}
