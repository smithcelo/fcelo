#include "core/stairs/StairDesign.h"

#include "core/concrete/Formulas.h"
#include "core/slabs/SlabDesign.h"

#include <algorithm>
#include <cmath>

namespace viga::stairs {
namespace {
using model::StructuralModel;

constexpr double kCreep = 1.32, kPast = 0.05;  // a barra passa 5 cm do eixo da viga

std::string fixed(double value, int places) {
    char text[64];
    std::snprintf(text, sizeof text, "%.*f", places, value);
    std::string out = text;
    std::replace(out.begin(), out.end(), '.', ',');
    return out;
}

// Reta z = m x + b.
struct Ray {
    double m = 0, b = 0;
    double at(double x) const { return m * x + b; }
    Ray shifted(double normal) const { return {m, b + normal * std::sqrt(1 + m * m)}; }
};
double meet(const Ray& a, const Ray& b) { return (b.b - a.b) / (a.m - b.m); }

// Faces de cima (nos lances, a linha dos cantos internos dos degraus) e de baixo de cada trecho.
struct Faces {
    std::vector<Ray> top, bottom;
    std::vector<double> x;  // começo de cada trecho e fim do último
};
Faces faces(const Layout& plan, const Strip& strip, double h) {
    Faces out;
    double x = 0;
    out.x.push_back(0);
    for (const Part& p : strip.parts) {
        const double slope = p.flight ? std::tan(plan.angle) : 0;
        const Ray top{slope, p.z0 - slope * x};
        out.top.push_back(top), out.bottom.push_back(top.shifted(-h));
        x += p.length;
        out.x.push_back(x);
    }
    return out;
}

double lengthOf(const std::vector<Point2>& path) {
    double out = 0;
    for (std::size_t i = 1; i < path.size(); ++i) out += std::hypot(path[i].x - path[i - 1].x, path[i].z - path[i - 1].z);
    return out;
}

// Ponto a uma distância s, medida sobre a reta, de um ponto dela.
Point2 along(const Ray& ray, double x, double s) {
    const double end = x + s / std::sqrt(1 + ray.m * ray.m);
    return {end, ray.at(end)};
}

struct Shape {
    std::vector<Point2> path;
    bool crossing = false;
};
// Barras de baixo, de apoio a apoio. Onde o lance chega a um trecho plano em cima, a barra
// segue reta até a face de cima dele e outra recomeça embaixo.
std::vector<Shape> bottomShapes(const Faces& f, const Strip& strip, double inset, double anchor, double hook, double cover) {
    std::vector<Shape> out;
    Shape now;
    const std::size_t n = strip.parts.size();
    const double first = strip.fromLanding ? cover : -kPast;
    const double last = strip.toLanding ? f.x.back() - cover : f.x.back() + kPast;
    const Ray begin = f.bottom.front().shifted(inset);
    now.path = {{first, begin.at(first) + hook}, {first, begin.at(first)}};
    for (std::size_t k = 0; k + 1 < n; ++k) {
        const Ray here = f.bottom[k].shifted(inset), next = f.bottom[k + 1].shifted(inset);
        if (std::abs(here.m - next.m) < 1e-9) continue;
        if (here.m < next.m) {  // plano -> lance: a barra acompanha
            const double x = meet(here, next);
            now.path.push_back({x, here.at(x)});
            continue;
        }
        const Ray upper = f.top[k + 1].shifted(-inset), inner = f.top[k].shifted(-inset);
        const double x = meet(here, upper);
        now.path.push_back({x, here.at(x)});
        const double stop = std::min(x + anchor, (k + 2 == n ? last : f.x[k + 2] - cover));
        now.path.push_back({std::max(stop, x), upper.at(x)});
        if (stop < x + anchor - 1e-6) now.path.push_back({now.path.back().x, upper.at(x) - hook});
        out.push_back(now);
        now = {{}, true};
        const double y = meet(inner, next);
        now.path = {along(inner, y, -anchor), {y, next.at(y)}};
    }
    const Ray end = f.bottom.back().shifted(inset);
    now.path.push_back({last, end.at(last)});
    now.path.push_back({last, end.at(last) + hook});
    out.push_back(now);
    return out;
}

// Barra de cima a partir de um apoio, por um comprimento em planta.
std::vector<Point2> topShape(const Faces& f, bool fromStart, double reach, double inset, double hook) {
    const std::size_t n = f.top.size();
    std::vector<Point2> out;
    const double sign = fromStart ? 1 : -1;
    std::size_t k = fromStart ? 0 : n - 1;
    const double begin = fromStart ? -kPast : f.x.back() + kPast, stop = (fromStart ? 0 : f.x.back()) + sign * reach;
    Ray now = f.top[k].shifted(-inset);
    out = {{begin, now.at(begin) - hook}, {begin, now.at(begin)}};
    while (fromStart ? k + 1 < n : k > 0) {
        const std::size_t next = fromStart ? k + 1 : k - 1;
        const Ray other = f.top[next].shifted(-inset);
        k = next;
        if (std::abs(other.m - now.m) < 1e-9) continue;
        const double x = meet(now, other);
        if (sign * (stop - x) <= 0) break;
        out.push_back({x, now.at(x)});
        now = other;
    }
    out.push_back({stop, now.at(stop)});
    out.push_back({stop, now.at(stop) - hook});
    return out;
}

const std::vector<double>& mainDiameters() {
    static const std::vector<double> all = {0.0063, 0.008, 0.010, 0.0125, 0.016};
    return all;
}

// Flecha elástica máxima: integra a curvatura; no lance, a barra é mais longa que a planta.
double elasticSag(const std::vector<Part>& parts, double angle, double psi2, double ei) {
    const Beam b = solve(parts, 1, psi2);
    std::vector<double> stretch;
    std::size_t k = 0;
    double end = parts.empty() ? 0 : parts.front().length;
    for (double x : b.x) {
        while (x > end + 1e-9 && k + 1 < parts.size()) end += parts[++k].length;
        stretch.push_back(parts[k].flight ? 1 / std::cos(angle) : 1);
    }
    std::vector<double> slope{0}, w{0};
    for (std::size_t i = 1; i < b.x.size(); ++i) {
        const double dx = b.x[i] - b.x[i - 1], c0 = b.moment[i - 1] * stretch[i] / ei, c1 = b.moment[i] * stretch[i] / ei;
        slope.push_back(slope.back() - (c0 + c1) / 2 * dx);
        w.push_back(w.back() + slope[i - 1] * dx - (2 * c0 + c1) / 6 * dx * dx);
    }
    double most = 0;
    for (std::size_t i = 0; i < w.size(); ++i) most = std::max(most, w[i] - w.back() * b.x[i] / b.length);
    return most;
}
}

Outline outline(const Layout& plan, const Strip& strip, double thickness) {
    Outline out;
    const Faces f = faces(plan, strip, thickness);
    out.top.push_back({0, strip.parts.front().z0});
    for (std::size_t k = 0; k < strip.parts.size(); ++k) {
        const Part& p = strip.parts[k];
        if (!p.flight) {
            out.top.push_back({f.x[k + 1], p.z0});
            continue;
        }
        const int steps = static_cast<int>(std::lround((p.z1 - p.z0) / plan.riser));
        const double tread = steps > 1 ? p.length / (steps - 1) : p.length;
        for (int i = 0; i < steps; ++i) {
            const double x = f.x[k] + i * tread, z = p.z0 + (i + 1) * plan.riser;
            out.top.push_back({x, z});
            if (i + 1 < steps) out.top.push_back({x + tread, z});
        }
    }
    out.bottom.push_back({0, f.bottom.front().at(0)});
    for (std::size_t k = 0; k + 1 < strip.parts.size(); ++k)
        if (std::abs(f.bottom[k].m - f.bottom[k + 1].m) > 1e-9) {
            const double x = std::clamp(meet(f.bottom[k], f.bottom[k + 1]), 0.0, f.x.back());
            out.bottom.push_back({x, f.bottom[k].at(x)});
        }
    out.bottom.push_back({f.x.back(), f.bottom.back().at(f.x.back())});
    return out;
}

StairDesign designStair(const StructuralModel& m, const model::Stair& s, bool selfWeight, double gammaG, double gammaQ) {
    StairDesign out;
    out.id = s.id, out.h = s.thickness, out.creep = kCreep;
    out.plan = layout(m, s, selfWeight);
    if (!out.plan.error.empty()) {
        out.errors.push_back(out.plan.error + ".");
        return out;
    }
    const auto& material = m.materials().at(s.material);
    concrete::Params p;
    p.cover = s.cover;
    p.fck = material.strengthCompression >= 20e6 - 1 && material.strengthCompression <= concrete::kMaxFck + 1
                ? material.strengthCompression : 25e6;
    if (p.fck != material.strengthCompression)
        out.notes.push_back("fck de 25 MPa adotado: o material não informa a resistência entre 20 e 50 MPa.");
    out.fck = p.fck;
    const double h = s.thickness, rho = concrete::minimumRatio(p.fck), widest = std::min(0.20, 2 * h);
    const double inertia = h * h * h / 12;
    const std::size_t count = out.plan.strips.size();
    out.strips.resize(count);

    // Na L, a principal primeiro: as barras do outro lance passam por cima das dela.
    std::vector<std::size_t> order;
    if (out.plan.carrier >= 0) order.push_back(static_cast<std::size_t>(out.plan.carrier));
    for (std::size_t i = 0; i < count; ++i)
        if (static_cast<int>(i) != out.plan.carrier) order.push_back(i);
    double under = 0;  // bitola já ocupada embaixo
    for (std::size_t i : order) {
        const Strip& strip = out.plan.strips[i];
        StripDesign& r = out.strips[i];
        const auto parts = strip.statical();
        const std::string who = count > 1 ? strip.name + ": " : "";
        r.span = strip.span();
        const Beam last = solve(parts, gammaG, gammaQ);
        r.md = last.most, r.at = last.at;
        const auto valueAt = [&](const Beam& b) {
            for (std::size_t k = 1; k < b.x.size(); ++k)
                if (b.x[k] >= r.at - 1e-9) {
                    const double t = b.x[k] > b.x[k - 1] ? (r.at - b.x[k - 1]) / (b.x[k] - b.x[k - 1]) : 1;
                    return b.moment[k - 1] + t * (b.moment[k] - b.moment[k - 1]);
                }
            return 0.0;
        };
        r.dead = valueAt(solve(parts, 1, 0)), r.live = valueAt(solve(parts, 0, 1));
        r.reactions = reactions(strip);
        r.minimum = rho * h;
        r.limit = r.span / 250;
        r.elastic = elasticSag(parts, out.plan.angle, s.psi2, material.e * inertia);
        const double service = solve(parts, 1, s.psi2).most;

        // Bitola e espaçamento; se a flecha passa, mais aço, até 2,5 vezes o do momento.
        bool found = false, tooMuch = false;
        for (double extra = 1; extra < 2.51 && !(found && r.deflection <= r.limit * (1 + 1e-6)); extra += 0.1) {
            StripDesign trial = r;
            bool here = false;
            for (double phi : mainDiameters()) {
                if (s.phi > 0 && std::abs(phi - s.phi) > 1e-6) continue;
                if (phi > h / 8 + 1e-9) break;
                const double d = h - s.cover - under - phi / 2;
                if (!(d > 0.02)) continue;
                const double area = concrete::requiredSteel(p, 1.0, d, r.md);
                tooMuch = area < 0;
                if (area < 0) continue;
                trial.required = std::max(area, r.minimum);
                const double spacing = std::floor(std::min(concrete::barArea(phi) / (extra * trial.required), widest) * 200 + 1e-6) / 200;
                if (spacing < 0.08 - 1e-9) continue;
                trial.d = d, trial.diameter = phi, trial.spacing = spacing, trial.provided = concrete::barArea(phi) / spacing;
                here = true;
                break;
            }
            if (!here) break;
            trial.cracking = slabs::crackingFactor(h, trial.d, p.fck, material.e, service, trial.provided);
            trial.deflection = r.elastic * trial.cracking * (1 + kCreep);
            trial.stiffened = extra > 1.05;
            // Só vale aumentar se resolver: senão fica o aço do momento.
            if (!found || trial.deflection <= r.limit * (1 + 1e-6)) r = trial;
            found = true;
        }
        if (!found) {
            out.failures.push_back(who + (tooMuch ? "momento alto demais para a espessura (x/d > 0,45): aumente h ou o fck."
                                                  : "a armadura não cabe (bitola até h/8, espaçamento de 8 cm no mínimo): "
                                                    "aumente a espessura ou troque a bitola."));
            continue;
        }
        if (r.deflection > r.limit * (1 + 1e-6))
            out.failures.push_back(who + "flecha " + fixed(r.deflection * 1000, 1) + " mm acima do limite l/250 = " +
                                   fixed(r.limit * 1000, 1) + " mm: aumente a espessura.");
        else if (r.stiffened)
            out.notes.push_back(who + "aço aumentado para limitar a flecha.");
        r.vd = std::max(last.a, last.b);
        r.vrd = slabs::plainShear(p, r.d, r.provided / r.d);
        if (r.vd > r.vrd)
            out.failures.push_back(who + "cortante acima de VRd1 (" + fixed(r.vd / 1000, 1) + " > " + fixed(r.vrd / 1000, 1) +
                                   " kN/m): aumente a espessura (laje sem estribos).");
        // Distribuição de laje armada numa direção (tabela 19.1).
        r.distribution = std::max({0.2 * r.provided, 0.9e-4, 0.5 * rho * h});

        // Barras.
        const Faces f = faces(out.plan, strip, h);
        const double inset = s.cover + under + r.diameter / 2, hook = std::max(0.0, h - 2 * s.cover - under);
        const double anchor = std::ceil(concrete::anchorageLength(p, r.diameter, true) * 20 - 1e-6) / 20;
        const int across = static_cast<int>(std::floor((strip.width - 2 * s.cover) / r.spacing + 1e-6)) + 1;
        const auto put = [&](StairBar bar) {
            bar.strip = static_cast<int>(i);
            bar.length = bar.path.empty() ? bar.length : lengthOf(bar.path);
            bar.mass = bar.count * bar.length * concrete::barMass(bar.diameter);
            out.steelMass += bar.mass;
            out.bars.push_back(std::move(bar));
        };
        const auto shapes = bottomShapes(f, strip, inset, anchor, hook, s.cover);
        double developed = 0;
        for (const auto& shape : shapes)
            put({shape.crossing ? StairBarUse::Crossing : StairBarUse::Main, 0, r.diameter, r.spacing, across, 0, shape.path, 0});
        // Em cima, nos apoios em viga: 0,67 ρmin por 0,15 do vão (bordas sem continuidade).
        const double topArea = 0.67 * rho * h;
        double topPhi = 0.0063, topSpacing = std::floor(std::min(concrete::barArea(topPhi) / topArea, widest) * 200 + 1e-6) / 200;
        if (topSpacing < 0.10) topPhi = 0.008, topSpacing = std::floor(std::min(concrete::barArea(topPhi) / topArea, widest) * 200 + 1e-6) / 200;
        const int topCount = static_cast<int>(std::floor((strip.width - 2 * s.cover) / topSpacing + 1e-6)) + 1;
        for (bool start : {true, false}) {
            if (start ? strip.fromLanding : strip.toLanding) continue;
            const double leg = std::max(0.0, h - 2 * s.cover - 0.02);
            put({StairBarUse::Top, 0, topPhi, topSpacing, topCount, 0,
                 topShape(f, start, 0.15 * r.span, s.cover + topPhi / 2, leg), 0});
        }
        // Na L, o patamar já é cruzado pelas barras dos dois lances.
        for (const Part& part : strip.parts)
            if (!(part.landing && out.plan.carrier >= 0)) developed += part.length / (part.flight ? std::cos(out.plan.angle) : 1);
        const double thin = 0.0063;
        const double pitch = std::floor(std::min(0.33, concrete::barArea(thin) / r.distribution) * 200 + 1e-6) / 200;
        put({StairBarUse::Distribution, 0, thin, pitch, static_cast<int>(std::floor(developed / pitch + 1e-6)) + 1,
             strip.width - 2 * s.cover, {}, 0});
        if (static_cast<int>(i) == out.plan.carrier) under = r.diameter;
    }

    // Volume: laje e degraus; o patamar da L entra uma vez.
    for (const Strip& strip : out.plan.strips)
        for (const Part& part : strip.parts) {
            if (part.landing && (strip.fromLanding || strip.toLanding)) continue;
            const double width = part.landing && s.shape == model::StairShape::UShape ? strip.width + s.gap / 2 : strip.width;
            out.volume += width * part.length * (part.flight ? h / std::cos(out.plan.angle) + out.plan.riser / 2 : h);
        }

    for (int id : slabsOver(m, s))
        out.failures.push_back("a laje L" + std::to_string(id) + " tampa a passagem da escada: exclua-a ou mude a escada de lugar.");
    const double e = out.plan.riser, t = s.tread, blondel = t + 2 * e;
    if (e < 0.16 - 1e-6 || e > 0.18 + 1e-6 || t < 0.28 - 1e-6 || t > 0.32 + 1e-6 || blondel < 0.63 - 1e-6 || blondel > 0.65 + 1e-6)
        out.notes.push_back("Degrau fora das medidas da NBR 9050 (espelho de 16 a 18 cm, piso de 28 a 32 cm, piso + 2 espelhos de "
                            "63 a 65 cm): piso + 2 espelhos = " + fixed(blondel * 100, 1) + " cm.");
    if (std::max(out.plan.zLanding - out.plan.z0, out.plan.z1 - out.plan.zLanding) > 3.2 + 1e-6 ||
        (s.shape == model::StairShape::Straight && !s.risers2 && s.rise > 3.2 + 1e-6))
        out.notes.push_back("Mais de 3,20 m de desnível sem patamar (NBR 9050).");
    if (out.plan.carrier >= 0)
        out.notes.push_back("Escada em L: o " + out.plan.strips[static_cast<std::size_t>(1 - out.plan.carrier)].name +
                            " se apoia no patamar, que é do outro lance. As barras dele passam por cima das do patamar.");
    return out;
}

std::vector<StairDesign> designStairs(const StructuralModel& m, bool selfWeight, double gammaG, double gammaQ) {
    std::vector<StairDesign> out;
    for (const auto& [id, stair] : m.stairs()) out.push_back(designStair(m, stair, selfWeight, gammaG, gammaQ));
    return out;
}

std::optional<double> leastThickness(const StructuralModel& m, model::Stair stair, bool selfWeight, double gammaG, double gammaQ) {
    for (int cm = 10; cm <= 30; ++cm) {
        stair.thickness = cm / 100.0;
        const auto d = designStair(m, stair, selfWeight, gammaG, gammaQ);
        if (!d.errors.empty()) return std::nullopt;
        // Uma laje por cima não se resolve com espessura.
        const bool plain = std::none_of(d.strips.begin(), d.strips.end(), [](const StripDesign& s) { return s.stiffened; });
        const bool strong = plain && std::all_of(d.failures.begin(), d.failures.end(),
                                        [](const std::string& f) { return f.find(" tampa ") != std::string::npos; });
        if (strong) return stair.thickness;
    }
    return std::nullopt;
}

std::vector<ElevatorCheck> checkElevators(const StructuralModel& m) {
    std::vector<ElevatorCheck> out;
    for (const auto& [id, e] : m.elevators()) {
        ElevatorCheck c;
        c.id = id;
        if (const auto why = check(m, e); !why.empty()) c.errors.push_back(why + ".");
        for (int slab : slabsOver(m, e))
            c.errors.push_back("a laje L" + std::to_string(slab) + " tampa o poço: exclua-a.");
        if (const auto r = slabs::rectangle(m, e.corners)) c.rect = *r;
        c.bottom = shaftBottom(m, e);
        c.dead = e.machine + e.impact * e.suspended, c.live = e.impact * e.capacity;
        if (!(c.dead + c.live > 0))
            c.notes.push_back("Sem carga de equipamento: informe a do fabricante, a não ser que ele a apoie toda no fundo do poço.");
        c.notes.push_back("Cargas no meio de cada viga de apoio. As reações no fundo do poço (para-choques, guias) e a fundação "
                          "dele não entram.");
        out.push_back(std::move(c));
    }
    return out;
}
}
