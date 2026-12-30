#include "core/concrete/Node.h"
#include "core/concrete/Supports.h"

#include "core/solver/Joints.h"
#include "core/solver/Spatial.h"

#include <algorithm>
#include <cmath>

namespace viga::concrete {
namespace {
std::string millimetres(double diameter) {
    std::string out = std::to_string(static_cast<int>(std::lround(diameter * 1e4)));
    if (out.ends_with('0')) return out.substr(0, out.size() - 1);
    return out.substr(0, out.size() - 1) + "," + out.back();
}
}

std::vector<ColumnBar> columnBarsAt(const model::StructuralModel& m, const ColumnDesign& column, model::ElementId element) {
    std::vector<ColumnBar> out;
    const Lance* lance = column.lanceOf(element);
    if (!lance || !lance->bars()) return out;
    const auto index = static_cast<std::size_t>(lance - column.lances.data());
    const auto axes = solver::localAxes(m, element);
    const auto shifts = solver::columnShifts(m);
    const auto shiftOf = [&](model::ElementId id) {
        const auto found = shifts.find(id);
        return found == shifts.end() ? std::array{0.0, 0.0} : found->second;
    };
    const auto put = [&](const SteelBar& bar, double diameter, BarFate fate, bool starter, const std::array<double, 2>& shift) {
        out.push_back({bar.z * axes.z.x + bar.y * axes.y.x + shift[0], bar.z * axes.z.y + bar.y * axes.y.y + shift[1], diameter, fate, starter});
    };
    const Transition* above = column.transitionAbove(index);
    const auto bars = barsOf(*lance, column.cover);
    const auto own = shiftOf(element);
    for (std::size_t i = 0; i < bars.size(); ++i) {
        BarFate fate = index + 1 == column.lances.size() ? BarFate::End : BarFate::Straight;
        if (above)
            for (const auto& link : above->links)
                if (link.lower == static_cast<int>(i)) fate = link.fate;
        put(bars[i], lance->phi, fate, false, own);
    }
    if (above && above->starters && index + 1 < column.lances.size()) {
        const Lance& next = column.lances[index + 1];
        const auto upper = barsOf(next, column.cover);
        const auto shift = shiftOf(next.elements.front());
        for (const auto& link : above->links)
            if (link.lower < 0) put(upper[static_cast<std::size_t>(link.upper)], above->starterDiameter, BarFate::Straight, true, shift);
    }
    return out;
}

std::vector<NodeCheck> checkNodes(const model::StructuralModel& m, const BeamDetail& detail, const Design& d,
                                  const std::map<int, ColumnDesign>& columns) {
    std::vector<NodeCheck> out;
    if (!d.errors.empty() || d.elements.empty()) return out;
    const int id = detail.id;
    const auto& p = detail.params;
    const auto& first = m.elements().at(d.elements.front());
    const auto a = m.point3d(first.start), b = m.point3d(first.end);
    const double run = std::hypot(b.x - a.x, b.y - a.y), nx = -(b.y - a.y) / run, ny = (b.x - a.x) / run;
    for (std::size_t k = 0; k < d.holders.size(); ++k) {
        const BeamSupport& support = d.holders[k];
        if (support.kind != SupportKind::Column) continue;
        NodeCheck check;
        check.beam = id, check.support = k, check.column = m.detailOf(support.element);
        const auto column = columns.find(check.column);
        if (column == columns.end() || !column->second.errors.empty()) {
            out.push_back(check);
            continue;
        }
        // Faixa dentro do estribo da viga, com as barras do pilar no caminho.
        const double from = -d.width / 2 + p.cover + d.phiStirrup, to = -from;
        std::vector<std::pair<double, double>> blocked;
        for (const auto& bar : columnBarsAt(m, column->second, support.element)) {
            const double u = bar.x * nx + bar.y * ny;
            blocked.push_back({u - bar.diameter / 2, u + bar.diameter / 2});
        }
        std::sort(blocked.begin(), blocked.end());
        struct Row { int count = 0; double diameter = 0; };
        std::map<std::pair<Face, int>, Row> rows;
        for (const double x : {support.x - 1e-3, support.x + 1e-3}) {
            if (x < 0 || x > d.length) continue;
            std::map<std::pair<Face, int>, Row> here;
            for (const auto* bar : d.barsAt(x)) {
                if (bar->face != Face::Bottom && bar->face != Face::Top) continue;
                if (std::abs(bar->across - d.boxWidth() / 2) > d.width / 2) continue;  // na mesa
                Row& row = here[{bar->face, bar->layer}];
                ++row.count, row.diameter = std::max(row.diameter, bar->diameter);
            }
            for (const auto& [key, row] : here)
                if (row.count > rows[key].count) rows[key] = row;
        }
        for (const auto& [key, row] : rows) {
            const double gap = std::max({0.02, row.diameter, 1.2 * p.aggregate});
            int room = 0;
            double at = from;
            const auto count = [&](double end) {
                const double wide = end - at;
                if (wide >= row.diameter - 1e-4) room += 1 + static_cast<int>(std::floor((wide - row.diameter) / (row.diameter + gap) + 1e-6));
            };
            for (const auto& [low, high] : blocked) {
                if (high <= from || low >= to) continue;
                count(std::min(low, to));
                at = std::max(at, high);
            }
            count(to);
            if (room >= row.count) continue;
            check.passes = false, check.face = key.first, check.room = room;
            check.problem = "No pilar " + m.elementNames({support.element}) + " não passam as " + std::to_string(row.count) + " barras φ" +
                            millimetres(row.diameter) + " da " + std::to_string(key.second) + "ª camada " +
                            (key.first == Face::Top ? "de cima" : "de baixo") + ": entre as barras do pilar cabem " + std::to_string(room) +
                            ". Use menos barras por camada na viga ou mude o número de barras do pilar.";
            break;
        }
        out.push_back(check);
    }
    return out;
}

std::vector<NodeCheck> checkNodes(const model::StructuralModel& m, const std::map<int, Design>& beams,
                                  const std::map<int, ColumnDesign>& columns) {
    std::vector<NodeCheck> out;
    for (const auto& [id, d] : beams) {
        const auto detail = m.details().find(id);
        if (detail == m.details().end()) continue;
        const auto own = checkNodes(m, detail->second, d, columns);
        out.insert(out.end(), own.begin(), own.end());
    }
    return out;
}

namespace {
// Uma viga detalhada que passa pelo nó ou termina nele.
struct Through {
    int id = 0;
    const Design* design = nullptr;
    const Params* params = nullptr;
    double x = 0;                   // o nó, ao longo da viga
    std::array<double, 2> way{};    // sentido da viga
};
std::vector<Through> beamsAt(const model::StructuralModel& m, model::NodeId node, const std::map<int, Design>& beams,
                             const BeamDetail* draft = nullptr, const Design* own = nullptr) {
    std::vector<Through> out;
    for (model::ElementId bar : m.elementsOf(node)) {
        if (!m.level(bar)) continue;
        const bool mine = own && std::find(own->elements.begin(), own->elements.end(), bar) != own->elements.end();
        const int id = mine ? draft->id : m.detailOf(bar);
        const auto found = mine ? beams.end() : beams.find(id);
        const Design* const d = mine ? own : id && found != beams.end() ? &found->second : nullptr;
        if (!d || !d->errors.empty() || d->bars.empty()) continue;
        if (std::any_of(out.begin(), out.end(), [id](const Through& t) { return t.id == id; })) continue;
        Through t;
        t.id = id, t.design = d, t.params = mine ? &draft->params : &m.details().at(id).params;
        for (model::ElementId e : d->elements) {
            if (m.elements().at(e).start == node) break;
            t.x += m.length(e);
            if (m.elements().at(e).end == node) break;
        }
        const auto& first = m.elements().at(d->elements.front());
        const auto a = m.point3d(first.start), b = m.point3d(first.end);
        const double run = std::hypot(b.x - a.x, b.y - a.y);
        t.way = {(b.x - a.x) / run, (b.y - a.y) / run};
        out.push_back(t);
    }
    return out;
}
bool parallel(const Through& a, const Through& b) { return std::abs(a.way[0] * b.way[0] + a.way[1] * b.way[1]) > 0.985; }
}

NodeStack nodeStack(const model::StructuralModel& m, model::NodeId node, const std::map<int, Design>& beams,
                    const BeamDetail* draft, const Design* own) {
    NodeStack out;
    out.node = node;
    const auto through = beamsAt(m, node, beams, draft, own);
    if (std::all_of(through.begin(), through.end(), [&](const Through& t) { return parallel(t, through.front()); })) return out;
    const auto beamOf = [&](int id) -> const Through& { return *std::find_if(through.begin(), through.end(), [id](const Through& t) { return t.id == id; }); };
    for (const auto& t : through) {
        const Design& d = *t.design;
        std::map<std::pair<Face, int>, StackLayer> rows;
        for (const double x : {t.x - 1e-3, t.x + 1e-3}) {
            if (x < 0 || x > d.length) continue;
            std::map<std::pair<Face, int>, StackLayer> here;
            for (const auto* bar : d.barsAt(x)) {
                if (bar->face != Face::Top && bar->face != Face::Bottom) continue;
                if (std::abs(bar->across - d.boxWidth() / 2) > d.width / 2) continue;  // na mesa
                StackLayer& row = here[{bar->face, bar->layer}];
                const double sink = d.sinkAt(t.x, bar->face), z = -t.params->drop - d.height + bar->height + (bar->face == Face::Top ? -sink : sink);
                // Centro da camada: a de fora encosta no estribo, com a bitola maior.
                if (bar->diameter > row.diameter) row.assumed = z;
                row.beam = t.id, row.face = bar->face, row.layer = bar->layer, ++row.count, row.diameter = std::max(row.diameter, bar->diameter);
            }
            for (const auto& [key, row] : here)
                if (row.count > rows[key].count) rows[key] = row;
        }
        for (auto& [key, row] : rows) row.placed = row.assumed, out.layers.push_back(row);
    }
    // De cada face para dentro, na ordem em que o cálculo as pôs.
    for (const Face face : {Face::Top, Face::Bottom}) {
        const double in = face == Face::Top ? -1 : 1;
        std::vector<StackLayer*> order;
        for (auto& l : out.layers)
            if (l.face == face) order.push_back(&l);
        std::stable_sort(order.begin(), order.end(), [in](const StackLayer* a, const StackLayer* b) { return in * a->assumed < in * b->assumed - 1e-9; });
        for (std::size_t i = 0; i < order.size(); ++i) {
            StackLayer& l = *order[i];
            const Through& own = beamOf(l.beam);
            for (bool moved = true; moved;) {
                moved = false;
                for (std::size_t k = 0; k < i; ++k) {
                    const StackLayer& other = *order[k];
                    const bool same = other.beam == l.beam;
                    if (!same && parallel(own, beamOf(other.beam))) continue;
                    const double apart = (l.diameter + other.diameter) / 2 + (same ? std::max(0.02, l.diameter) : 0);
                    // Até 2 mm se resolvem com a folga da armação.
                    if (in * (l.placed - other.placed) >= apart - 0.002 || (!same && in * (other.placed - l.placed) >= apart - 0.002)) continue;
                    l.placed = other.placed + in * apart, moved = true;
                }
            }
        }
        for (const auto& t : through) {
            double area = 0, sum = 0;
            for (const auto* l : order)
                if (l->beam == t.id) {
                    const double a = l->count * l->diameter * l->diameter;
                    area += a, sum += a * in * (l->placed - l->assumed);
                }
            if (!(area > 0) || sum / area < 0.002) continue;
            Settle s;
            s.beam = t.id, s.face = face, s.extra = sum / area, s.x = t.x;
            for (model::ElementId bar : m.elementsOf(node))
                if (m.level(bar))
                    for (const auto& o : through)
                        if (!parallel(o, t) && std::find(o.design->elements.begin(), o.design->elements.end(), bar) != o.design->elements.end()) s.against = bar;
            const Design& d = *t.design;
            for (const auto& st : d.stations) {
                if (std::abs(st.x - t.x) > 0.05) continue;
                const double acting = face == Face::Top ? -st.mdMin : st.mdMax, resisting = face == Face::Top ? st.mrdNegative : st.mrdPositive;
                if (acting > 500 && resisting > 0) s.before = std::max(s.before, acting / resisting);
            }
            const double depth = face == Face::Top ? d.dTop - d.sinkAt(t.x) : d.d - d.sinkAt(t.x, Face::Bottom);
            s.after = s.before * depth / std::max(0.01, depth - s.extra);
            out.settles.push_back(s);
        }
    }
    return out;
}

std::vector<NodeStack> nodeStacks(const model::StructuralModel& m, const std::map<int, Design>& beams) {
    std::map<model::NodeId, bool> nodes;
    for (const auto& [id, d] : beams)
        for (model::ElementId e : d.elements)
            if (m.elements().count(e)) nodes[m.elements().at(e).start], nodes[m.elements().at(e).end];
    std::vector<NodeStack> out;
    for (const auto& [node, _] : nodes)
        if (auto stack = nodeStack(m, node, beams); !stack.layers.empty()) out.push_back(std::move(stack));
    return out;
}

NodeCage nodeCage(const model::StructuralModel& m, model::NodeId node, const std::map<int, Design>& beams,
                  const std::map<int, ColumnDesign>& columns) {
    NodeCage out;
    using Point = std::array<double, 3>;
    constexpr double kSeen = 0.55;  // quanto se vê de cada peça além do nó (m)
    const auto through = beamsAt(m, node, beams);
    const auto stack = nodeStack(m, node, beams);
    double deepest = 0.4, reach = 0.15;
    for (const auto& t : through) deepest = std::max(deepest, t.design->height + t.params->drop);
    // O pilar que passa pelo nó, ou que termina nele.
    model::ElementId below = 0, above = 0;
    for (model::ElementId id : m.elementsOf(node)) {
        if (!m.vertical(id)) continue;
        const auto& e = m.elements().at(id);
        (m.point3d(e.start == node ? e.end : e.start).z < m.point3d(node).z ? below : above) = id;
    }
    const auto prism = [&](const std::vector<std::array<double, 2>>& plan, double z0, double z1) {
        for (double z : {z0, z1}) {
            std::vector<Point> ring;
            for (const auto& q : plan) ring.push_back({q[0], q[1], z});
            if (!ring.empty()) ring.push_back(ring.front()), out.concrete.push_back(std::move(ring));
        }
        if (plan.size() <= 8)
            for (const auto& q : plan) out.concrete.push_back({{q[0], q[1], z0}, {q[0], q[1], z1}});
    };
    for (model::ElementId id : {below, above}) {
        if (!id) continue;
        const auto plan = columnPlan(m, id);
        for (const auto& q : plan) reach = std::max(reach, std::hypot(q[0], q[1]));
        const double from = id == below ? -deepest - kSeen : 0, to = id == below ? 0 : kSeen;
        prism(plan, from, to);
        const auto found = columns.find(m.detailOf(id));
        if (found == columns.end() || !found->second.errors.empty()) continue;
        const ColumnDesign& c = found->second;
        const Lance* lance = c.lanceOf(id);
        if (!lance || !lance->bars() || (id == above && below && c.lanceOf(below) == lance)) continue;
        const bool ends = id == below && !above;
        for (const auto& bar : columnBarsAt(m, c, id)) {
            if (id == above && bar.starter) continue;
            CageBar one;
            one.kind = bar.starter ? CageBar::Kind::Starter : CageBar::Kind::Column, one.diameter = bar.diameter;
            const bool stops = bar.fate == BarFate::Stop || (ends && bar.fate == BarFate::End);
            const double top = stops ? -c.cover - bar.diameter / 2 : id == below && above ? kSeen : to;
            one.points = {{bar.x, bar.y, from}, {bar.x, bar.y, top}};
            if (stops) {
                double hook = 12 * bar.diameter;
                for (const auto& g : lance->groups)
                    if (g.fate == bar.fate && g.hook > 0) hook = g.hook;
                const double away = std::max(1e-6, std::hypot(bar.x, bar.y));
                one.points.push_back({bar.x - bar.x / away * hook, bar.y - bar.y / away * hook, top});
            }
            out.bars.push_back(std::move(one));
        }
        // Estribos do pilar, também dentro do nó: o contorno por dentro do cobrimento.
        double cx = 0, cy = 0;
        for (const auto& q : plan) cx += q[0] / static_cast<double>(plan.size()), cy += q[1] / static_cast<double>(plan.size());
        const double step = std::max(0.05, lance->spacing);
        for (double z = from + step / 2; z < to - 0.03; z += step) {
            CageBar tie;
            tie.kind = CageBar::Kind::Tie, tie.diameter = lance->phiStirrup, tie.closed = true;
            for (const auto& q : plan) {
                const double sx = q[0] > cx ? -1 : 1, sy = q[1] > cy ? -1 : 1;
                const double r = std::max(1e-6, std::hypot(q[0] - cx, q[1] - cy));
                if (lance->shape == ColumnShape::Circle) tie.points.push_back({cx + (q[0] - cx) * (1 - c.cover / r), cy + (q[1] - cy) * (1 - c.cover / r), z});
                else tie.points.push_back({q[0] + sx * c.cover, q[1] + sy * c.cover, z});
            }
            if (lance->shape != ColumnShape::Angle) out.bars.push_back(std::move(tie));
        }
    }
    for (const auto& t : through) {
        const Design& d = *t.design;
        const double seen = reach + kSeen, ux = t.way[0], uy = t.way[1], floor = -t.params->drop;
        const double lo = std::max(-seen, -t.x), hi = std::min(seen, d.length - t.x);
        const auto at = [&](double along, double across, double z) { return Point{ux * along - uy * across, uy * along + ux * across, z}; };
        // Arestas da viga.
        for (double z : {floor, floor - d.height})
            for (double side : {-d.width / 2, d.width / 2}) out.concrete.push_back({at(lo, side, z), at(hi, side, z)});
        for (const auto* bar : [&] {
                 std::vector<const Bar*> list;
                 for (const auto& b : d.bars)
                     if (b.x1 - t.x > lo + 0.02 && b.x0 - t.x < hi - 0.02) list.push_back(&b);
                 return list;
             }()) {
            if (bar->face == Face::Flange) continue;
            double z = floor - d.height + bar->height;
            if (bar->face == Face::Top) z -= d.sinkAt(t.x);
            if (bar->face == Face::Bottom) z += d.sinkAt(t.x, Face::Bottom);
            for (const auto& l : stack.layers)
                if (l.beam == t.id && l.face == bar->face && l.layer == bar->layer) z += l.placed - l.assumed;
            const double across = bar->across - d.boxWidth() / 2, from = std::max(bar->x0 - t.x, -seen), to = std::min(bar->x1 - t.x, seen);
            const double way = bar->face == Face::Top ? -1 : 1, room = d.height - 2 * t.params->cover;
            const bool free = below != 0;  // a dobra comprida desce pelo pilar
            CageBar one;
            one.kind = bar->face == Face::Top ? CageBar::Kind::Top : CageBar::Kind::Bottom, one.beam = t.id, one.diameter = bar->diameter;
            if (bar->hook0 && bar->x0 - t.x > -seen) one.points.push_back(at(from, across, z + way * std::min(bar->leg0, free ? 1.0 : room)));
            one.points.push_back(at(from, across, z)), one.points.push_back(at(to, across, z));
            if (bar->hook1 && bar->x1 - t.x < seen) one.points.push_back(at(to, across, z + way * std::min(bar->leg1, free ? 1.0 : room)));
            out.bars.push_back(std::move(one));
        }
        for (const auto& a : d.anchors) {
            if (std::abs(a.x - t.x) > 1e-6 || !a.hairpins) continue;
            const double in = t.x < 1e-6 ? 1 : -1, half = d.width / 2 - t.params->cover - d.phiStirrup;
            double face = reach;
            for (const auto& h : d.holders)
                if (std::abs(h.x - t.x) < 1e-6) face = t.x < 1e-6 ? h.after : h.before;
            for (int k = 0; k < a.hairpins; ++k) {
                const double z = floor - d.height + t.params->cover + 0.05 + 0.03 * k, tip = in * (face - a.available), end = std::clamp(tip + in * a.hairpinLeg, -seen, seen);
                out.bars.push_back({CageBar::Kind::Hairpin, t.id, a.hairpinDiameter, {at(end, -half, z), at(tip, -half, z), at(tip, half, z), at(end, half, z)}, false});
            }
        }
        // Estribos da viga, a partir da face do apoio.
        double before = 0, after = 0;
        for (const auto& h : d.holders)
            if (std::abs(h.x - t.x) < 1e-6) before = h.before, after = h.after;
        const double b = d.width / 2 - t.params->cover, z0 = floor - d.height + t.params->cover, z1 = floor - t.params->cover;
        for (const bool right : {false, true}) {
            const double step = std::max(0.05, d.at(std::clamp(t.x + (right ? 0.3 : -0.3), 0.0, d.length)).spacing);
            for (double s = 0.05; s < 2; s += step) {
                const double along = right ? after + s : -before - s;
                if (along < lo + 0.01 || along > hi - 0.01) break;
                out.bars.push_back({CageBar::Kind::Stirrup, t.id, d.phiStirrup, {at(along, -b, z0), at(along, b, z0), at(along, b, z1), at(along, -b, z1)}, true});
            }
        }
    }
    return out;
}

std::vector<JointShear> jointShears(const model::StructuralModel& m, const BeamDetail& detail, const Design& d) {
    std::vector<JointShear> out;
    if (!d.errors.empty() || d.elements.empty()) return out;
    const auto wayOf = [&](model::ElementId id, model::NodeId from) {
        const auto& e = m.elements().at(id);
        const auto a = m.point3d(from), b = m.point3d(e.start == from ? e.end : e.start);
        const double run = std::hypot(b.x - a.x, b.y - a.y);
        return std::array{(b.x - a.x) / run, (b.y - a.y) / run};
    };
    const auto& first = m.elements().at(d.elements.front());
    const auto way = wayOf(d.elements.front(), first.start);
    const std::array<double, 2> normal{-way[1], way[0]};
    for (std::size_t k = 0; k < d.holders.size(); ++k) {
        const BeamSupport& s = d.holders[k];
        // Com outra viga na continuação, detalhada à parte, falta o momento do outro lado.
        if (s.kind != SupportKind::Column || s.through || !(s.swing > 500)) continue;
        model::NodeId node = first.start;
        double at = 0;
        for (model::ElementId id : d.elements) {
            at += m.length(id);
            if (std::abs(at - s.x) < 1e-6) node = m.elements().at(id).end;
        }
        // O pilar segue para cima? E que vigas chegam de lado?
        bool above = false;
        std::array<double, 2> lateral{};
        for (model::ElementId id : m.elementsOf(node)) {
            const auto& e = m.elements().at(id);
            if (m.vertical(id)) {
                const double z = m.point3d(e.start == node ? e.end : e.start).z - m.point3d(node).z;
                above = above || z >= s.width() - 1e-9;
            } else if (m.level(id)) {
                const auto other = wayOf(id, node);
                const double side = other[0] * normal[0] + other[1] * normal[1];
                const auto section = m.sections().find(m.elements().at(id).section);
                if (std::abs(side) < 0.9 || section == m.sections().end() || section->second.dimensions.empty()) continue;
                const auto& q = section->second;
                const double web = q.shape == "t" || q.shape == "t_inverted" ? q.dimensions[2] : q.dimensions[0];
                lateral[side > 0 ? 1 : 0] = std::max(lateral[side > 0 ? 1 : 0], web);
            }
        }
        const bool confined = std::min(lateral[0], lateral[1]) >= 0.75 * s.width() - 1e-9;
        const bool passes = s.x > 1e-6 && s.x < d.length - 1e-6;  // a viga existe dos dois lados
        JointShear j;
        j.beam = detail.id, j.support = k, j.column = s.element;
        const int steps = (above ? 1 : 0) + (passes ? 1 : 0) + (confined ? 1 : 0);
        j.factor = steps == 3 ? 24 : steps == 2 ? 20 : steps == 1 ? 15 : 12;
        // Largura útil: a do pilar, até a da viga mais a altura do nó, e centrada na viga.
        const auto outline = columnPlan(m, s.element);
        double low = 1e9, high = -1e9;
        for (const auto& q : outline) low = std::min(low, q[0] * normal[0] + q[1] * normal[1]), high = std::max(high, q[0] * normal[0] + q[1] * normal[1]);
        const double wide = high - low, nearest = std::min(high, -low);
        const double b = std::min({wide, d.width + s.width(), 2 * std::max(nearest, d.width / 2)});
        j.area = b * s.width();
        const auto& p = detail.params;
        j.resistance = 0.75 * j.factor * 0.083 * std::sqrt(p.fck / 1e6) * 1e6 * j.area;
        j.force = s.swing / (0.9 * std::min(d.d, d.dTop));
        out.push_back(j);
    }
    return out;
}
}
