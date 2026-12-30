#include "core/slabs/Slabs.h"

#include "core/slabs/Floor.h"
#include "core/slabs/Ribs.h"

#include <algorithm>
#include <cmath>

namespace viga::slabs {
namespace {
using model::ElementId;
using model::NodeId;
using model::StructuralModel;
using model::PlanPoint;
using model::Slab;

constexpr double kTol = 1e-6;

bool same(double a, double b) { return std::abs(a - b) < kTol; }
}

std::vector<Line> linesAt(const StructuralModel& m, double z) {
    std::vector<Line> out;
    for (const auto& [id, e] : m.elements()) {
        const auto a = m.point3d(e.start), b = m.point3d(e.end);
        if (!same(a.z, z) || !same(b.z, z)) continue;
        if (same(a.y, b.y)) out.push_back({id, true, a.y, std::min(a.x, b.x), std::max(a.x, b.x)});
        else if (same(a.x, b.x)) out.push_back({id, false, a.x, std::min(a.y, b.y), std::max(a.y, b.y)});
    }
    return out;
}

Side side(const Rect& r, int edge) {
    switch (edge) {
    case 0: return {true, r.y0, r.x0, r.x1};
    case 1: return {false, r.x1, r.y0, r.y1};
    case 2: return {true, r.y1, r.x0, r.x1};
    default: return {false, r.x0, r.y0, r.y1};
    }
}

namespace {

std::vector<ElementId> cover(const std::vector<Line>& lines, const Side& s) {
    std::vector<const Line*> on;
    for (const auto& line : lines)
        if (line.alongX == s.alongX && same(line.at, s.at) && line.to > s.from + kTol && line.from < s.to - kTol)
            on.push_back(&line);
    std::sort(on.begin(), on.end(), [](const Line* a, const Line* b) { return a->from < b->from; });
    std::vector<ElementId> out;
    double reached = s.from;
    for (const Line* line : on) {
        if (line->from > reached + kTol) return {};
        reached = std::max(reached, line->to);
        out.push_back(line->id);
    }
    return reached >= s.to - kTol ? out : std::vector<ElementId>{};
}

// Alguma barra atravessa o interior do retângulo.
bool crossed(const StructuralModel& m, const Rect& r) {
    for (const auto& [id, e] : m.elements()) {
        const auto a = m.point3d(e.start), b = m.point3d(e.end);
        if (!same(a.z, r.z) || !same(b.z, r.z)) continue;
        // Recorte de Liang-Barsky no retângulo encolhido.
        double t0 = 0, t1 = 1;
        const double d[2] = {b.x - a.x, b.y - a.y}, p[2] = {a.x, a.y};
        const double low[2] = {r.x0 + 1e-4, r.y0 + 1e-4}, high[2] = {r.x1 - 1e-4, r.y1 - 1e-4};
        bool inside = true;
        for (int i = 0; i < 2 && inside; ++i) {
            if (std::abs(d[i]) < kTol) {
                inside = p[i] > low[i] && p[i] < high[i];
                continue;
            }
            double u = (low[i] - p[i]) / d[i], v = (high[i] - p[i]) / d[i];
            if (u > v) std::swap(u, v);
            t0 = std::max(t0, u), t1 = std::min(t1, v);
            inside = t0 < t1;
        }
        if (inside) return true;
    }
    return false;
}
}

std::optional<Rect> rectangle(const StructuralModel& m, const std::array<NodeId, 4>& corners) {
    for (NodeId id : corners)
        if (!m.nodes().count(id)) return std::nullopt;
    const auto first = m.point3d(corners[0]);
    Rect r{first.x, first.x, first.y, first.y, first.z};
    for (NodeId id : corners) {
        const auto p = m.point3d(id);
        if (!same(p.z, r.z)) return std::nullopt;
        r.x0 = std::min(r.x0, p.x), r.x1 = std::max(r.x1, p.x);
        r.y0 = std::min(r.y0, p.y), r.y1 = std::max(r.y1, p.y);
    }
    if (r.lx() < 0.1 || r.ly() < 0.1) return std::nullopt;
    int found = 0;
    for (NodeId id : corners) {
        const auto p = m.point3d(id);
        if (!(same(p.x, r.x0) || same(p.x, r.x1)) || !(same(p.y, r.y0) || same(p.y, r.y1))) return std::nullopt;
        found |= 1 << ((same(p.x, r.x1) ? 1 : 0) + (same(p.y, r.y1) ? 2 : 0));
    }
    return found == 15 ? std::optional<Rect>(r) : std::nullopt;
}

std::vector<ElementId> edgeBars(const StructuralModel& m, const Rect& r, int edge) {
    return cover(linesAt(m, r.z), side(r, edge));
}

std::string check(const StructuralModel& m, const model::Slab& slab, const MeshOptions& mesh) {
    std::string problem;
    const auto own = region(m, slab, &problem);
    if (!own) return problem;
    if (!m.materials().count(slab.material)) return "sem material";
    for (const auto& [id, other] : m.slabs()) {
        if (id == slab.id) continue;
        if (const auto o = region(m, other); o && overlap(*own, *o)) return "está sobre outra laje";
    }
    // Na malha, a laje aceita borda livre e viga no meio; se faltar apoio, é o cálculo que diz.
    if (meshedFloor(m, own->z, mesh)) return {};
    const Rect r = own->box();
    const auto lines = linesAt(m, r.z);
    for (int edge = 0; edge < 4; ++edge)
        if (cover(lines, side(r, edge)).empty())
            return std::string("falta viga no lado de ") + kEdgeNames[edge];
    if (crossed(m, r)) return "há uma viga atravessando a laje: divida-a em duas";
    return {};
}

namespace {
// Leva momento através deste lado?
bool carries(const model::Slab& slab, const Rect& r, int edge) {
    if (!slab.ribbed()) return slab.way == 0;
    const RibWays ways = ribWays(slab, r);
    return slab.ribs.continuous && (edge % 2 == 0 ? ways.y : ways.x);
}

double meeting(const StructuralModel& m, const model::Slab& slab, const Rect& r, int edge, bool rigid) {
    double shared = 0;
    const Side s = side(r, edge);
    if (rigid && !carries(slab, r, edge)) return 0;
    for (const auto& [id, other] : m.slabs()) {
        const auto o = rectangle(m, other.corners);
        if (id == slab.id || !o || !same(o->z, r.z)) continue;
        if (rigid && !carries(other, *o, (edge + 2) % 4)) continue;
        const Side facing = side(*o, (edge + 2) % 4);
        if (same(facing.at, s.at)) shared += std::max(0.0, std::min(s.to, facing.to) - std::max(s.from, facing.from));
    }
    return shared / (s.to - s.from);
}
}

bool neighbour(const StructuralModel& m, const model::Slab& slab, int edge) {
    const auto r = rectangle(m, slab.corners);
    return r && meeting(m, slab, *r, edge, false) >= 0.5 - kTol;
}

std::array<bool, 4> continuity(const StructuralModel& m, const model::Slab& slab) {
    std::array<bool, 4> out{};
    const auto r = rectangle(m, slab.corners);
    if (!r) return out;
    for (int edge = 0; edge < 4; ++edge) out[static_cast<std::size_t>(edge)] = meeting(m, slab, *r, edge, true) >= 0.5 - kTol;
    return out;
}

double strip(const model::Slab& slab, const Rect& r, const std::array<bool, 4>& continuous, int edge) {
    const RibWays ways = ribWays(slab, r);
    const bool loaded = edge % 2 == 0 ? ways.y : ways.x;
    if (!loaded) return 0;
    const double span = edge % 2 == 0 ? r.ly() : r.lx();
    const bool own = continuous[static_cast<std::size_t>(edge)], other = continuous[static_cast<std::size_t>((edge + 2) % 4)];
    return span * (own == other ? 0.5 : own ? 0.625 : 0.375);
}

std::array<bool, 4> supportSides(const StructuralModel& m, const model::Slab& slab) {
    std::array<bool, 4> out{};
    const auto shape = region(m, slab);
    if (!shape) return out;
    const RibWays ways = ribWays(slab, shape->box());
    const auto lines = linesAt(m, shape->z);
    const auto& loop = shape->outline;
    for (std::size_t k = 0; k < loop.size(); ++k) {
        const auto &a = loop[k], &b = loop[(k + 1) % loop.size()];
        const bool alongX = same(a[1], b[1]);
        if (!(alongX ? ways.y : ways.x)) continue;
        const double at = alongX ? a[1] : a[0], middle = alongX ? (a[0] + b[0]) / 2 : (a[1] + b[1]) / 2;
        if (std::none_of(lines.begin(), lines.end(), [&](const Line& l) {
                return l.alongX == alongX && same(l.at, at) && middle > l.from - kTol && middle < l.to + kTol;
            }))
            continue;
        // De que lado da borda está a laje?
        const bool above = alongX ? shape->contains(middle, at + 1e-3) : shape->contains(at + 1e-3, middle);
        out[alongX ? (above ? 0 : 2) : (above ? 3 : 1)] = true;
    }
    return out;
}

std::vector<std::array<NodeId, 4>> bays(const StructuralModel& m, const std::set<ElementId>& elements,
                                        const std::set<NodeId>& nodes) {
    std::vector<std::array<NodeId, 4>> out;
    std::vector<double> levels;
    for (const auto& [id, n] : m.nodes()) levels.push_back(m.point3d(id).z);
    std::sort(levels.begin(), levels.end());
    levels.erase(std::unique(levels.begin(), levels.end(), same), levels.end());
    for (double z : levels) {
        const auto lines = linesAt(m, z);
        std::map<std::pair<long long, long long>, NodeId> at;
        const auto key = [](double v) { return std::llround(v * 1e5); };
        std::vector<double> xs, ys;
        for (const auto& [id, n] : m.nodes()) {
            const auto p = m.point3d(id);
            if (!same(p.z, z)) continue;
            at[{key(p.x), key(p.y)}] = id;
            xs.push_back(p.x), ys.push_back(p.y);
        }
        for (auto* list : {&xs, &ys}) {
            std::sort(list->begin(), list->end());
            list->erase(std::unique(list->begin(), list->end(), same), list->end());
        }
        for (const auto& [position, corner] : at) {
            const auto p = m.point3d(corner);
            // O menor retângulo fechado com este canto embaixo à esquerda.
            std::optional<std::array<NodeId, 4>> best;
            Rect found;
            for (double x1 : xs) {
                if (x1 <= p.x + 0.1) continue;
                for (double y1 : ys) {
                    if (y1 <= p.y + 0.1) continue;
                    const Rect r{p.x, x1, p.y, y1, z};
                    if (best && r.lx() * r.ly() >= found.lx() * found.ly()) continue;
                    const auto b = at.find({key(x1), key(p.y)}), c = at.find({key(x1), key(y1)}),
                               d = at.find({key(p.x), key(y1)});
                    if (b == at.end() || c == at.end() || d == at.end()) continue;
                    bool closed = true;
                    for (int edge = 0; edge < 4 && closed; ++edge) closed = !cover(lines, side(r, edge)).empty();
                    if (!closed || crossed(m, r)) continue;
                    best = {corner, b->second, c->second, d->second};
                    found = r;
                }
            }
            if (!best) continue;
            if (std::all_of(best->begin(), best->end(), [&](NodeId n) { return m.supports().count(n) > 0; }))
                continue;
            if (!nodes.empty() || !elements.empty()) {
                bool chosen = !nodes.empty() && std::all_of(best->begin(), best->end(),
                                                            [&](NodeId n) { return nodes.count(n) > 0; });
                if (!elements.empty()) {
                    bool all = true;
                    for (int edge = 0; edge < 4; ++edge)
                        for (ElementId e : cover(lines, side(found, edge))) all = all && elements.count(e);
                    chosen = chosen || all;
                }
                if (!chosen) continue;
            }
            bool taken = false;
            for (const auto& [id, slab] : m.slabs()) {
                const auto r = region(m, slab);
                taken = taken || (r && same(r->z, z) && overlap(*r, found.x0, found.x1, found.y0, found.y1));
            }
            if (!taken) out.push_back(*best);
        }
    }
    return out;
}

double selfLoad(const StructuralModel& m, const model::Slab& slab) {
    const auto material = m.materials().find(slab.material);
    if (material == m.materials().end()) return 0;
    if (!slab.ribbed()) return material->second.unitWeight * slab.thickness;
    const auto shape = region(m, slab);
    if (!shape) return 0;
    const SlabVolumes v = slabVolumes(slab, *shape);
    return (v.concrete * material->second.unitWeight + v.filler * slab.ribs.filler) / shape->area();
}

double totalLoad(const StructuralModel& m, const model::Slab& slab, bool selfWeight) {
    return (selfWeight ? selfLoad(m, slab) : 0) + slab.finishes + slab.live;
}

namespace {
// Peso da distância até o lado nas charneiras: menor no lado engastado, que
// assim recebe uma área maior.
double weight(const std::array<bool, 4>& continuous, int edge) {
    return continuous[static_cast<std::size_t>(edge)] ? 1 / std::sqrt(3.0) : 1.0;
}
// Vizinhos de um lado: o do começo (t = 0), o do fim (t = L) e o oposto.
std::array<int, 3> neighbours(int edge) {
    switch (edge) {
    case 0: return {3, 1, 2};
    case 1: return {0, 2, 3};
    case 2: return {3, 1, 0};
    default: return {0, 2, 1};
    }
}
}

double tributary(const Rect& r, const std::array<bool, 4>& continuous, int edge, double t) {
    const auto [first, last, opposite] = neighbours(edge);
    const double length = edge % 2 == 0 ? r.lx() : r.ly(), across = edge % 2 == 0 ? r.ly() : r.lx();
    const double own = weight(continuous, edge);
    const double cap = across * weight(continuous, opposite) / (own + weight(continuous, opposite));
    return std::max(0.0, std::min({weight(continuous, first) * t / own,
                                   weight(continuous, last) * (length - t) / own, cap}));
}

double topBar(const Slab& slab) { return slab.phi > 0 ? slab.phi : 0.008; }

Beside beside(const StructuralModel& m, const std::vector<ElementId>& beam, double width, bool reach) {
    Beside out;
    if (m.slabs().empty() || beam.empty()) return out;
    const double z = m.point3d(m.elements().at(beam.front()).start).z;
    struct Floor {
        Region region;
        const Slab* slab;
    };
    std::vector<Floor> floor;
    for (const auto& [id, slab] : m.slabs()) {
        if (!m.nodes().count(slab.corners[0]) || !same(m.point3d(slab.corners[0]).z, z)) continue;
        if (auto r = region(m, slab)) floor.push_back({std::move(*r), &slab});
    }
    if (floor.empty()) return out;
    const auto at = [&](double x, double y) -> const Floor* {
        for (const auto& f : floor)
            if (f.region.contains(x, y)) return &f;
        return nullptr;
    };
    // Da viga até a laje acabar, na direção (nx, ny).
    const auto run = [](const Region& r, double x, double y, double nx, double ny) {
        double nearest = 1e9;
        const auto cross = [&](const std::vector<PlanPoint>& loop) {
            for (std::size_t i = 0; i < loop.size(); ++i) {
                const auto &a = loop[i], &b = loop[(i + 1) % loop.size()];
                const double ex = b[0] - a[0], ey = b[1] - a[1], det = ex * ny - ey * nx;
                if (std::abs(det) < 1e-12) continue;
                const double t = (ex * (a[1] - y) - ey * (a[0] - x)) / det, u = (nx * (a[1] - y) - ny * (a[0] - x)) / det;
                if (t > 1e-9 && u > -1e-9 && u < 1 + 1e-9) nearest = std::min(nearest, t);
            }
        };
        cross(r.outline);
        for (const auto& hole : r.holes) cross(hole);
        return nearest;
    };
    out.any = {true, true}, out.free = {1e9, 1e9}, out.thickness = out.flange = 1e9;
    for (ElementId id : beam) {
        const auto& e = m.elements().at(id);
        const auto a = m.point3d(e.start), b = m.point3d(e.end);
        const double length = m.length(id), ux = (b.x - a.x) / length, uy = (b.y - a.y) / length;
        for (double share : {0.1, 0.5, 0.9})
            for (std::size_t side = 0; side < 2; ++side) {
                const double sign = side ? -1 : 1, nx = -uy * sign, ny = ux * sign, off = width / 2 + 0.02;
                const double px = a.x + (b.x - a.x) * share + nx * off, py = a.y + (b.y - a.y) * share + ny * off;
                const Floor* f = at(px, py);
                if (!f) {
                    out.any[side] = false, out.free[side] = 0;
                    continue;
                }
                const Slab& slab = *f->slab;
                out.some = true;
                out.thickness = std::min(out.thickness, slab.thickness);
                out.flange = std::min(out.flange, slab.ribbed() ? slab.ribs.topping : slab.thickness);
                out.bars = std::max(out.bars, slab.cover + topBar(slab));
                if (!reach) continue;
                const double gap = run(f->region, px, py, nx, ny) + off, ex = px + nx * (gap - off), ey = py + ny * (gap - off);  // do eixo da viga
                bool shared = at(ex + nx * 0.06, ey + ny * 0.06) != nullptr;
                for (const auto& line : linesAt(m, z)) {
                    if (shared) break;
                    shared = std::abs((line.alongX ? ey : ex) - line.at) < 0.05 && (line.alongX ? ex : ey) > line.from - 0.05 && (line.alongX ? ex : ey) < line.to + 0.05;
                }
                out.free[side] = std::min(out.free[side], shared ? std::max(0.0, (gap - width) / 2) : std::max(0.0, gap - width / 2));
            }
    }
    if (!out.some) return {};
    for (std::size_t side = 0; side < 2; ++side)
        if (!out.any[side] || out.free[side] > 1e8) out.free[side] = 0;
    return out;
}

bool touchesSlab(const StructuralModel& m, NodeId node) {
    const auto p = m.point3d(node);
    return std::any_of(m.slabs().begin(), m.slabs().end(), [&](const auto& item) {
        const auto r = region(m, item.second);
        if (!r || !same(p.z, r->z)) return false;
        const auto parts = r->parts();
        return std::any_of(parts.begin(), parts.end(), [&](const Rect& q) {
            return p.x > q.x0 - kTol && p.x < q.x1 + kTol && p.y > q.y0 - kTol && p.y < q.y1 + kTol;
        });
    });
}

std::vector<std::vector<NodeId>> diaphragms(const StructuralModel& m) {
    std::vector<std::set<NodeId>> floors;
    for (const auto& [id, slab] : m.slabs()) {
        const auto r = region(m, slab);
        if (!r) continue;
        const auto parts = r->parts();
        std::set<NodeId> own;
        for (const auto& [node, n] : m.nodes()) {
            const auto p = m.point3d(node);
            if (same(p.z, r->z) && std::any_of(parts.begin(), parts.end(), [&](const Rect& q) {
                    return p.x > q.x0 - kTol && p.x < q.x1 + kTol && p.y > q.y0 - kTol && p.y < q.y1 + kTol;
                }))
                own.insert(node);
        }
        // Junta com todos os pisos que ela toca.
        for (std::size_t i = 0; i < floors.size();) {
            const auto common = std::count_if(own.begin(), own.end(), [&](NodeId n) { return floors[i].count(n) > 0; });
            if (common < 2) {
                ++i;
                continue;
            }
            own.insert(floors[i].begin(), floors[i].end());
            floors.erase(floors.begin() + static_cast<std::ptrdiff_t>(i));
            i = 0;
        }
        floors.push_back(std::move(own));
    }
    std::vector<std::vector<NodeId>> out;
    for (const auto& floor : floors) out.emplace_back(floor.begin(), floor.end());
    return out;
}

Loaded loaded(const StructuralModel& m, bool selfWeight, const MeshOptions& mesh) {
    Loaded out{m};
    for (const auto& [id, slab] : m.slabs()) out.model.removeSlab(id);
    for (const auto& [id, slab] : m.slabs()) {
        if (const std::string problem = check(m, slab, mesh); !problem.empty()) {
            out.errors.push_back("Laje L" + std::to_string(id) + ": " + problem + ".");
            continue;
        }
    }
    if (!out.errors.empty()) return out;
    int next = m.loads().empty() ? 1 : m.loads().rbegin()->first + 1;
    // Pisos por malha: as cargas já vêm prontas.
    std::vector<double> done;
    for (const auto& [id, slab] : m.slabs()) {
        const Region own = *region(m, slab);
        if (!meshedFloor(m, own.z, mesh)) continue;
        ++out.meshed;
        if (selfWeight) out.selfWeight += selfLoad(m, slab) * own.area();
        if (std::any_of(done.begin(), done.end(), [&](double z) { return same(z, own.z); })) continue;
        done.push_back(own.z);
        const auto floor = solveFloor(m, own.z, selfWeight, mesh);
        if (!floor->error.empty()) {
            char level[32];
            std::snprintf(level, sizeof level, "%.2f", own.z);
            std::string text = level;
            std::replace(text.begin(), text.end(), '.', ',');
            out.errors.push_back("Piso na cota " + text + " m: " + floor->error + ".");
            continue;
        }
        for (std::size_t i = 0; i < floor->loads.size(); ++i) {
            model::Load load = floor->loads[i];
            load.id = next++;
            if (floor->origin[i]) out.origin[load.id] = floor->origin[i];
            out.model.insertLoad(load);
        }
        out.total += floor->total;
    }
    if (!out.errors.empty()) return out;
    for (const auto& [id, slab] : m.slabs()) {
        if (std::any_of(done.begin(), done.end(), [&](double z) { return same(z, m.point3d(slab.corners[0]).z); })) continue;
        const Rect r = *rectangle(m, slab.corners);
        const auto continuous = continuity(m, slab);
        const double live = slab.live, dead = totalLoad(m, slab, selfWeight) - live, q = dead + live;
        if (selfWeight) out.selfWeight += selfLoad(m, slab) * r.lx() * r.ly();
        if (!(q > 0)) continue;
        for (int edge = 0; edge < 4; ++edge) {
            const Side s = side(r, edge);
            const double length = s.to - s.from, across = edge % 2 == 0 ? r.ly() : r.lx();
            const auto [first, last, opposite] = neighbours(edge);
            const double own = weight(continuous, edge), wf = weight(continuous, first), wl = weight(continuous, last);
            const double cap = across * weight(continuous, opposite) / (own + weight(continuous, opposite));
            // Pontos em que a largura muda de inclinação.
            std::vector<double> cuts{0, length, wl * length / (wf + wl), cap * own / wf, length - cap * own / wl};
            const RibWays ways = ribWays(slab, r);
            const bool oneWay = ways.x != ways.y;
            if (oneWay) cuts = {0, length};
            const auto lines = linesAt(m, r.z);
            const auto bars = cover(lines, s);
            for (const auto& line : lines)
                if (std::count(bars.begin(), bars.end(), line.id))
                    cuts.push_back(line.from - s.from), cuts.push_back(line.to - s.from);
            std::erase_if(cuts, [&](double t) { return t < 0 || t > length; });
            std::sort(cuts.begin(), cuts.end());
            cuts.erase(std::unique(cuts.begin(), cuts.end(), same), cuts.end());
            for (std::size_t i = 1; i < cuts.size(); ++i) {
                const double a = cuts[i - 1], b = cuts[i];
                const double wa = oneWay ? strip(slab, r, continuous, edge) : tributary(r, continuous, edge, a),
                             wb = oneWay ? wa : tributary(r, continuous, edge, b);
                if (wa <= kTol && wb <= kTol) continue;
                const double middle = s.from + (a + b) / 2;
                for (const auto& line : lines) {
                    if (!std::count(bars.begin(), bars.end(), line.id) || middle < line.from || middle > line.to)
                        continue;
                    const auto& e = m.elements().at(line.id);
                    const auto start = m.point3d(e.start);
                    const double origin = s.alongX ? start.x : start.y;
                    double s0 = std::abs(s.from + a - origin), s1 = std::abs(s.from + b - origin);
                    double w0 = wa, w1 = wb;
                    if (s0 > s1) std::swap(s0, s1), std::swap(w0, w1);
                    // Permanente e acidental em cargas separadas, para as combinações.
                    for (const auto& [value, action] : {std::pair{dead, model::Action::Permanent},
                                                        std::pair{live, model::Action::Live}}) {
                        if (!(value > 0)) continue;
                        model::Load load{next++, model::LoadType::Distributed, -value * w0};
                        load.valueEnd = -value * w1;
                        load.segments = {{line.id, s0, std::min(s1, m.length(line.id))}};
                        load.action = action;
                        if (action == model::Action::Live) out.origin[load.id] = id;
                        out.model.insertLoad(load);
                    }
                    out.total += q * (wa + wb) / 2 * (b - a);
                    break;
                }
            }
        }
    }
    return out;
}
}
