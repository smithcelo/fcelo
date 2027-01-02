#include "core/foundations/FootingDesign.h"

#include <algorithm>
#include <cmath>
#include <functional>

namespace viga::foundations {
using model::NodeId;

std::vector<std::array<NodeId, 2>> groundSpans(const model::StructuralModel& m, const std::vector<NodeId>& nodes) {
    std::vector<NodeId> places;
    for (const auto& [node, support] : m.supports())
        if (checkNode(m, node).empty()) places.push_back(node);
    const auto chosen = [&](NodeId node) { return nodes.empty() || std::find(nodes.begin(), nodes.end(), node) != nodes.end(); };
    // Trechos já ocupados por uma viga, inclusive a de equilíbrio e a de rigidez.
    const auto taken = [&](const model::Point3& a, const model::Point3& b) {
        const model::Point3 middle{(a.x + b.x) / 2, (a.y + b.y) / 2, a.z};
        const auto between = [&](const model::Point3& p, const model::Point3& q) {
            const double length = std::hypot(q.x - p.x, q.y - p.y);
            if (std::abs(p.z - a.z) > 1e-4 || std::abs(q.z - a.z) > 1e-4 || length < 1e-6) return false;
            const double t = ((middle.x - p.x) * (q.x - p.x) + (middle.y - p.y) * (q.y - p.y)) / (length * length);
            const double off = std::abs((middle.x - p.x) * (q.y - p.y) - (middle.y - p.y) * (q.x - p.x)) / length;
            return t > 0 && t < 1 && off < 0.02;
        };
        for (const auto& [id, e] : m.elements())
            if (between(m.point3d(e.start), m.point3d(e.end))) return true;
        for (const auto& [id, f] : m.footings())
            if (f.elastic()) {
                // Entre pilares da mesma sapata corrida ou do mesmo radier não há o que ligar.
                std::vector<NodeId> own{f.node};
                own.insert(own.end(), f.others.begin(), f.others.end());
                const auto held = [&](const model::Point3& p) {
                    return std::any_of(own.begin(), own.end(), [&](NodeId n) {
                        const auto q = m.nodes().count(n) ? m.point3d(n) : model::Point3{1e9, 0, 0};
                        return std::hypot(q.x - p.x, q.y - p.y) < 0.02 && std::abs(q.z - p.z) < 1e-4;
                    });
                };
                if (held(a) && held(b)) return true;
            } else if (f.partner && m.nodes().count(f.partner) && m.nodes().count(f.node) && between(m.point3d(f.node), m.point3d(f.partner)))
                return true;
        return false;
    };
    std::vector<std::array<NodeId, 2>> out;
    for (NodeId from : places)
        for (const bool alongX : {true, false}) {
            const auto a = m.point3d(from);
            NodeId next = 0;
            double nearest = 1e300;
            for (NodeId to : places) {
                const auto b = m.point3d(to);
                const double ahead = alongX ? b.x - a.x : b.y - a.y, aside = alongX ? b.y - a.y : b.x - a.x;
                if (to == from || std::abs(b.z - a.z) > 1e-4 || std::abs(aside) > 0.011 || ahead < 0.05 || ahead > nearest) continue;
                nearest = ahead, next = to;
            }
            if (next && chosen(from) && chosen(next) && !taken(a, m.point3d(next))) out.push_back({from, next});
        }
    return out;
}

void shareSliding(const model::StructuralModel& m, std::map<int, FootingDesign>& designs) {
    // Conjuntos ligados por barras na cota das fundações ou por uma viga entre dois pilares.
    std::map<NodeId, NodeId> parent;
    const std::function<NodeId(NodeId)> root = [&](NodeId n) {
        const auto found = parent.find(n);
        return found == parent.end() || found->second == n ? n : root(found->second);
    };
    for (const auto& [id, e] : m.elements())
        if (m.level(id)) parent[root(e.start)] = root(e.end);
    for (const auto& [id, f] : m.footings()) {
        if (f.partner) parent[root(f.node)] = root(f.partner);
        for (NodeId other : f.others) parent[root(f.node)] = root(other);
    }
    std::map<NodeId, std::vector<int>> groups;
    for (const auto& [id, d] : designs)
        if (d.errors.empty() && m.footings().at(id).friction > 0 && d.kind != model::FootingKind::PileCap) groups[root(d.node)].push_back(id);
    for (const auto& [key, ids] : groups) {
        if (ids.size() < 2) continue;
        const std::size_t cases = designs.at(ids.front()).sliders.size();
        double least = 1e300;
        bool same = cases > 0;
        for (int id : ids) same = same && designs.at(id).sliders.size() == cases;
        if (!same) continue;
        for (std::size_t i = 0; i < cases; ++i) {
            double held = 0, x = 0, y = 0;
            for (int id : ids) {
                const auto& s = designs.at(id).sliders[i];
                held += m.footings().at(id).friction * std::max(s[0], 0.0), x += s[1], y += s[2];
            }
            if (std::hypot(x, y) > 1) least = std::min(least, held / std::hypot(x, y));
        }
        // O que cada sapata não segura sozinha passa pelas vigas que chegam a ela.
        std::map<int, double> passed;
        for (int id : ids)
            for (const auto& s : designs.at(id).sliders) passed[id] = std::max(passed[id], std::hypot(s[1], s[2]) - m.footings().at(id).friction * std::max(s[0], 0.0) / 1.5);
        std::string names;
        for (int id : ids) names += (names.empty() ? "" : ", ") + nameOf(m.footings().at(id));
        for (int id : ids) {
            auto& d = designs.at(id);
            std::erase(d.failures, d.slidingFailure);
            d.slidingFailure.clear();
            d.sliding = least < 1e299 ? least : 0;
            d.notes.push_back("Deslizamento verificado em conjunto (" + names + "): há vigas ligando as fundações.");
            if (passed.at(id) > 1e3) {
                const double force = passed.at(id) / 1e3, steel = 1.4 * passed.at(id) / (500e6 / 1.15) * 1e4;
                const auto one = [](double v) {
                    auto text = std::to_string(std::ceil(v * 10 - 1e-6) / 10);
                    text = text.substr(0, text.find('.') + 2);
                    std::replace(text.begin(), text.end(), '.', ',');
                    return text;
                };
                d.notes.push_back("Para isso, as vigas que chegam aqui levam até " + one(force) + " kN de tração ou de compressão, que o detalhamento delas não inclui: some " + one(steel) + " cm² de CA-50 à armadura corrida da viga, de ponta a ponta.");
            }
            if (d.sliding > 0 && d.sliding < 1.5 - 1e-6) {
                d.slidingFailure = "As fundações ligadas (" + names + ") têm segurança ao deslizamento de " +
                                   std::to_string(static_cast<int>(d.sliding * 100) / 100.0).substr(0, 4) + ", menor que 1,5.";
                std::replace(d.slidingFailure.begin(), d.slidingFailure.end(), '.', ',');
                d.slidingFailure.back() = '.';
                d.failures.push_back(d.slidingFailure);
            }
        }
    }
}
}
