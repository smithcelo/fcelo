#include "core/works/TankAnalysis.h"

#include "core/works/Earth.h"

#include <algorithm>
#include <cmath>

namespace viga::works {
using model::Tank;
namespace {
// Malha de um vão entre eixos, com uma linha rente à face das paredes das pontas.
std::vector<double> gridOf(double length, double first, double last, int cells) {
    std::vector<double> stops{0, first, length - last, length};
    std::vector<double> out{0};
    const double size = length / cells;
    for (std::size_t i = 1; i < stops.size(); ++i) {
        const double from = out.back(), to = stops[i];
        if (to - from < 1e-6) continue;
        const int n = std::max(1, static_cast<int>(std::ceil((to - from) / size - 1e-6)));
        for (int k = 1; k <= n; ++k) out.push_back(from + (to - from) * k / n);
    }
    return out;
}
}

double tankWeight(const Tank& t, double weight) {
    const double across = t.cells * t.lx + (t.cells + 1) * t.wall, deep = t.ly + 2 * t.wall;
    const double walls = across * deep * t.height - t.cells * t.lx * t.ly * t.height;
    return weight * (walls + across * deep * (t.bottom + (t.covered ? t.lid : 0)));
}

TankResults analyzeTank(const Tank& t, const Concrete& c) {
    TankResults out;
    out.a = t.lx + t.wall, out.b = t.ly + t.wall;
    out.h = t.height + t.bottom / 2 + (t.covered ? t.lid / 2 : 0);
    const double modulus = c.modulus > 0 ? c.modulus : 25e9;
    const auto plate = [&](double h) { return slabs::PlateStiffness::isotropic(modulus * h * h * h / (12 * (1 - c.poisson * c.poisson)), c.poisson); };

    auto& g = out.model.grid;
    const double shortest = std::min({out.a, out.b, out.h});
    const auto cells = [&](double length) { return std::clamp(static_cast<int>(std::lround(14 * length / shortest)), 14, 28); };
    const auto one = gridOf(out.a, t.wall / 2, t.wall / 2, cells(out.a));
    const int nx = static_cast<int>(one.size()) - 1;
    g[0] = one;
    if (t.cells == 2)
        for (int i = 1; i <= nx; ++i) g[0].push_back(out.a + one[static_cast<std::size_t>(i)]);
    g[1] = gridOf(out.b, t.wall / 2, t.wall / 2, cells(out.b));
    g[2] = gridOf(out.h, t.bottom / 2, t.covered ? t.lid / 2 : 0, cells(out.h));
    const int ny = static_cast<int>(g[1].size()) - 1, nz = static_cast<int>(g[2].size()) - 1;

    const double subgrade = t.subgrade > 0 ? t.subgrade : 120 * t.bearing;
    const bool top = t.covered;  // a tampa segura o alto das paredes
    out.lidHeld = top;
    const auto add = [&](Part part, int cell, int outward, box::Panel p) {
        out.panels.push_back({part, cell, outward});
        out.model.panels.push_back(std::move(p));
    };
    for (int cell = 0; cell < t.cells; ++cell) {
        box::Panel p;
        p.origin[0] = cell * nx, p.axisU = 0, p.axisV = 1, p.cellsU = nx, p.cellsV = ny;
        p.stiffness = plate(t.bottom), p.spring = t.place > 0 ? subgrade : 0;
        add(Part::Bottom, cell, -1, p);
        if (t.covered) {
            p.origin[2] = nz, p.stiffness = plate(t.lid), p.spring = 0;
            p.joined.fill(t.lidJoined);
            // Solta das paredes, a tampa continua inteira sobre a parede do meio.
            if (t.cells == 2) p.joined[cell == 0 ? 1 : 3] = true;
            add(Part::Lid, cell, 1, p);
        }
        for (const bool back : {false, true}) {
            box::Panel w;
            w.origin[0] = cell * nx, w.origin[1] = back ? ny : 0, w.axisU = 0, w.axisV = 2, w.cellsU = nx, w.cellsV = nz;
            w.stiffness = plate(t.wall), w.held[2] = top, w.joined[2] = t.lidJoined;
            // X × Z = −Y: para fora na parede de Y = 0.
            add(Part::Long, cell, back ? -1 : 1, w);
        }
    }
    for (int wall = 0; wall <= t.cells; ++wall) {
        box::Panel w;
        w.origin[0] = wall * nx, w.axisU = 1, w.axisV = 2, w.cellsU = ny, w.cellsV = nz;
        w.stiffness = plate(t.wall), w.held[2] = top, w.joined[2] = t.lidJoined;
        const bool middle = wall > 0 && wall < t.cells;
        add(middle ? Part::Middle : Part::End, wall, middle ? 0 : wall ? 1 : -1, w);
    }
    // Tampa contínua na parede do meio, mas sem engastar nela: a aresta da parede é outra.
    if (t.covered && !t.lidJoined && t.cells == 2)
        for (std::size_t i = 0; i < out.panels.size(); ++i)
            if (out.panels[i].part == Part::Middle) out.model.panels[i].joined[2] = false;

    out.cases.push_back({t.cells == 2 ? "as duas células cheias" : "cheio", true, true, false, false});
    if (t.cells == 2) out.cases.push_back({"uma célula cheia", true, false, false, false});
    const bool earth = t.place == 2 && t.buried > 0, wet = t.place > 0 && t.groundwater > 0;
    if (earth || wet) out.cases.push_back({earth ? "vazio, com a terra em volta" : "vazio, com o lençol", false, false, earth, wet});

    out.concrete = tankWeight(t, c.weight);
    const double across = t.cells * t.lx + (t.cells + 1) * t.wall, deep = t.ly + 2 * t.wall;
    out.lidLoad = t.covered ? c.weight * t.lid + t.finishes : 0;
    out.bottomLoad = c.weight * t.bottom + t.finishes;
    out.finishes = t.finishes * (t.cells * t.lx * t.ly + (t.covered ? across * deep : 0));
    out.live = t.covered ? t.live * across * deep : 0;
    out.water = kWater * t.water * t.cells * t.lx * t.ly;

    const double k0 = atRest(t.friction), half = t.bottom / 2;
    std::vector<box::Loading> loads;
    for (const auto& one_ : out.cases) {
        const TankCase now = one_;
        box::Loading l;
        l.pressure = [&out, &t, now, k0, half](std::size_t i, double u, double v) {
            (void)u;
            const auto& panel = out.panels[i];
            const auto inside = [&](double z) { return kWater * std::clamp(t.water + half - z, 0.0, t.water); };
            const auto outside = [&](double z) {
                double p = 0;
                if (now.earth && t.buried - half - z > 0) {
                    const double depth = t.buried - half - z, under = now.uplift ? std::clamp(t.groundwater - half - z, 0.0, depth) : 0;
                    p += k0 * (t.surcharge + t.soil * depth - kWater * under);
                }
                if (now.uplift) p += kWater * std::max(0.0, t.groundwater - half - z);
                return p;
            };
            const bool full = panel.cell == 0 ? now.first : now.second;
            switch (panel.part) {
            case Part::Bottom: return -out.bottomLoad - (full ? kWater * t.water : 0) + (now.uplift ? kWater * t.groundwater : 0);
            case Part::Lid: return -out.lidLoad - t.live;
            case Part::Long: return panel.outward * ((full ? inside(v) : 0) - outside(v));
            case Part::End: return panel.outward * (((panel.cell == 0 ? now.first : now.second) ? inside(v) : 0) - outside(v));
            case Part::Middle: return (now.first ? inside(v) : 0) - (now.second ? inside(v) : 0);
            }
            return 0.0;
        };
        // No solo: o que desce pelas paredes. A pressão no fundo já desce por ele, e por isso só entra o que
        // a caixa pesa além da laje do fundo entre eixos.
        const double plan = t.cells * out.a * out.b;
        l.weight = out.concrete - c.weight * t.bottom * plan + out.finishes - t.finishes * plan + out.live;
        l.moment = {l.weight * t.cells * out.a / 2, l.weight * out.b / 2, 0};
        loads.push_back(std::move(l));
    }
    out.fields = box::solve(out.model, loads);

    // Trações no plano: a pressão de uma parede chega às vizinhas pelas arestas.
    const auto find = [&](Part part, int cell, int outward) {
        for (std::size_t i = 0; i < out.panels.size(); ++i)
            if (out.panels[i].part == part && out.panels[i].cell == cell && (outward == 9 || out.panels[i].outward == outward)) return i;
        return out.panels.size();
    };
    for (const auto& field : out.fields) {
        auto& pulls = out.pulls.emplace_back(out.panels.size());
        // Força para fora que o painel i faz no lado side; na parede do meio, para +X.
        const auto away = [&](std::size_t i, int side) {
            auto edge = field[i].edge[static_cast<std::size_t>(side)];
            const int sign = out.panels[i].outward ? out.panels[i].outward : 1;
            for (double& v : edge) v *= sign;
            return edge;
        };
        const auto sum = [](std::vector<double> a, const std::vector<double>& b) {
            if (a.empty()) return b;
            for (std::size_t i = 0; i < a.size() && i < b.size(); ++i) a[i] += b[i];
            return a;
        };
        for (std::size_t i = 0; i < out.panels.size(); ++i) {
            const auto& p = out.panels[i];
            auto& pull = pulls[i];
            const std::size_t end = find(Part::End, p.cell == 0 ? 0 : t.cells, 9);
            const std::size_t front = find(Part::Long, p.cell, 1), back = find(Part::Long, p.cell, -1);
            if (p.part == Part::Long) {
                pull.alongU = away(end, p.outward > 0 ? 3 : 1);
                if (t.place == 0) pull.alongV = away(find(Part::Bottom, p.cell, 9), p.outward > 0 ? 0 : 2);  // o fundo pendurado
            } else if (p.part == Part::End || p.part == Part::Middle) {
                for (int cell = 0; cell < t.cells; ++cell) {
                    if (p.part == Part::End && cell != (p.cell == 0 ? 0 : t.cells - 1)) continue;
                    // O lado da parede longa que encosta nesta: u = 0 à esquerda da célula, u = fim à direita.
                    const int side = p.cell > cell ? 1 : 3;
                    pull.alongU = sum(pull.alongU, away(find(Part::Long, cell, 1), side));
                    if (t.place == 0) pull.alongV = sum(pull.alongV, away(find(Part::Bottom, cell, 9), side));
                }
            } else {
                // Fundo e tampa: entre as paredes de ponta, e entre as longas. Placas u = X, v = Y.
                const int side = p.part == Part::Bottom ? 0 : 2;
                if (p.part == Part::Lid && !out.lidHeld) continue;
                pull.alongU = away(end, side);
                pull.alongV = away(front, side);
                const auto other = away(back, side);
                for (std::size_t k = 0; k < other.size(); ++k) pull.alongV[k] = std::max(pull.alongV[k], other[k]);
            }
        }
    }
    return out;
}
}
