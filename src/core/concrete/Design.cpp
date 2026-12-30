#include "core/concrete/Design.h"

#include "core/concrete/BeamLayout.h"
#include "core/concrete/Formulas.h"
#include "core/concrete/Schedule.h"
#include "core/concrete/Section.h"
#include "core/materials/Presets.h"
#include "core/results/Checks.h"
#include "core/sections/Shapes.h"
#include "core/slabs/Slabs.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <map>
#include <numbers>
#include <optional>

namespace viga::concrete {
namespace {
using namespace detail;
using model::ElementId;
using model::StructuralModel;

constexpr double kStep = 0.02;       // distância máxima entre estações (m)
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

// Torção em cada estação (valores de cálculo).
struct Twist {
    double td = 0;
    double leg = 0;   // A90/s por ramo externo (m²/m)
    double asl = 0;   // armadura longitudinal total (m²)
    double hung = 0;  // laje pendurada em viga invertida: m²/m, em todos os ramos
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
            section.bars.push_back({bar->across - g.box() / 2, bar->height - yc - (bar->face == Face::Top ? out.sinkAt(st.x) : bar->face == Face::Bottom ? -out.sinkAt(st.x, Face::Bottom) : 0), area});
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

double score(const Option& o) {
    // Menos aço, penalizando muitas barras e mais camadas: a terceira só quando não há outro jeito.
    return o.mass * (1 + 0.03 * std::max(0, o.bars - 4) + (o.layers == 2 ? 0.06 : o.layers > 2 ? 0.30 : 0.0));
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
        const double perLeg = std::max(shear + twist[i].leg + twist[i].hung / out.legs, minimumStirrups(p, g.bw) / out.legs);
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

double Bar::length() const { return x1 - x0 + leg0 + leg1; }

double Design::first() const {
    double x = 0;
    for (const auto& bar : bars) x = std::min(x, bar.x0);
    return x;
}

double Design::last() const {
    double x = length;
    for (const auto& bar : bars) x = std::max(x, bar.x1);
    return x;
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

double Design::sinkAt(double x, Face face) const {
    if (face != Face::Top && face != Face::Bottom) return 0;
    const bool bottom = face == Face::Bottom;
    if (bottom) {
        // Inteira até 50 cm do nó, e daí volta ao cobrimento em mais 50 cm.
        double most = 0;
        for (const auto& c : crossings)
            if (c.bottom) most = std::max(most, c.loss * std::clamp((1.0 - std::abs(c.x - x)) / 0.5, 0.0, 1.0));
        return most;
    }
    const Crossing* nearest = nullptr;
    double least = 0;
    for (const auto& c : crossings) {
        if (c.bottom) continue;
        if (const double away = std::abs(c.x - x); !nearest || away < least) nearest = &c, least = away;
    }
    if (!nearest) return slabSink;
    // Um apoio sem cruzamento mais perto manda no trecho dele.
    for (double s : supports)
        if (std::abs(s - x) < least - 1e-9) return slabSink;
    return nearest->loss + slabSink;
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
    std::array<End, 2> ends;
    std::vector<Crossing> crossings;
    std::array<int, 2> most{};
    std::vector<BeamSupport> at;   // iguais a supports, com a peça que segura
    std::vector<Sample> samples;
    std::vector<double> starts;    // x do início de cada elemento
    std::vector<double> supports;  // x de cada apoio
    double length = 0;
    std::array<double, 2> extra{1, 1};
    std::vector<ServiceSpan> spans;
    bool service = false;
    std::vector<Hanging> hangings;  // só o cruzamento e a força
    slabs::Beside slab;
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
        const double a = barArea(bar.diameter), at = (face == Face::Bottom ? bar.height : h - bar.height) + design.sinkAt(x, face);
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
        span.inertiaRatio = (g.model > 0 ? g.model : g.inertia) / inertia;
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

std::string centimetres(double value) { return fixed(value * 100, 0) + " cm"; }

// O que dizer da ancoragem nas pontas e do espaço para concretar.
void anchorageNotes(const StructuralModel& m, const Params& p, Design& out, const Layout& top) {
    for (const auto& a : out.anchors) {
        const std::string where = a.support == SupportKind::Beam ? "na viga " + m.elementNames({a.element})
                                                                 : "no pilar " + m.elementNames({a.element});
        const std::string bars = std::string("as barras ") + (a.top ? "de cima" : "de baixo") + " (φ" + millimetres(a.diameter) + ")";
        if (a.hairpins > 0) {
            out.notes.push_back("Apoio em x = " + fixed(a.x, 2) + " m, " + where + ": " + bars + " pedem " +
                                centimetres(std::ceil(a.needed * 100 - 1e-6) / 100) + " e há " + centimetres(a.available) + ". " +
                                std::to_string(a.hairpins) + " grampo(s) φ" + millimetres(a.hairpinDiameter) +
                                " completam a ancoragem.");
        } else if (!a.ok) {
            out.failures.push_back("Ancoragem em x = " + fixed(a.x, 2) + " m, " + where + ": " + bars + " pedem " +
                                   centimetres(std::ceil(a.needed * 100 - 1e-6) / 100) + " dentro do apoio" +
                                   (a.longBend ? ", mesmo com dobra comprida," : ", com gancho,") + " e há " + centimetres(a.available) +
                                   ". Aumente o apoio na direção da viga ou use bitola mais fina.");
        }
    }
    if (top.tight)
        out.notes.push_back("Entre as barras de cima não passa a agulha do vibrador (" + fixed(p.vibrator * 1000, 0) +
                            " mm): preveja por onde concretar.");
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
    out.holders = in.at;
    out.crossings = in.crossings;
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
        if (in.ends[last ? 1 : 0].known) continue;  // conferido com a largura real
        if ((first || last) && s.largest() <= 0.02 * largestMoment) endShear = std::max(endShear, std::abs(s.v));
    }

    // A laje do piso como mesa: vale com o topo da viga no piso. A inércia do cálculo continua a da alma.
    if (p.slabFlange && !tee && in.slab.some && std::abs(p.drop) < 0.01) {
        const double most = effectiveWidth({g.length, g.bw, g.h, 1e6}, in, largestMoment), side = (most - g.bw) / 2;
        const double left = std::min(side, in.slab.free[0]), right = std::min(side, in.slab.free[1]);
        const double flange = std::min(in.slab.flange, g.h - 0.05);
        if (left + right > 0.05 && flange >= 0.04 - 1e-9)
            if (const auto whole = sections::compute("t", {g.h, g.bw + left + right, g.bw, flange})) {
                g.slab = true, g.model = g.inertia;
                g.bf = g.beff = g.bw + left + right, g.hf = flange;
                g.inertia = whole->inertia, g.yBottom = whole->bottom, g.yTop = whole->top;
                g.minimum = whole->area;
                out.slabFlange = g.beff, out.slabFlangeThickness = flange;
            }
    }
    const double guess = g.h - p.cover - 0.0063 - 0.008;
    if (guess <= 0.05) {
        out.errors.push_back("A seção é baixa demais para o cobrimento escolhido (b = " + fixed(g.bw * 100, 1) +
                             " cm, h = " + fixed(g.h * 100, 1) + " cm: confira as medidas e a unidade).");
        return out;
    }
    if (g.slab) {
    } else if (g.flanged()) {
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

    // Viga invertida: a laje chega embaixo e precisa ser pendurada no topo (NBR 6118, 18.3.6), a mais que
    // o cortante. A carga é a queda do cortante entre estações, com o peso da viga junto, a favor da segurança.
    if (p.drop < -0.02 && in.slab.some) {
        const double share = std::min(1.0, (in.slab.thickness - p.drop) / g.h);
        for (std::size_t i = 0; i + 1 < samples.size(); ++i) {
            const double dx = samples[i + 1].x - samples[i].x;
            if (dx < 1e-4 || samples[i].cases.size() != samples[i + 1].cases.size()) continue;
            double load = 0;
            for (std::size_t c = 0; c < samples[i].cases.size(); ++c) load = std::max(load, (samples[i].cases[c].v - samples[i + 1].cases[c].v) / dx);
            for (std::size_t k : {i, i + 1}) twist[k].hung = std::max(twist[k].hung, load * share / fywd(p));
            out.slabHung = std::max(out.slabHung, load);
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
                    std::max(1.0, 1e-3 * largestMoment), combined, in.extra, {}, {edge, edge}, in.ends,
                    {shifted(samples, out.shift, true), shifted(samples, out.shift, false)}};
    // A carga da própria ponta, no apoio de largura conhecida.
    for (std::size_t side = 0; side < 2; ++side) {
        const Sample& s = side ? samples.back() : samples.front();
        End& end = context.ends[side];
        end.shear = std::abs(s.v), end.tension = combined ? s.tension : 0;
        end.high = std::max(s.high, 0.0), end.low = std::min(s.low, 0.0);
        end.from = 0, end.to = g.length;
        for (double x : out.supports) {
            if (side == 0 && x > 1e-6) end.to = std::min(end.to, x);
            if (side == 1 && x < g.length - 1e-6) end.from = std::max(end.from, x);
        }
    }
    // As barras de cima da laje cruzam a viga na altura do estribo dela; o que passar disso empurra as da viga.
    if (in.slab.some && p.drop > -0.01) {
        out.slabSink = std::max(0.0, in.slab.bars - std::max(p.drop, 0.0) - p.cover - out.phiStirrup);
        if (out.slabSink < 0.0005) out.slabSink = 0;
    }
    for (const bool top : {false, true}) {
        const bool any = (top && out.slabSink > 0) || std::any_of(out.crossings.begin(), out.crossings.end(), [top](const Crossing& c) { return c.bottom != top; });
        if (any)
            for (const auto& s : samples) context.sink[top ? 1 : 0].push_back(out.sinkAt(s.x, top ? Face::Top : Face::Bottom));
    }
    context.most = out.most = in.most;
    Layout faces[2];
    std::vector<std::string> refused;
    const auto arrange = [&] {
        refused.clear();
        faces[0] = faces[1] = {};
        for (const Face face : {Face::Bottom, Face::Top}) {
            auto& options = face == Face::Bottom ? out.bottomOptions : out.topOptions;
            options.clear();
            const double chosen = face == Face::Bottom ? p.phiBottom : p.phiTop;
            const double second = face == Face::Bottom ? p.phiBottom2 : p.phiTop2;
            const Flange compressed =
                g.flanged() && (face == Face::Bottom) == g.flangeTop ? Flange{g.beff, g.hf} : Flange{};
            const bool carries = !context.pressed[static_cast<std::size_t>(face)].empty();
            std::optional<Layout> best;
            std::string reason;
            // Aço comprimido longe da borda trabalha pouco: menos camadas valem mais aço. Bitola
            // que não ancora no apoio só serve se nenhuma ancorar.
            const auto better = [&](const Layout& a, const Layout& b) {
                if (a.anchored() != b.anchored()) return a.anchored();
                const auto value = [&](const Option& o) { return score(o) * (carries ? 1 + 0.2 * (o.layers - 1) : 1); };
                return value(a.option) < value(b.option);
            };
            for (double phi : barDiameters()) {
                Layout candidate = chosen == phi && second > 0 && std::abs(second - phi) > 1e-9
                                       ? layout(context, face, std::max(phi, second), std::min(phi, second))
                                       : layout(context, face, phi);
                options.push_back(candidate.option);
                if (!candidate.option.feasible) {
                    reason = candidate.option.reason;
                    if (chosen != phi) continue;
                }
                if (chosen == phi || (chosen == 0 && (!best || better(candidate, *best)))) best = std::move(candidate);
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
        // Duas bitolas vizinhas: só quando poupam 5% do aço longitudinal da viga ou uma camada.
        if (!p.mixed || !faces[0].option.feasible || !faces[1].option.feasible) return;
        const double total = faces[0].option.mass + faces[1].option.mass;
        for (const Face face : {Face::Bottom, Face::Top}) {
            if ((face == Face::Bottom ? p.phiBottom : p.phiTop) > 0) continue;
            Layout& single = faces[static_cast<int>(face)];
            if (single.option.bars <= 2 && single.option.layers == 1) continue;  // já é o mínimo de barras
            std::optional<Layout> best;
            const auto& all = barDiameters();
            for (std::size_t i = 0; i + 1 < all.size(); ++i) {
                Layout candidate = layout(context, face, all[i + 1], all[i]);
                if (!candidate.option.feasible || candidate.anchored() < single.anchored()) continue;
                if (!best || score(candidate.option) < score(best->option)) best = std::move(candidate);
            }
            if (!best) continue;
            const Option &one = single.option, &two = best->option;
            const bool lighter = one.mass - two.mass >= 0.05 * total && two.layers <= one.layers;
            const bool shallower = two.layers < one.layers && two.mass <= 1.02 * one.mass;
            if (!lighter && !shallower) continue;
            (face == Face::Bottom ? out.bottomOptions : out.topOptions).push_back(two);
            single = std::move(*best);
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
    out.phiBottom2 = bottom.option.feasible ? bottom.option.thin : 0;
    out.phiTop2 = top.option.feasible ? top.option.thin : 0;
    for (const auto& bar : top.bars)
        if (bar.hanger) out.phiHanger = kHanger;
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

    for (const Layout* face : {&bottom, &top}) {
        out.bars.insert(out.bars.end(), face->bars.begin(), face->bars.end());
        out.anchors.insert(out.anchors.end(), face->anchors.begin(), face->anchors.end());
    }
    anchorageNotes(m, p, out, top);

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
        // Na laje do piso, quem costura é a armadura da própria laje.
        if (g.slab) out.slabSewing = required;
        for (double phi : g.slab ? std::vector<double>{} : std::vector<double>{0.0063, 0.008, 0.010, 0.0125}) {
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
        if (!g.slab && !out.flange.count) out.failures.push_back("Ligação mesa-alma: a armadura transversal não cabe na mesa.");
        // Barras construtivas nas pontas da mesa, para amarrar as transversais.
        for (const bool right : {false, true}) {
            if (g.slab) break;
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
                   std::abs(o.x1 - bar.x1) < 1e-6 && o.hanger == bar.hanger && std::abs(o.leg0 - bar.leg0) < 1e-6 &&
                   std::abs(o.leg1 - bar.leg1) < 1e-6;
        });
        if (same == out.positions.end()) {
            out.positions.push_back({static_cast<int>(out.positions.size()) + 1, bar.face, bar.diameter, 0, bar.x0,
                                     bar.x1, bar.length(), 0, bar.hanger, bar.leg0, bar.leg1});
            same = std::prev(out.positions.end());
        }
        ++same->quantity;
        same->mass += bar.length() * barMass(bar.diameter);
        bar.position = same->number;
        out.steelMass += bar.length() * barMass(bar.diameter);
    }
    out.steelMass += out.flange.mass;
    for (const auto& a : out.anchors) out.hairpinMass += a.hairpins * a.hairpinLength * barMass(a.hairpinDiameter);
    out.steelMass += out.hairpinMass;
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
                firstBottom += a * (bar.height + (context.sink[0].empty() ? 0 : context.sink[0][i]));
            } else {
                st.steelTop += a;
                firstTop += a * (g.h - bar.height + (context.sink[1].empty() ? 0 : context.sink[1][i]));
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
            const double free = std::max(0.0, out.legs * leg - 2 * twisting - twist[i].hung);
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
    for (const auto& c : out.crossings)
        if (!c.bottom) out.notes.push_back("Em x = " + fixed(c.x, 2) + " m as barras de cima passam por baixo das da " + m.elementNames({c.over}) +
                            ", mais solicitada ali: a altura útil perde " + fixed(c.loss * 100, 1) + " cm.");
    std::string rising;
    for (const auto& c : out.crossings)
        if (c.bottom) rising += (rising.empty() ? "" : "; ") + fixed(c.x, 2) + " m, " + fixed(c.loss * 1000, 0) + " mm sobre as da " + m.elementNames({c.over});
    if (!rising.empty())
        out.notes.push_back("As barras de baixo passam por cima das da outra viga em x = " + rising + ". A altura útil já desconta isso junto do nó.");
    if (out.slabSink > 0)
        out.notes.push_back("As barras de cima da laje cruzam a viga e descem as dela " + fixed(out.slabSink * 1000, 0) + " mm, já descontados. Com cobrimento da viga maior que o da laje isso não acontece.");
    if (out.slabHung > 0)
        out.notes.push_back("Viga invertida: os estribos também penduram a laje (até " + fixed(out.slabHung / 1000, 1) + " kN/m), além do cortante (NBR 6118, 18.3.6). As barras de baixo da laje passam por cima das de baixo da viga.");
    if (g.slab)
        out.notes.push_back("Laje como mesa: " + fixed(g.beff * 100, 0) + " cm de largura e " + fixed(g.hf * 100, 0) + " cm de espessura (NBR 6118, 14.6.2.2). A armadura da laje que cruza a viga precisa ter pelo menos " +
                            fixed(out.slabSewing * 1e4, 2) + " cm²/m (18.3.7). Os esforços continuam os da seção retangular.");
    if (!out.hangings.empty())
        out.notes.push_back("Armadura de suspensão (NBR 6118, 18.3.6) somada aos estribos onde outra viga se apoia "
                            "nesta, com os topos nos níveis informados no detalhamento de cada uma.");
    for (const auto& hanging : out.hangings)
        if (hanging.below > 0.005)
            out.notes.push_back("Em x = " + fixed(hanging.x, 2) + " m, o fundo da viga que chega (" + m.elementNames(hanging.carried) +
                                ") fica " + centimetres(hanging.below) + " abaixo do fundo desta: as barras de baixo dela passam por "
                                "fora e os estribos de suspensão precisam descer até elas. Prefira inverter quem apoia quem.");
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
        if (g.flanged() && !g.slab)
            out.notes.push_back("Em seção T a torção foi toda atribuída ao retângulo da alma (a favor da segurança).");
        out.notes.push_back("Se a torção for só de compatibilidade, a norma permite reduzir a rigidez à torção no "
                            "cálculo (menu Analisar). Confira o item na norma antes de usar.");
    }
    if (g.flanged() && !g.slab) {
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
        if (!(end > 0))
            for (const auto& bar : bottom.bars)
                if (bar.hook1) end += barArea(bar.diameter);
        const double phi = out.phiBottom;
        const double calculated = out.shift / out.d * endShear / fyd(p);
        const double anchorage = std::max({0.7 * anchorageLength(p, phi, true) * std::min(calculated / end, 1.0),
                                           8 * phi, 0.06});
        out.notes.push_back("Apoio extremo: as barras de baixo precisam entrar pelo menos " + fixed(anchorage * 100, 0) +
                            " cm no apoio, com gancho. Confira a largura do apoio.");
    }
    if ((!in.ends[0].known && samples.front().largest() > 0.05 * largestMoment) ||
        (!in.ends[1].known && samples.back().largest() > 0.05 * largestMoment))
        out.notes.push_back("Há momento na extremidade (engaste ou pórtico): as barras precisam ancorar dentro do "
                            "apoio com " + fixed(anchorageLength(p, std::max(out.phiTop, out.phiBottom), false) * 100, 0) +
                            " cm, comprimento que não está desenhado.");
    for (std::size_t side = 0; side < 2; ++side)
        if (in.ends[side].known && in.ends[side].through)
            out.notes.push_back(std::string("Outra viga continua depois da ponta ") + (side ? "direita" : "esquerda") +
                                ": as barras passam retas pelo apoio. Detalhadas juntas, as duas teriam barras corridas.");
    if (std::any_of(out.bars.begin(), out.bars.end(), [](const Bar& b) { return b.length() > kStock; }))
        out.notes.push_back("Há barras com mais de 12 m: preveja emendas, que não são detalhadas.");
    return out;
}

double webOf(const StructuralModel& m, ElementId id) {
    const auto& s = m.sections().at(m.elements().at(id).section);
    return s.shape == "t" || s.shape == "t_inverted" ? s.dimensions[2] : s.dimensions[0];
}

// Com a largura dos pilares no cálculo: dentro deles vale o momento da face, e nunca menos que 0,65
// do momento no eixo (EN 1992-1-1, 5.3.2.2 (3)).
void faceMoments(BeamInput& in) {
    for (const auto& support : in.at) {
        if (support.kind != SupportKind::Column) continue;
        const double from = support.x - support.before, to = support.x + support.after;
        const Sample *left = nullptr, *right = nullptr;
        for (const auto& s : in.samples) {
            if (s.x <= from + 1e-9) left = &s;
            if (!right && s.x >= to - 1e-9) right = &s;
        }
        const auto faces = std::array{left ? *left : Sample{}, right ? *right : Sample{}};
        for (auto& s : in.samples) {
            if (s.x < from - 1e-9 || s.x > to + 1e-9) continue;
            const bool before = s.x < support.x - 1e-9 || (std::abs(s.x - support.x) <= 1e-9 && !right);
            const Sample& face = faces[before ? 0 : 1];
            if (face.cases.size() != s.cases.size()) continue;  // o apoio passa da ponta da viga
            const auto limited = [](double axis, double at) { return axis < at ? std::max(axis, std::min(at, 0.65 * axis)) : axis; };
            Sample cut = s;
            cut.cases.clear(), cut.high = cut.low = 0;
            for (std::size_t c = 0; c < s.cases.size(); ++c) {
                Acting a = s.cases[c];
                if (a.m < 0) a.m = limited(a.m, face.cases[c].m);
                cut.add(a);
            }
            cut.quasi = s.quasi < 0 ? limited(s.quasi, face.quasi) : s.quasi;
            cut.crackLow = s.crackLow < 0 ? limited(s.crackLow, face.crackLow) : s.crackLow;
            s = cut;
        }
    }
}

// Onde outra viga cruza esta com o topo no mesmo nível, as barras de cima de uma passam por baixo
// das da outra. Passa por baixo a de menor momento negativo no nó; empatadas, a de número maior. As
// duas vigas fazem a mesma conta, cada uma no seu detalhamento, e chegam à mesma resposta.
// hogging(barra, no começo): o maior momento negativo de cálculo naquela ponta, em módulo.
// Embaixo é o contrário: quem se apoia na outra viga, ou tem o menor momento positivo no pilar, passa por
// cima. sagging: o mesmo para o positivo; spanning(barra): o maior positivo ao longo dela.
template <class Hogging, class Sagging, class Spanning>
std::vector<Crossing> crossingsOf(const StructuralModel& m, const std::vector<ElementId>& elements,
                                  const std::vector<double>& starts, double length, const Params& p, const std::vector<BeamSupport>& holders,
                                  Hogging hogging, Sagging sagging, Spanning spanning) {
    constexpr double kSameLevel = 0.03;  // topos mais afastados que isto não se encontram (m)
    std::vector<Crossing> out;
    const auto wayOf = [&](ElementId id) {
        const auto& e = m.elements().at(id);
        const auto a = m.point3d(e.start), b = m.point3d(e.end);
        const double run = std::hypot(b.x - a.x, b.y - a.y);
        return std::array{(b.x - a.x) / run, (b.y - a.y) / run};
    };
    const auto way = wayOf(elements.front());
    for (std::size_t k = 0; k <= elements.size(); ++k) {
        const auto& e = m.elements().at(elements[std::min(k, elements.size() - 1)]);
        const auto node = k < elements.size() ? e.start : e.end;
        const double here = k < elements.size() ? starts[k] : length;
        if (const auto low = [&]() -> std::optional<Crossing> {
                const double own = p.drop + beamDepth(m, elements.front()) - p.cover;  // fundo das barras, do piso para baixo
                double mine = 0, other = 0, deepest = -1e9;
                ElementId least = 0, theirs = 0, main = 0;
                for (ElementId id : m.elementsOf(node)) {
                    if (!m.level(id)) continue;
                    const auto section = m.sections().find(m.elements().at(id).section);
                    if (section == m.sections().end() || section->second.dimensions.empty()) continue;
                    const auto way_ = wayOf(id);
                    const double moment = sagging(id, m.elements().at(id).start == node);
                    if (std::abs(way[0] * way_[0] + way[1] * way_[1]) > 0.985) {
                        mine = std::max(mine, moment), least = least ? std::min(least, id) : id;
                        continue;
                    }
                    const int detail = m.detailOf(id);
                    const double level = beamDrop(m, id) + beamDepth(m, id) - (detail ? m.details().at(detail).params.cover : p.cover);
                    other = std::max(other, moment), theirs = theirs ? std::min(theirs, id) : id;
                    if (level > deepest) deepest = level, main = id;
                }
                if (!main) return {};
                const double gap = deepest - own;  // positivo: as desta já ficam mais altas
                if (std::abs(gap) >= 0.02) return {};
                const auto holder = std::find_if(holders.begin(), holders.end(), [here](const BeamSupport& s) { return std::abs(s.x - here) < 1e-6; });
                const bool carried = holder != holders.end() && holder->kind == SupportKind::Beam;
                if (holder == holders.end()) return {};  // é esta que segura: as dela ficam embaixo
                const double tie = std::max(1e-4 * std::max(mine, other), 500.0);
                if (!carried && (mine > other + tie || (std::abs(mine - other) <= tie && least < theirs))) return {};
                double bar = 0;
                if (const int id = m.detailOf(main)) bar = std::max(m.details().at(id).params.phiBottom, m.details().at(id).params.phiBottom2);
                if (!(bar > 0)) {
                    const double steel = requiredSteel(p, webOf(m, main), 0.9 * beamDepth(m, main), spanning(main));
                    bar = 0.0125;
                    for (double phi : barDiameters())
                        if (phi >= 0.0125 && phi <= 0.025 && (steel < 0 || 3 * barArea(bar) < steel)) bar = phi;
                }
                if (bar - gap < 0.001) return {};
                return Crossing{here, main, bar - gap, true};
            }())
            out.push_back(*low);
        // De cada lado: o momento, a menor barra e a que tem o maior momento.
        struct Side { double moment = -1; ElementId least = 0, main = 0; };
        std::array<Side, 2> sides;
        for (ElementId id : m.elementsOf(node)) {
            if (!m.level(id)) continue;
            const auto section = m.sections().find(m.elements().at(id).section);
            if (section == m.sections().end() || section->second.dimensions.empty()) continue;
            const auto other = wayOf(id);
            const double along = std::abs(way[0] * other[0] + way[1] * other[1]);
            const bool mine = along > 0.985;
            if (!mine && std::abs(beamDrop(m, id) - p.drop) >= kSameLevel) continue;
            Side& side = sides[mine ? 0 : 1];
            const double moment = hogging(id, m.elements().at(id).start == node);
            if (moment > side.moment) side.moment = moment, side.main = id;
            side.least = side.least ? std::min(side.least, id) : id;
        }
        if (!sides[1].main || sides[0].moment <= 500) continue;  // sem negativo aqui não há o que perder
        const double gap = sides[1].moment - sides[0].moment, tie = 1e-4 * std::max(sides[0].moment, sides[1].moment);
        if (gap < -tie || (std::abs(gap) <= tie && sides[0].least < sides[1].least)) continue;
        Crossing c;
        c.x = here;
        c.over = sides[1].main;
        // A bitola da outra: a escolhida à mão ou a que atende com três barras.
        if (const int id = m.detailOf(c.over)) {
            const auto& chosen = m.details().at(id).params;
            c.loss = std::max(chosen.phiTop, chosen.phiTop2);
        }
        if (!(c.loss > 0)) {
            const double depth = 0.9 * beamDepth(m, c.over), steel = requiredSteel(p, webOf(m, c.over), depth, sides[1].moment);
            c.loss = 0.0125;
            for (double phi : barDiameters())
                if (phi >= 0.0125 && phi <= 0.025 && (steel < 0 || 3 * barArea(c.loss) < steel)) c.loss = phi;
        }
        out.push_back(c);
    }
    return out;
}

// Vigas que se apoiam nesta: num nó sem apoio nem pilar, com viga transversal, o cortante
// cai o que ela descarrega. Se sobe, é esta que se apoia na outra.
std::vector<Hanging> hangingsOf(const StructuralModel& m, const Design& beam, const BeamInput& in,
                                const std::vector<std::size_t>& firsts, double drop) {
    std::vector<Hanging> out;
    const double height = beamDepth(m, beam.elements.front());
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
            const double step = (before ? before->cases[c].v : 0) - (after ? after->cases[c].v : 0);
            if (step > hanging.force) hanging.force = step, hanging.name = beam.cases[c];
        }
        if (hanging.force < 1000) continue;
        // Do topo desta viga até o fundo da que chega: só essa parte da altura precisa subir.
        double deepest = 0;
        for (ElementId id : hanging.carried)
            if (const double depth = beamDepth(m, id); depth > 0) deepest = std::max(deepest, depth + beamDrop(m, id) - drop);
        if (deepest > 0 && height > 0) hanging.ratio = std::min(1.0, deepest / height), hanging.below = std::max(0.0, deepest - height);
        hanging.x = k < in.starts.size() ? in.starts[k] : in.length;
        out.push_back(std::move(hanging));
    }
    return out;
}

// Junta esforços e apoios ao longo da viga. holds diz se o nó é um apoio.
template <class R, class Sampler, class Holds>
Design designFrom(const StructuralModel& m, const std::vector<LoadCase<R>>& cases, const BeamDetail& detail,
                  const ServiceLoads<R>& service, Sampler sample, Holds holds, std::array<int, 2> most, const std::vector<Crossing>& pushed) {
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
    in.most = most;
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
        const auto node = i < out.elements.size() ? e.start : e.end;
        if (!holds(m, node, id)) continue;
        in.supports.push_back(i < out.elements.size() ? in.starts[i] : in.length);
        const auto a = m.point3d(m.elements().at(out.elements.front()).start), b = m.point3d(m.elements().at(out.elements.front()).end);
        const double run = std::hypot(b.x - a.x, b.y - a.y);
        BeamSupport support = supportAt(m, node, out.elements, {(b.x - a.x) / run, (b.y - a.y) / run}, webOf(m, id));
        support.x = in.supports.back();
        if ((i == 0 || i == out.elements.size()) && support.kind != SupportKind::Point) {
            End& end = in.ends[i == 0 ? 0 : 1];
            end.known = true, end.through = support.through, end.kind = support.kind, end.element = support.element;
            end.inner = i == 0 ? support.after : support.before, end.outer = i == 0 ? support.before : support.after;
            end.lateral = support.side - webOf(m, id) / 2 + detail.params.cover + 0.005;
            end.height = support.height;
        }
        // O que a viga entrega ao nó: a diferença entre os momentos dos dois lados, na pior combinação.
        const Sample* before = i > 0 ? &in.samples[i < firsts.size() ? firsts[i] - 1 : in.samples.size() - 1] : nullptr;
        const Sample* after = i < firsts.size() ? &in.samples[firsts[i]] : nullptr;
        for (std::size_t c = 0; c < cases.size(); ++c)
            support.swing = std::max(support.swing, std::abs((before ? before->cases[c].m : 0) - (after ? after->cases[c].m : 0)));
        in.at.push_back(support);
    }
    if (std::any_of(cases.begin(), cases.end(), [](const auto& c) { return c.results->rigidJoints; })) faceMoments(in);
    in.hangings = hangingsOf(m, out, in, firsts, detail.params.drop);
    // Os trechos das barras que chegam aos nós desta viga, separados numa passada só por combinação.
    using Part = typename decltype(R::pieces)::value_type;
    std::map<ElementId, std::vector<std::vector<const Part*>>> around;
    for (ElementId id : out.elements)
        for (const auto node : {m.elements().at(id).start, m.elements().at(id).end})
            for (ElementId other : m.elementsOf(node))
                if (m.level(other)) around[other].resize(cases.size());
    for (std::size_t c = 0; c < cases.size(); ++c) {
        ElementId current = 0;
        std::vector<const Part*>* list = nullptr;
        for (const auto& piece : cases[c].results->pieces) {
            if (piece.element != current) {
                const auto found = around.find(current = piece.element);
                list = found == around.end() ? nullptr : &found->second[c];
            }
            if (list) list->push_back(&piece);
        }
    }
    // O maior momento de cálculo na ponta de uma barra, com o sinal pedido.
    const auto atEnd = [&](ElementId id, bool atStart, double sign) {
        double most = 0;
        const auto& parts = around.at(id);
        for (std::size_t c = 0; c < cases.size(); ++c) {
            const Part* last = nullptr;
            for (const Part* piece : parts[c])
                if (!last || (atStart ? piece->s0 < last->s0 : piece->s1 > last->s1)) last = piece;
            if (last) most = std::max(most, sign * cases[c].factor * sample(*last, atStart ? last->s0 : last->s1).m);
        }
        return most;
    };
    in.crossings = crossingsOf(
        m, out.elements, in.starts, in.length, detail.params, in.at, [&](ElementId id, bool atStart) { return atEnd(id, atStart, -1); },
        [&](ElementId id, bool atStart) { return atEnd(id, atStart, 1); },
        [&](ElementId id) {
            double most = 0;
            const auto& parts = around.at(id);
            for (std::size_t c = 0; c < cases.size(); ++c)
                for (const Part* piece : parts[c])
                    for (double share : {0.0, 0.25, 0.5, 0.75, 1.0}) most = std::max(most, cases[c].factor * sample(*piece, piece->s0 + (piece->s1 - piece->s0) * share).m);
            return most;
        });
    for (const auto& c : pushed) {
        const auto same = std::find_if(in.crossings.begin(), in.crossings.end(), [&](const Crossing& o) { return o.bottom == c.bottom && std::abs(o.x - c.x) < 1e-6; });
        if (same == in.crossings.end()) in.crossings.push_back(c);
        else if (c.loss > same->loss) *same = c;
    }
    in.slab = slabs::beside(m, out.elements, webOf(m, out.elements.front()), detail.params.slabFlange);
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
    // Com a laje como mesa, a armadura mínima também é a da seção T, e numa viga pouco carregada isso custa mais
    // do que a mesa poupa. Fica o que atende e, entre os dois, o mais leve.
    BeamDetail used = detail;
    Design plain = designBeam(m, used, out, in);
    if (plain.slabFlange > 0) {
        used.params.slabFlange = false;
        Design web = designBeam(m, used, out, in);
        if (plain.ok() && (!web.ok() || plain.steelMass + plain.stirrupMass < web.steelMass + web.stirrupMass)) used.params.slabFlange = true;
        else {
            if (web.ok() || !plain.ok()) web.notes.push_back("Laje como mesa: nesta viga não compensa (a armadura mínima da seção T é maior); ficou a seção retangular.");
            plain = std::move(web);
        }
    }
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
        tried = designBeam(m, used, out, in);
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
              const BeamDetail& detail, const ServiceLoads<solver::Results>& service, std::array<int, 2> most,
              const std::vector<Crossing>& pushed) {
    return designFrom(
        m, cases, detail, service,
        [](const solver::Piece& piece, double s) {
            return Acting{piece.moment(s), piece.shear(s), piece.axial(s)};
        },
        solver::holds, most, pushed);
}

Design design(const StructuralModel& m, const std::vector<LoadCase<solver::Results3d>>& cases,
              const BeamDetail& detail, const ServiceLoads<solver::Results3d>& service, std::array<int, 2> most,
              const std::vector<Crossing>& pushed) {
    using solver::Effort;
    return designFrom(
        m, cases, detail, service,
        [](const solver::Piece3d& piece, double s) {
            return Acting{piece.at(Effort::MomentZ, s), piece.at(Effort::ShearY, s), piece.at(Effort::Axial, s),
                          piece.at(Effort::Torsion, s), piece.at(Effort::MomentY, s)};
        },
        solver::holdsInSpace, most, pushed);
}

Design design(const StructuralModel& m, const solver::Results& results, const BeamDetail& detail) {
    return design(m, std::vector<LoadCase<solver::Results>>{{&results, detail.params.gammaF, {}}}, detail);
}

Design design(const StructuralModel& m, const solver::Results3d& results, const BeamDetail& detail) {
    return design(m, std::vector<LoadCase<solver::Results3d>>{{&results, detail.params.gammaF, {}}}, detail);
}
}
