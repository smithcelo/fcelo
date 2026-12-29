#include "core/works/Common.h"

#include "core/concrete/Service.h"
#include "core/slabs/SlabDesign.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace viga::works {

std::string number(double v, int places) {
    char text[64];
    std::snprintf(text, sizeof text, "%.*f", places, std::abs(v) < 0.5 * std::pow(10, -places) ? 0.0 : v);
    std::string out = text;
    std::replace(out.begin(), out.end(), '.', ',');
    return out;
}
std::string centimetres(double v) {
    std::string out = number(v * 100, 1);
    if (out.ends_with(",0")) out.resize(out.size() - 2);
    return out;
}

concrete::Params paramsOf(const Concrete& c, double crack) {
    concrete::Params p;
    p.fck = c.fck, p.cover = c.cover, p.crackLimit = crack;
    return p;
}

Mesh pick(double area, double widest, double only, double finest, double thickest) {
    Mesh out;
    for (double phi : {0.0063, 0.008, 0.010, 0.0125, 0.016, 0.020, 0.025}) {
        if (only > 0 ? std::abs(phi - only) > 1e-6 : phi < finest - 1e-9 || phi > thickest + 1e-9) continue;
        // De centímetro em centímetro, de 10 cm até o maior espaçamento; com a bitola mais grossa, até 7.
        const double tight = only > 0 || phi > 0.0159 ? 0.07 : 0.10;
        const double fit = area > 0 ? concrete::barArea(phi) / area : widest;
        const double s = std::floor(std::min(fit, widest) * 100 + 1e-6) / 100;
        if (s < tight - 1e-9) continue;
        const Mesh one{phi, s, concrete::barArea(phi) / s};
        // Empate de até 2%: a bitola maior, com menos barras.
        if (!out || one.area < out.area * 0.98 - 1e-12 || (one.area < out.area * 1.02 && one.spacing > out.spacing)) out = one;
    }
    return out;
}

Pair tensionSteel(const concrete::Params& p, double h, double d, double md, double nd) {
    const double arm = d - h / 2, fyd = concrete::fyd(p);
    if (!(nd > 0)) return {concrete::requiredSteel(p, 1, d, md), 0};
    const double shifted = md - nd * arm;
    if (shifted >= 0) {
        const double steel = concrete::requiredSteel(p, 1, d, shifted);
        return {steel < 0 ? -1 : steel + nd / fyd, 0};
    }
    // Tração com pequena excentricidade: a seção toda fissura e só o aço trabalha.
    const double e = md / nd;
    return {nd * (arm + e) / (2 * arm) / fyd, nd * (arm - e) / (2 * arm) / fyd};
}

double serviceStress(double h, double d, double area, double m, double n, double modulus) {
    if (!(area > 0)) return HUGE_VAL;
    const double arm = d - h / 2;
    if (n > 0 && m <= n * arm) return n * (arm + m / n) / (2 * arm) / area;
    const auto cracked = concrete::crackedSection(1, {}, d, area, 0, 0, concrete::kSteelModulus / modulus);
    const double z = d - cracked.x / 3;
    return (m - std::max(n, 0.0) * arm) / (z * area) + std::max(n, 0.0) / area;
}

double openingOf(const concrete::Params& p, double h, double d, const Mesh& mesh, const Service& s, double modulus, double cover) {
    const double stress = serviceStress(h, d, mesh.area, s.m, s.n, modulus);
    // Região de 7,5φ em volta da barra, dentro da peça e sem passar da metade dela.
    const double phi = mesh.diameter, high = std::min(cover + phi / 2 + 7.5 * phi, h / 2), wide = std::min(mesh.spacing, 15 * phi);
    return concrete::crackWidth(phi, stress, concrete::barArea(phi) / (high * wide), concrete::fctm(p.fck));
}

Mesh pickCracked(const concrete::Params& p, double h, double cover, double area, double widest, const std::vector<Service>& service, double modulus,
                 double only, double finest) {
    Mesh out;
    for (double phi : {0.0063, 0.008, 0.010, 0.0125, 0.016, 0.020, 0.025}) {
        if (only > 0 ? std::abs(phi - only) > 1e-6 : phi < finest - 1e-9 || phi > h / 8 + 1e-9) continue;
        Mesh one = pick(area, widest, phi);
        const double d = h - cover - phi / 2;
        while (one && p.crackLimit > 0 && std::any_of(service.begin(), service.end(), [&](const Service& s) {
                   return openingOf(p, h, d, one, s, modulus, cover) > p.crackLimit * (1 + 1e-9);
               })) {
            const double s = one.spacing - 0.01;
            if (s < 0.07 - 1e-9) one = {};
            else one = {phi, s, concrete::barArea(phi) / s};
        }
        if (!one) continue;
        const bool tight = one.spacing < 0.10 - 1e-9, was = out && out.spacing < 0.10 - 1e-9;
        if (!out || (was && !tight) || (was == tight && (one.area < out.area * 0.98 - 1e-12 || (one.area < out.area * 1.02 && one.spacing > out.spacing))))
            out = one;
    }
    return out;
}

double Bar::mass() const { return count * length * concrete::barMass(diameter); }

double lengthOf(const std::vector<Point>& path) {
    double out = 0;
    for (std::size_t i = 1; i < path.size(); ++i) out += std::hypot(path[i].x - path[i - 1].x, path[i].y - path[i - 1].y);
    return out;
}
double areaOf(const std::vector<Point>& q) {
    double out = 0;
    for (std::size_t i = 0; i < q.size(); ++i) {
        const auto &a = q[i], &b = q[(i + 1) % q.size()];
        out += a.x * b.y - b.x * a.y;
    }
    return std::abs(out) / 2;
}
Point centreOf(const std::vector<Point>& q) {
    double sum = 0, x = 0, y = 0;
    for (std::size_t i = 0; i < q.size(); ++i) {
        const auto &a = q[i], &b = q[(i + 1) % q.size()];
        const double c = a.x * b.y - b.x * a.y;
        sum += c, x += (a.x + b.x) * c, y += (a.y + b.y) * c;
    }
    if (std::abs(sum) < 1e-15) return q.empty() ? Point{} : q.front();
    return {x / (3 * sum), y / (3 * sum)};
}
std::vector<Point> below(const std::vector<Point>& q, double level) {
    std::vector<Point> out;
    for (std::size_t i = 0; i < q.size(); ++i) {
        const Point a = q[i], b = q[(i + 1) % q.size()];
        if (a.y <= level) out.push_back(a);
        if ((a.y < level && b.y > level) || (a.y > level && b.y < level)) {
            const double t = (level - a.y) / (b.y - a.y);
            out.push_back({a.x + t * (b.x - a.x), level});
        }
    }
    return out;
}
int countOf(double width, double spacing) { return spacing > 0 && width > 0 ? static_cast<int>(std::ceil(width / spacing - 1e-6)) + 1 : 0; }

void finish(WorkDesign& d) {
    d.steelMass = 0;
    for (const auto& b : d.bars) d.steelMass += b.mass();
    for (const auto& c : d.checks)
        if (!c.ok())
            d.failures.push_back(c.name + ": " + number(c.value, c.places) + (c.atLeast ? " < " : " > ") + number(c.limit, c.places) +
                                 (c.unit.empty() ? "" : " " + c.unit) + ".");
}

namespace {
Concrete concreteOf(const model::StructuralModel& m, const model::Work& w) {
    const auto& material = m.materials().at(w.material);
    return {material.strengthCompression, material.unitWeight > 0 ? material.unitWeight : 25e3, material.e,
            material.poisson > 0 ? material.poisson : 0.2, w.cover};
}
}

WorkDesign designWork(const model::StructuralModel& m, const model::Work& w, const Factors& factors) {
    WorkDesign out;
    const auto material = m.materials().find(w.material);
    if (material == m.materials().end() || !model::looksConcrete(material->second)) out.errors.push_back("Escolha um concreto.");
    else if (material->second.strengthCompression > concrete::kMaxFck + 1) out.errors.push_back("Só há cálculo para concretos até C50.");
    else {
        const Concrete c = concreteOf(m, w);
        out = std::visit([&](const auto& data) {
            using T = std::decay_t<decltype(data)>;
            if constexpr (std::is_same_v<T, model::RetainingWall>) return designWall(data, c, factors);
            else if constexpr (std::is_same_v<T, model::Tank>) return designTank(data, c, factors);
            else return designCorbel(data, c, factors);
        }, w.data);
    }
    out.id = w.id, out.kind = w.kind(), out.name = model::workName(w);
    return out;
}

bool suggestWork(const model::StructuralModel& m, model::Work& w, const Factors& factors) {
    const auto material = m.materials().find(w.material);
    if (material == m.materials().end() || !model::looksConcrete(material->second)) return false;
    const Concrete c = concreteOf(m, w);
    return std::visit([&](auto& data) {
        using T = std::decay_t<decltype(data)>;
        if constexpr (std::is_same_v<T, model::RetainingWall>) return suggestWall(data, c, factors);
        else if constexpr (std::is_same_v<T, model::Tank>) return suggestTank(data, c, factors);
        else return suggestCorbel(data, c, factors);
    }, w.data);
}

std::vector<WorkDesign> designWorks(const model::StructuralModel& m, const Factors& factors) {
    std::vector<WorkDesign> out;
    for (const auto& [id, w] : m.works()) out.push_back(designWork(m, w, factors));
    return out;
}
}
