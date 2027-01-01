#include "core/steel/Bracing.h"
#include "core/sections/Folded.h"
#include "core/steel/Member.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace viga::metal {
namespace {
using model::ElementId;
using model::NodeId;
using model::Point3;
using model::StructuralModel;

Point3 minus(const Point3& a, const Point3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
double dot(const Point3& a, const Point3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
double norm(const Point3& a) { return std::sqrt(dot(a, a)); }
NodeId other(const model::Element& e, NodeId node) { return e.start == node ? e.end : e.start; }

struct Diagonal {
    std::vector<ElementId> bars;
    NodeId a = 0, b = 0;
};
// As duas se cruzam no meio de ambas, no mesmo plano.
bool crossing(const StructuralModel& m, const Diagonal& p, const Diagonal& q) {
    const auto middle = [&](const Diagonal& d) {
        const auto a = m.point3d(d.a), b = m.point3d(d.b);
        return Point3{(a.x + b.x) / 2, (a.y + b.y) / 2, (a.z + b.z) / 2};
    };
    const double size = norm(minus(m.point3d(p.b), m.point3d(p.a)));
    return norm(minus(middle(p), middle(q))) < 0.02 * size;
}
}

namespace {
using Meetings = std::map<NodeId, std::vector<ElementId>>;
// Diagonais inteiras, e os pares que formam X; vazio se não há nenhuma barra só à tração.
std::vector<std::pair<Diagonal, Diagonal>> crossesOf(const StructuralModel& m, Meetings& at) {
    std::vector<std::pair<Diagonal, Diagonal>> out;
    bool any = false;
    for (const auto& [id, e] : m.elements()) any = any || e.steel.tie;
    if (!any) return out;
    for (const auto& [id, e] : m.elements()) at[e.start].push_back(id), at[e.end].push_back(id);
    const auto towards = [&](ElementId id, NodeId from) {
        const auto v = minus(m.point3d(other(m.elements().at(id), from)), m.point3d(from));
        const double l = std::max(norm(v), 1e-12);
        return Point3{v.x / l, v.y / l, v.z / l};
    };
    // Diagonais inteiras: os trechos em linha, de ponta a ponta.
    std::vector<Diagonal> all;
    std::set<ElementId> used;
    for (const auto& [id, e] : m.elements()) {
        if (!e.steel.tie || used.count(id)) continue;
        used.insert(id);
        Diagonal d{{id}, e.start, e.end};
        for (NodeId* tip : {&d.a, &d.b})
            for (ElementId from = id, next = id; next; from = next) {
                if (next != id) *tip = other(m.elements().at(next), *tip);
                next = 0;
                for (ElementId candidate : at.at(*tip))
                    if (candidate != from && !used.count(candidate) && m.elements().at(candidate).steel.tie && dot(towards(candidate, *tip), towards(from, *tip)) < -0.9999) next = candidate;
                if (next) used.insert(next), d.bars.push_back(next);
            }
        all.push_back(std::move(d));
    }
    for (std::size_t i = 0; i < all.size(); ++i)
        for (std::size_t k = i + 1; k < all.size(); ++k)
            if (crossing(m, all[i], all[k])) out.push_back({all[i], all[k]});
    return out;
}
}

namespace {
void holdColumns(const StructuralModel& m, const Meetings& at, Bracing& out) {
    // Barras deitadas de chapa dobrada, sem telha, e os nós delas no meio de um pilar de aço.
    std::map<NodeId, std::vector<ElementId>> line;
    for (const auto& [id, e] : m.elements()) {
        const auto s = m.sections().find(e.section);
        if (s != m.sections().end() && sections::isFolded(s->second.shape) && !e.steel.sheeted && !e.steel.tie && m.level(id)) line[e.start].push_back(id), line[e.end].push_back(id);
    }
    std::map<NodeId, ElementId> columns;
    for (const auto& [node, bars] : line) {
        ElementId below = 0, above = 0;
        for (ElementId id : at.at(node))
            if (m.vertical(id) && isSteel(m, id)) (m.point3d(other(m.elements().at(id), node)).z < m.point3d(node).z ? below : above) = id;
        if (below && above) columns[node] = below;
    }
    if (columns.empty()) return;
    // De cada nó ao contravento mais próximo, pelas próprias escoras.
    std::map<NodeId, double> far;
    std::map<NodeId, ElementId> via;
    std::set<std::pair<double, NodeId>> open;
    for (const auto& [node, bars] : line) {
        const auto& all = at.at(node);
        if (std::any_of(all.begin(), all.end(), [&](ElementId id) { return m.elements().at(id).steel.tie; })) far[node] = 0, open.insert({0, node});
    }
    while (!open.empty()) {
        const auto [gone, node] = *open.begin();
        open.erase(open.begin());
        for (ElementId id : line.at(node)) {
            const NodeId next = other(m.elements().at(id), node);
            const double length = gone + m.length(id);
            const auto known = far.find(next);
            if (known != far.end() && known->second <= length + 1e-9) continue;
            if (known != far.end()) open.erase({known->second, next});
            far[next] = length, via[next] = id, open.insert({length, next});
        }
    }
    for (const auto& [node, column] : columns)
        for (NodeId now = node; via.count(now) && far.at(now) > 0; now = other(m.elements().at(via.at(now)), now)) out.held[via.at(now)].push_back(column);
}
}

Bracing bracingOf(const StructuralModel& m) {
    Bracing out;
    Meetings at;
    const auto towards = [&](ElementId id, NodeId from) {
        const auto v = minus(m.point3d(other(m.elements().at(id), from)), m.point3d(from));
        const double l = std::max(norm(v), 1e-12);
        return Point3{v.x / l, v.y / l, v.z / l};
    };
    for (const auto& [p, q] : crossesOf(m, at)) {
        for (NodeId from : {p.a, p.b})
            for (NodeId to : {q.a, q.b}) {
                // O lado do quadro: barras em linha de uma ponta à outra.
                const Point3 side = minus(m.point3d(to), m.point3d(from)), slant = minus(m.point3d(from == p.a ? p.b : p.a), m.point3d(from));
                const double length = norm(side);
                if (length < 1e-6) continue;
                const Point3 along{side.x / length, side.y / length, side.z / length};
                std::vector<ElementId> path;
                NodeId now = from;
                for (double gone = 0; now != to && gone < length + 1e-6;) {
                    ElementId next = 0;
                    for (ElementId candidate : at.at(now))
                        if (!m.elements().at(candidate).steel.tie && dot(towards(candidate, now), along) > 0.9999) next = candidate;
                    if (!next) break;
                    path.push_back(next), now = other(m.elements().at(next), now), gone += m.length(next);
                }
                if (now != to) continue;
                for (ElementId bar : path) out[bar].push_back({{p.bars, q.bars}, std::abs(dot(slant, along)) / norm(slant)});
            }
    }
    if (!at.empty()) holdColumns(m, at, out);
    return out;
}

Point3 addedPull(const StructuralModel& m, NodeId node, const std::function<double(ElementId)>& axial) {
    Point3 out{};
    Meetings at;
    const auto all = crossesOf(m, at);
    if (all.empty()) return out;
    NodeId head = node;
    for (ElementId id : at[node])
        if (m.vertical(id) && m.length(id) <= 1.05 && m.point3d(other(m.elements().at(id), node)).z > m.point3d(node).z) head = other(m.elements().at(id), node);
    for (const auto& [p, q] : all) {
        double least = 0;
        for (const auto* d : {&p, &q})
            for (ElementId id : d->bars) least = std::min(least, axial(id));
        for (const auto* d : {&p, &q})
            for (const auto& [tip, far] : {std::pair{d->a, d->b}, std::pair{d->b, d->a}}) {
                if (tip != node && tip != head) continue;
                const Point3 way = minus(m.point3d(far), m.point3d(tip));
                const double l = norm(way);
                out.x += -least * way.x / l, out.y += -least * way.y / l;
            }
    }
    return out;
}

double addedPush(const Bracing& bracing, ElementId bar, const std::function<double(ElementId)>& axial) {
    double out = 0;
    if (const auto holds = bracing.held.find(bar); holds != bracing.held.end()) {
        for (ElementId column : holds->second) out += 0.01 * std::max(0.0, -axial(column));
        if (axial(bar) > 0) out = -out;
    }
    const auto found = bracing.find(bar);
    if (found == bracing.end()) return out;
    for (const auto& x : found->second) {
        double least = 0;  // a diagonal mais comprimida sai: a outra e o quadro levam a parte dela
        for (const auto& tie : x.ties)
            for (ElementId id : tie) least = std::min(least, axial(id));
        out += -least * x.share;
    }
    return out;
}
}
