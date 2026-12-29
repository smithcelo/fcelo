#include "core/building/Facade.h"
#include "core/slabs/Slabs.h"
#include "core/solver/Spatial.h"
#include "core/stairs/Stairs.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>

namespace viga::building {
using model::StructuralModel;

namespace {
enum class Ground { Slab, Void, Shaft, Outside };

struct Floor {
    double z = 0;
    std::vector<slabs::Region> solid, empty;  // lajes; vãos fechados por vigas e sem laje
    std::vector<slabs::Rect> shafts, stairs;
    std::vector<std::array<double, 2>> columns;

    Ground at(double x, double y) const {
        const auto in = [&](const slabs::Rect& r) { return x > r.x0 && x < r.x1 && y > r.y0 && y < r.y1; };
        if (std::any_of(shafts.begin(), shafts.end(), in)) return Ground::Shaft;
        for (const auto& r : solid)
            if (r.contains(x, y)) return Ground::Slab;
        if (std::any_of(stairs.begin(), stairs.end(), in)) return Ground::Slab;
        for (const auto& r : solid) {  // abertura no meio da laje
            slabs::Region whole = r;
            whole.holes.clear();
            if (whole.contains(x, y)) return Ground::Void;
        }
        for (const auto& r : empty)
            if (r.contains(x, y)) return solid.empty() ? Ground::Slab : Ground::Void;
        return Ground::Outside;
    }
};

std::string metres(double v) {
    char text[32];
    std::snprintf(text, sizeof text, "%.2f", v);
    std::string out = text;
    std::replace(out.begin(), out.end(), '.', ',');
    return out;
}

std::vector<Floor> floorsOf(const StructuralModel& m, const std::vector<ColumnLine>& lines) {
    std::map<long long, Floor> all;
    const auto floor = [&](double z) -> Floor& {
        auto& f = all[std::llround(z * 1e4)];
        f.z = z;
        return f;
    };
    for (const auto& [id, slab] : m.slabs())
        if (auto r = slabs::region(m, slab)) floor(r->z).solid.push_back(std::move(*r));
    for (const auto& corners : slabs::bays(m))
        if (const auto r = slabs::rectangle(m, corners))
            floor(r->z).empty.push_back({r->z, {{r->x0, r->y0}, {r->x1, r->y0}, {r->x1, r->y1}, {r->x0, r->y1}}, {}});
    for (auto& r : slabs::irregularBays(m)) floor(r.z).empty.push_back(r);
    for (auto& [key, f] : all) {
        for (const auto& [id, e] : m.elevators())
            if (const auto r = slabs::rectangle(m, e.corners); r && f.z < r->z + 1e-3 && f.z > stairs::shaftBottom(m, e) - 1e-3) f.shafts.push_back(*r);
        for (const auto& [id, s] : m.stairs()) {
            const auto shape = stairs::layout(m, s, false, false);
            for (const auto& p : shape.panels)
                if (f.z > shape.z0 - 1e-3 && f.z < shape.z1 + 1e-3) f.stairs.push_back({p.x0, p.x1, p.y0, p.y1, f.z});
        }
        for (const auto& line : lines)
            if (line.at(f.z)) f.columns.push_back({line.x, line.y});
    }
    std::vector<Floor> out;
    for (auto& [key, f] : all) out.push_back(std::move(f));
    return out;
}

// O que há em volta do pilar num piso. Lados nesta ordem: +z, −z, +y, −y (eixos da seção).
struct Around {
    std::array<bool, 4> open{}, shaft{};
    std::array<double, 4> balcony{};  // laje estreita para fora, sem pilar além dela
    int onlyCorner = -1;              // só este quadrante sem laje
    bool cornerShaft = false, hollow = false;
    bool any = false;
};
}

std::vector<Position> positions(const StructuralModel& m, const std::vector<ColumnLine>& lines) {
    const auto floors = floorsOf(m, lines);
    std::vector<Position> out;
    for (const auto& line : lines) {
        Position p;
        const auto axes = solver::localAxes(m, line.bars.front());
        const double uz[2] = {axes.z.x, axes.z.y}, uy[2] = {axes.y.x, axes.y.y};
        double half = 0.2;
        for (auto bar : line.bars)
            if (const auto s = sidesOf(m, line, bar)) half = std::max({half, (*s)[0] / 2, (*s)[1] / 2});
        const double reach = half + 0.25;
        std::map<std::array<int, 3>, std::vector<const Floor*>> votes;  // faces e se é o poço
        std::vector<std::pair<const Floor*, Around>> seen;
        for (const auto& f : floors) {
            if (f.z < line.stretches.front().z0 + 1e-3 || f.z > line.stretches.back().z1 + 1e-3) continue;
            const auto at = [&](double z, double y) { return f.at(line.x + z * uz[0] + y * uy[0], line.y + z * uz[1] + y * uy[1]); };
            Around a;
            std::array<Ground, 4> quarter;  // (+z,+y), (−z,+y), (−z,−y), (+z,−y)
            const int sz[4] = {1, -1, -1, 1}, sy[4] = {1, 1, -1, -1};
            for (int q = 0; q < 4; ++q) {
                quarter[static_cast<std::size_t>(q)] = at(sz[q] * reach, sy[q] * reach);
                const Ground g = quarter[static_cast<std::size_t>(q)];
                a.any = a.any || g == Ground::Slab || g == Ground::Void;
                a.hollow = a.hollow || g == Ground::Void;
            }
            if (!a.any) continue;
            const auto closed = [](Ground g) { return g == Ground::Slab || g == Ground::Void; };
            const int pairs[4][2] = {{0, 3}, {1, 2}, {0, 1}, {2, 3}};
            for (std::size_t s = 0; s < 4; ++s) {
                const Ground g = quarter[static_cast<std::size_t>(pairs[s][0])], h = quarter[static_cast<std::size_t>(pairs[s][1])];
                if (!closed(g) && !closed(h)) {
                    (g == Ground::Outside || h == Ground::Outside ? a.open : a.shaft)[s] = true;
                    continue;
                }
                if (!closed(g) || !closed(h)) continue;
                // Até onde vai o piso deste lado? Pouco, e sem pilar além: sacada ou beiral.
                const double way[2] = {s < 2 ? (s == 0 ? 1.0 : -1.0) : 0.0, s < 2 ? 0.0 : (s == 2 ? 1.0 : -1.0)};
                double end = 0;
                for (double d = reach; d < 2.7 && !end; d += 0.05)
                    for (double side : {-reach, reach})
                        if (at(way[0] * d + (s < 2 ? 0 : side), way[1] * d + (s < 2 ? side : 0)) == Ground::Outside) end = d;
                if (!end || end > 2.6) continue;
                const bool beyond = std::any_of(f.columns.begin(), f.columns.end(), [&](const auto& c) {
                    const double dx = c[0] - line.x, dy = c[1] - line.y;
                    const double z = dx * uz[0] + dy * uz[1], y = dx * uy[0] + dy * uy[1];
                    return z * way[0] + y * way[1] > 0.3 && std::abs(s < 2 ? y : z) < 8;
                });
                if (!beyond) a.open[s] = true, a.balcony[s] = end;
            }
            const auto missing = std::count_if(quarter.begin(), quarter.end(), [&](Ground g) { return !closed(g); });
            if (missing == 1)
                for (int q = 0; q < 4; ++q)
                    if (!closed(quarter[static_cast<std::size_t>(q)])) a.onlyCorner = q, a.cornerShaft = quarter[static_cast<std::size_t>(q)] == Ground::Shaft;
            // Fachada manda mais que poço.
            const bool facade = std::any_of(a.open.begin(), a.open.end(), [](bool v) { return v; });
            const auto& use = facade ? a.open : a.shaft;
            std::array<int, 3> vote{int(use[0]) - int(use[1]), int(use[2]) - int(use[3]), facade ? 0 : 1};
            if (!facade && std::none_of(a.shaft.begin(), a.shaft.end(), [](bool v) { return v; })) {
                vote[2] = 0;
                if (a.onlyCorner >= 0) vote = {sz[a.onlyCorner], sy[a.onlyCorner], a.cornerShaft ? 1 : 2};
            }
            votes[vote].push_back(&f);
            seen.push_back({&f, a});
        }
        if (votes.empty()) {
            p.doubts.push_back("não há laje nem vãos fechados em volta dele");
            out.push_back(std::move(p));
            continue;
        }
        // Vale o que acontece em mais pisos; no empate, o de baixo.
        auto best = votes.begin();
        for (auto it = votes.begin(); it != votes.end(); ++it)
            if (it->second.size() > best->second.size() || (it->second.size() == best->second.size() && it->second.front()->z < best->second.front()->z)) best = it;
        const auto& [vote, where] = *best;
        p.faces = {vote[0], vote[1]};
        p.plan = planFromFaces(m, line, p.faces);
        const bool centred = !vote[0] && !vote[1];
        p.place = centred ? Place::Inside : vote[2] == 1 ? Place::Shaft : vote[2] == 2 ? Place::InnerCorner : vote[0] && vote[1] ? Place::Corner : Place::Edge;
        if (votes.size() > 1) {
            std::string list;
            for (const auto& [f, a] : seen)
                if (std::find(where.begin(), where.end(), f) == where.end()) list += (list.empty() ? "" : "; ") + metres(f->z);
            p.doubts.push_back("a posição muda de um piso para outro (é outra na cota " + list + " m): recuo ou avanço da fachada?");
        }
        for (const auto& [f, a] : seen) {
            if (std::find(where.begin(), where.end(), f) == where.end()) continue;
            const double deep = *std::max_element(a.balcony.begin(), a.balcony.end());
            if (deep > half + 0.6) {  // menos que isso é só a borda da laje
                p.doubts.push_back("há uma faixa de laje de uns " + metres(deep) + " m para fora, sem pilar além dela: contei como sacada");
                break;
            }
        }
        if (std::any_of(seen.begin(), seen.end(), [](const auto& s) { return (s.second.open[0] && s.second.open[1]) || (s.second.open[2] && s.second.open[3]); }))
            p.doubts.push_back("está aberto dos dois lados opostos: nesse sentido fica centralizado");
        if (std::any_of(seen.begin(), seen.end(), [](const auto& s) { return s.second.hollow; }))
            p.doubts.push_back("há um vão sem laje encostado nele, que contei como piso");
        out.push_back(std::move(p));
    }
    return out;
}
}
