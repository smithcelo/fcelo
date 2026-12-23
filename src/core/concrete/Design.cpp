#include "core/concrete/Design.h"

#include "core/concrete/Formulas.h"
#include "core/results/Checks.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <map>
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

struct Sample {
    double x = 0, m = 0, v = 0, n = 0;  // característicos
};

struct Geometry {
    double length = 0, bw = 0, h = 0;
};

// Uma face (inferior ou superior) armada com uma bitola.
struct Layout {
    std::vector<Bar> bars;
    std::vector<double> required;  // m² por estação
    Option option;
    double d = 0;                  // altura útil no ponto mais armado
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
std::vector<double> shifted(const std::vector<Sample>& s, double al, double sign, double gamma) {
    std::vector<double> out(s.size(), 0);
    std::size_t first = 0;
    for (std::size_t i = 0; i < s.size(); ++i) {
        while (s[first].x < s[i].x - al - 1e-9) ++first;
        for (std::size_t j = first; j < s.size() && s[j].x <= s[i].x + al + 1e-9; ++j)
            out[i] = std::max(out[i], sign * gamma * s[j].m);
    }
    return out;
}

struct Context {
    const Params& p;
    const std::vector<Sample>& samples;
    const Geometry& g;
    double phiStirrup;
    double shift;       // al
    double endShear;    // maior Vd nas extremidades apoiadas
    double noise;       // momento desprezível (N·m)
};

Layout layout(const Context& c, Face face, double phi) {
    Layout out;
    out.option.diameter = phi;
    const Params& p = c.p;
    const double bw = c.g.bw, h = c.g.h, length = c.g.length;
    const bool bottom = face == Face::Bottom;
    const double area = barArea(phi), hangerDiameter = std::min(kHanger, phi), hanger = barArea(hangerDiameter);
    const double gap = std::max({0.02, phi, 1.2 * p.aggregate});
    const double rowGap = std::max({0.02, phi, 0.5 * p.aggregate});
    const int perLayer = static_cast<int>(std::floor((bw - 2 * p.cover - 2 * c.phiStirrup + gap) / (phi + gap) + 1e-9));
    if (perLayer < 2) {
        out.option.reason = "não cabem duas barras na largura";
        return out;
    }

    const auto moments = shifted(c.samples, c.shift, bottom ? 1 : -1, p.gammaF);
    const double minimum = minimumRatio(p.fck) * bw * h;
    // Altura útil a partir do número de barras; começa com uma camada.
    const double face0 = p.cover + c.phiStirrup + phi / 2;
    double d = h - face0;
    int total = 2, continuous = 2;
    std::vector<int> need;
    for (int iteration = 0; iteration < 8; ++iteration) {
        out.required.assign(c.samples.size(), 0);
        double largest = 0;
        for (std::size_t i = 0; i < moments.size(); ++i) {
            if (moments[i] <= c.noise) continue;
            const double steel = requiredSteel(p, bw, d, moments[i]);
            if (steel < 0) {
                out.option.reason = "seção insuficiente para o momento (x/d > 0,45): aumente h ou fck";
                return out;
            }
            out.required[i] = std::max(steel, minimum);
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

    std::vector<double> across;
    for (int layer = 0; layer < layers; ++layer) {
        const int count = std::min(perLayer, total - layer * perLayer);
        const auto row = acrossPositions(count, p.cover + c.phiStirrup + phi / 2, bw);
        across.insert(across.end(), row.begin(), row.end());
    }

    const bool good = bottom;  // barras de cima: má aderência (a favor da segurança)
    const auto place = [&](int index, double diameter, double x0, double x1, double e0, double e1) {
        Bar bar;
        bar.face = face;
        bar.diameter = diameter;
        bar.layer = index / perLayer + 1;
        bar.hanger = !bottom && index < 2;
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
    Option option;
    int legs = 2, count = 0;
    double mass = 0;
};

Stirrups stirrups(const Params& p, const std::vector<Sample>& samples, const Geometry& g, double d, double phi) {
    Stirrups out;
    out.option.diameter = phi;
    if (phi > g.bw / 10 + 1e-9) {
        out.option.reason = "bitola maior que bw/10";
        return out;
    }
    const double vrd2 = shearCrushing(p, g.bw, d);
    double largest = 0;
    for (const auto& s : samples) largest = std::max(largest, p.gammaF * std::abs(s.v));
    const double legGap = g.bw - 2 * p.cover - phi;
    const double maximumLegGap = largest <= 0.2 * vrd2 ? std::min(d, 0.8) : std::min(0.6 * d, 0.35);
    out.legs = legGap > maximumLegGap ? 4 : 2;

    std::vector<double> spacing;
    for (const auto& s : samples) {
        const double vd = p.gammaF * std::abs(s.v);
        const double limit = vd <= 0.67 * vrd2 ? std::min(0.6 * d, 0.3) : std::min(0.3 * d, 0.2);
        const double wanted = std::min(limit, out.legs * barArea(phi) / requiredStirrups(p, g.bw, d, vd));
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
        if (out.zones.empty()) out.zones.push_back({samples[i].x, samples[i].x, spacing[i]});
        else if (std::abs(spacing[i] - out.zones.back().spacing) < 1e-9) out.zones.back().x1 = samples[i].x;
        else out.zones.push_back({out.zones.back().x1, samples[i].x, spacing[i]});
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
        for (std::size_t i = 0; i + 1 < out.zones.size();)
            if (std::abs(out.zones[i].spacing - out.zones[i + 1].spacing) < 1e-9) {
                out.zones[i].x1 = out.zones[i + 1].x1;
                out.zones.erase(out.zones.begin() + i + 1);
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

std::string paramError(const Params& p) {
    if (!(p.fck >= 20e6 && p.fck <= kMaxFck)) return "O fck deve estar entre 20 e 50 MPa.";
    if (!(p.fyk >= 250e6 && p.fyk <= 600e6) || !(p.fywk >= 250e6 && p.fywk <= 600e6))
        return "O fyk do aço deve estar entre 250 e 600 MPa.";
    if (!(p.cover >= 0.015 && p.cover <= 0.1)) return "O cobrimento deve estar entre 1,5 e 10 cm.";
    if (!(p.gammaF >= 1) || !(p.gammaC >= 1) || !(p.gammaS >= 1) || !(p.gammaF <= 3) || !(p.gammaC <= 3) ||
        !(p.gammaS <= 3))
        return "Os coeficientes de segurança devem estar entre 1 e 3.";
    if (!(p.aggregate >= 0.005 && p.aggregate <= 0.05)) return "Diâmetro do agregado inválido.";
    return {};
}
}

double Bar::length() const {
    const double hook = 15 * diameter;  // gancho a 90°, aproximado
    return x1 - x0 + (hook0 ? hook : 0) + (hook1 ? hook : 0);
}

bool Station::momentUnresisted() const {
    return (md >= 0 ? mrdPositive : mrdNegative) <= 0 && std::abs(md) > 500;
}

double Station::momentRatio() const {
    const double resisting = md >= 0 ? mrdPositive : mrdNegative;
    return resisting > 0 ? std::abs(md) / resisting : 0;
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
    for (const auto& bar : bars)
        if (x >= bar.x0 - 1e-9 && x <= bar.x1 + 1e-9) out.push_back(&bar);
    return out;
}

std::string checkBeam(const StructuralModel& m, std::vector<ElementId>& elements) {
    if (elements.empty()) return "Selecione as barras da viga.";
    if (!m.planar()) return "O detalhamento de estruturas 3D chega junto com o cálculo 3D.";
    for (ElementId id : elements) {
        if (!m.elements().count(id)) return "Uma barra do detalhamento não existe mais.";
        if (std::abs(m.direction(id).y) > 1e-6) return "Só vigas horizontais são detalhadas (há barra inclinada ou pilar).";
    }
    std::sort(elements.begin(), elements.end(), [&](ElementId a, ElementId b) {
        return m.position(m.elements().at(a).start).x < m.position(m.elements().at(b).start).x;
    });
    elements.erase(std::unique(elements.begin(), elements.end()), elements.end());
    for (std::size_t i = 1; i < elements.size(); ++i)
        if (m.elements().at(elements[i - 1]).end != m.elements().at(elements[i]).start)
            return "As barras selecionadas não formam uma viga contínua: selecione barras emendadas em linha.";
    const int section = m.elements().at(elements.front()).section;
    for (ElementId id : elements)
        if (m.elements().at(id).section != section) return "Todas as barras da viga precisam ter a mesma seção.";
    if (!section) return "Defina a seção das barras antes de detalhar.";
    const auto& s = m.sections().at(section);
    if (s.shape != "rectangle" && s.shape != "square")
        return "O detalhamento exige seção do tipo Retangular ou Quadrada, com as medidas.";
    return {};
}

Design design(const StructuralModel& m, const solver::Results& results, const BeamDetail& detail) {
    Design out;
    const Params& p = detail.params;
    out.elements.assign(detail.elements.begin(), detail.elements.end());
    if (auto error = checkBeam(m, out.elements); !error.empty()) {
        out.errors.push_back(error);
        return out;
    }
    if (auto error = paramError(p); !error.empty()) {
        out.errors.push_back(error);
        return out;
    }
    const auto& section = m.sections().at(m.elements().at(out.elements.front()).section);
    Geometry g;
    g.bw = section.dimensions.at(0);
    g.h = section.shape == "square" ? g.bw : section.dimensions.at(1);
    if (g.bw < 0.12 - 1e-9) out.notes.push_back("Largura menor que 12 cm, o mínimo para vigas.");

    // Esforços ao longo da viga.
    std::vector<Sample> samples;
    std::vector<double> starts;
    for (ElementId id : out.elements) {
        starts.push_back(g.length);
        for (const auto& piece : results.pieces) {
            if (piece.element != id) continue;
            const int steps = std::max(2, static_cast<int>(std::ceil((piece.s1 - piece.s0) / kStep - 1e-9)));
            for (int i = 0; i <= steps; ++i) {
                const double s = piece.s0 + (piece.s1 - piece.s0) * i / steps;
                samples.push_back({g.length + s, piece.moment(s), piece.shear(s), piece.axial(s)});
            }
        }
        g.length += m.length(id);
    }
    if (samples.empty()) {
        out.errors.push_back("Não há resultados para esta viga: calcule a estrutura.");
        return out;
    }
    std::stable_sort(samples.begin(), samples.end(), [](const Sample& a, const Sample& b) { return a.x < b.x; });
    out.length = g.length;
    out.width = g.bw;
    out.height = g.h;
    out.joints.assign(starts.begin() + 1, starts.end());

    // Apoios: nós da viga seguros por apoio ou pilar.
    for (std::size_t i = 0; i <= out.elements.size(); ++i) {
        const ElementId id = out.elements[std::min(i, out.elements.size() - 1)];
        const auto& e = m.elements().at(id);
        if (solver::holds(m, i < out.elements.size() ? e.start : e.end, id))
            out.supports.push_back(i < out.elements.size() ? starts[i] : g.length);
    }

    double largestMoment = 0, largestShear = 0, largestAxial = 0, endShear = 0;
    for (const auto& s : samples) {
        largestMoment = std::max(largestMoment, p.gammaF * std::abs(s.m));
        largestShear = std::max(largestShear, p.gammaF * std::abs(s.v));
        largestAxial = std::max(largestAxial, p.gammaF * std::abs(s.n));
    }
    for (double x : out.supports) {
        const bool first = x < 1e-6, last = x > g.length - 1e-6;
        const auto& s = first ? samples.front() : samples.back();
        // Apoio extremo sem momento: a armadura de baixo recebe al/d · Vd.
        if ((first || last) && std::abs(s.m) * p.gammaF <= 0.02 * largestMoment)
            endShear = std::max(endShear, p.gammaF * std::abs(s.v));
    }

    const double guess = g.h - p.cover - 0.0063 - 0.008;
    if (guess <= 0.05) {
        out.errors.push_back("A seção é baixa demais para o cobrimento escolhido (b = " + fixed(g.bw * 100, 1) +
                             " cm, h = " + fixed(g.h * 100, 1) + " cm: confira as medidas e a unidade).");
        return out;
    }
    if (largestShear > shearCrushing(p, g.bw, guess))
        out.failures.push_back("Cortante acima de VRd2 (esmagamento do concreto): aumente a seção ou o fck.");

    // Estribos: primeiro a bitola, porque ela muda a largura útil.
    for (double phi : stirrupDiameters()) out.stirrupOptions.push_back(stirrups(p, samples, g, guess, phi).option);
    out.phiStirrup = p.phiStirrup;
    if (out.phiStirrup == 0) {
        const Option* best = bestStirrup(out.stirrupOptions);
        out.phiStirrup = best ? best->diameter : 0.0063;
    }

    // Decalagem do modelo I (entre d/2 e d).
    const double vc = shearConcrete(p, g.bw, guess);
    out.shift = largestShear > vc ? std::clamp(guess * largestShear / (2 * (largestShear - vc)), 0.5 * guess, guess)
                                  : guess;

    const Context context{p, samples, g, out.phiStirrup, out.shift, endShear, std::max(1.0, 1e-3 * largestMoment)};
    Layout faces[2];
    for (const Face face : {Face::Bottom, Face::Top}) {
        auto& options = face == Face::Bottom ? out.bottomOptions : out.topOptions;
        const double chosen = face == Face::Bottom ? p.phiBottom : p.phiTop;
        std::optional<Layout> best;
        std::string reason;
        for (double phi : barDiameters()) {
            Layout candidate = layout(context, face, phi);
            options.push_back(candidate.option);
            if (!candidate.option.feasible) {
                reason = candidate.option.reason;
                if (chosen != phi) continue;
            }
            if (chosen == phi || (chosen == 0 && (!best || score(candidate.option) < score(best->option))))
                best = std::move(candidate);
        }
        const char* const name = face == Face::Bottom ? "inferior" : "superior";
        if (!best || !best->option.feasible) {
            // Passando do limite da seção, diz quanto falta e o que mudar.
            const double sign = face == Face::Bottom ? 1 : -1;
            double acting = 0;
            for (const auto& s : samples) acting = std::max(acting, sign * p.gammaF * s.m);
            const double limit = resistingMoment(p, g.bw, guess, 1.0);  // área sobrando: trava em x/d = 0,45
            std::string why = best ? "φ" + millimetres(chosen) + " não serve (" + best->option.reason + ")."
                                   : reason + ".";
            if (acting > limit) {
                why = "o momento de cálculo (" + fixed(acting / 1000, 0) +
                      " kN·m) passa do que esta seção aguenta sem armadura dupla (cerca de " +
                      fixed(limit / 1000, 0) + " kN·m). ";
                double needed = std::ceil(g.h * 20 + 1e-6) / 20;
                while (needed < 3 &&
                       resistingMoment(p, g.bw, needed - p.cover - 0.0063 - 0.02, 1.0) < 1.05 * acting)
                    needed += 0.05;
                why += needed < 3 ? "Aumente a altura para uns " + fixed(needed * 100, 0) + " cm ou mais, ou o fck."
                                  : std::string("Aumente a seção.");
                why += " O programa não calcula armadura dupla.";
            }
            out.failures.push_back(std::string("Armadura ") + name + ": " + why);
            continue;
        }
        faces[static_cast<int>(face)] = std::move(*best);
    }
    const Layout& bottom = faces[0];
    const Layout& top = faces[1];
    out.phiBottom = bottom.option.feasible ? bottom.option.diameter : 0;
    out.phiTop = top.option.feasible ? top.option.diameter : 0;
    out.phiHanger = top.option.feasible ? std::min(kHanger, out.phiTop) : 0;
    out.d = bottom.option.feasible ? bottom.d : guess;
    out.dTop = top.option.feasible ? top.d : guess;

    const double d = std::min(out.d, out.dTop);
    const Stirrups web = stirrups(p, samples, g, d, out.phiStirrup);
    if (web.option.feasible) {
        out.zones = web.zones;
        out.legs = web.legs;
        out.stirrupCount = web.count;
        out.stirrupMass = web.mass;
    } else {
        out.failures.push_back("Estribos φ" + millimetres(out.phiStirrup) + " não servem (" + web.option.reason + ").");
    }

    for (const Layout* face : {&bottom, &top}) out.bars.insert(out.bars.end(), face->bars.begin(), face->bars.end());

    // Armadura de pele em vigas com mais de 60 cm.
    if (g.h > 0.6 + 1e-9) {
        const double phi = 0.008;
        const double between = std::min(d / 3, 0.2);
        const int count = std::max(ceilCount(0.001 * g.bw * g.h, barArea(phi)),
                                   static_cast<int>(std::ceil((g.h - 2 * p.cover) / between)) - 1);
        for (int i = 1; i <= count; ++i)
            for (const bool right : {false, true}) {
                Bar bar;
                bar.face = Face::Skin;
                bar.diameter = phi;
                bar.x0 = bar.effective0 = p.cover;
                bar.x1 = bar.effective1 = g.length - p.cover;
                bar.across = right ? g.bw - p.cover - out.phiStirrup - phi / 2 : p.cover + out.phiStirrup + phi / 2;
                bar.height = p.cover + (g.h - 2 * p.cover) * i / (count + 1);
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

    // Estações: o que a viga aguenta em cada ponto.
    std::size_t zone = 0;
    bool excess = false, ductility = false;
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const auto& s = samples[i];
        Station st;
        st.x = s.x;
        st.md = p.gammaF * s.m;
        st.vd = p.gammaF * s.v;
        st.nd = p.gammaF * s.n;
        if (bottom.option.feasible) st.requiredBottom = bottom.required[i];
        if (top.option.feasible) st.requiredTop = top.required[i];
        double firstBottom = 0, firstTop = 0;  // área × distância à face
        for (const auto& bar : out.bars) {
            if (bar.face == Face::Skin || s.x < bar.effective0 - 1e-9 || s.x > bar.effective1 + 1e-9) continue;
            const double a = barArea(bar.diameter);
            if (bar.face == Face::Bottom) {
                st.steelBottom += a;
                firstBottom += a * bar.height;
            } else {
                st.steelTop += a;
                firstTop += a * (g.h - bar.height);
            }
        }
        if (st.steelBottom > 0) {
            const double depth = g.h - firstBottom / st.steelBottom;
            st.mrdPositive = resistingMoment(p, g.bw, depth, st.steelBottom);
            if (st.md > st.mrdPositive * 0.98 && neutralAxisRatio(p, g.bw, depth, st.steelBottom) > 0.45 + 1e-6)
                ductility = true;
        }
        if (st.steelTop > 0) st.mrdNegative = resistingMoment(p, g.bw, g.h - firstTop / st.steelTop, st.steelTop);
        if (st.steelBottom + st.steelTop > 0.04 * g.bw * g.h) excess = true;
        while (zone + 1 < out.zones.size() && s.x > out.zones[zone].x1 + 1e-9) ++zone;
        if (!out.zones.empty()) {
            st.spacing = out.zones[zone].spacing;
            st.vrd = std::min(shearCrushing(p, g.bw, d),
                              shearConcrete(p, g.bw, d) +
                                  out.legs * barArea(out.phiStirrup) / st.spacing * 0.9 * d * fywd(p));
        }
        out.momentUnresisted = out.momentUnresisted || st.momentUnresisted();
        out.shearUnresisted = out.shearUnresisted || st.shearUnresisted();
        out.momentRatio = std::max(out.momentRatio, st.momentRatio());
        out.shearRatio = std::max(out.shearRatio, st.shearRatio());
        out.stations.push_back(st);
    }
    if (out.momentRatio > 1 + 1e-6) out.failures.push_back("Há ponto com momento acima do resistente.");
    if (excess) out.failures.push_back("A armadura passa de 4% da seção: aumente a seção.");
    if (ductility) out.notes.push_back("O arredondamento das barras leva x/d acima de 0,45: prefira outra bitola.");

    // Recados sobre ancoragem, emendas e o que não é verificado.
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
    if (std::abs(samples.front().m) * p.gammaF > 0.05 * largestMoment ||
        std::abs(samples.back().m) * p.gammaF > 0.05 * largestMoment)
        out.notes.push_back("Há momento na extremidade (engaste ou pórtico): as barras precisam ancorar dentro do "
                            "apoio com " + fixed(anchorageLength(p, std::max(out.phiTop, out.phiBottom), false) * 100, 0) +
                            " cm, comprimento que não está desenhado.");
    if (std::any_of(out.bars.begin(), out.bars.end(), [](const Bar& b) { return b.length() > kStock; }))
        out.notes.push_back("Há barras com mais de 12 m: preveja emendas, que não são detalhadas.");
    if (largestAxial > 0.1 * g.bw * g.h * fcd(p))
        out.notes.push_back("A viga tem força normal relevante, que não é considerada (flexão composta).");
    else if (largestAxial > 1000)
        out.notes.push_back("A força normal da viga é pequena e foi desprezada.");
    return out;
}
}
