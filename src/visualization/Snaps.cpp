#include "visualization/Snaps.h"

#include "core/model/Axes.h"

#include <algorithm>
#include <cmath>

namespace viga::view {
namespace {
using model::Point3;
double apart(QPointF a, QPointF b) { return std::hypot(a.x() - b.x(), a.y() - b.y()); }
double toSegment(QPointF p, QPointF a, QPointF b) {
    const QPointF d = b - a;
    const double squared = QPointF::dotProduct(d, d);
    const double t = squared > 0 ? std::clamp(QPointF::dotProduct(p - a, d) / squared, 0.0, 1.0) : 0;
    return apart(p, a + d * t);
}
Point3 minus(Point3 a, Point3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
double length(Point3 v) { return std::sqrt(model::dot(v, v)); }
// Sem resto de arredondamento: nanômetro inteiro.
Point3 neat(Point3 p) {
    const auto round = [](double v) { return std::round(v * 1e9) / 1e9 + 0.0; };
    return {round(p.x), round(p.y), round(p.z)};
}
}

std::optional<BarSnap> snapOnBars(const model::StructuralModel& m, const SnapView& view, QPointF cursor, double radius,
                                  const SnapChoice& choice, const std::optional<Point3>& from) {
    if (!choice.has(Snap::Middle) && !choice.has(Snap::Crossing) && !choice.has(Snap::Perpendicular)) return {};
    std::optional<BarSnap> best;
    double closest = radius;
    const auto offer = [&](Snap kind, Point3 at, int bar, int other = 0) {
        at = neat(at);
        const double d = apart(view.screen(at), cursor);
        // Empate: a interseção diz mais que o meio, e o meio mais que a perpendicular.
        const double score = d + (kind == Snap::Crossing ? 0 : kind == Snap::Middle ? 0.5 : 1);
        if (d > radius || score >= closest || (view.accepts && !view.accepts(at))) return;
        closest = score, best = BarSnap{kind, at, bar, other};
    };
    std::vector<int> near;
    for (const auto& [id, e] : m.elements()) {
        if (view.bar && !view.bar(id)) continue;
        const Point3 a = m.point3d(e.start), b = m.point3d(e.end);
        if (toSegment(cursor, view.screen(a), view.screen(b)) > radius) continue;
        near.push_back(id);
        if (choice.has(Snap::Middle)) offer(Snap::Middle, {(a.x + b.x) / 2, (a.y + b.y) / 2, (a.z + b.z) / 2}, id);
        if (choice.has(Snap::Perpendicular) && from) {
            const Point3 d = minus(b, a);
            const double squared = model::dot(d, d), t = squared > 0 ? model::dot(minus(*from, a), d) / squared : 0;
            const Point3 foot = model::sum(a, model::scaled(d, t));
            // Só o interior da barra, e só se ela não passa pelo próprio ponto de partida.
            if (t > 1e-9 && t < 1 - 1e-9 && length(minus(foot, *from)) > 1e-6) offer(Snap::Perpendicular, foot, id);
        }
    }
    if (!choice.has(Snap::Crossing) || near.size() > 60) return best;
    for (std::size_t i = 0; i < near.size(); ++i)
        for (std::size_t j = i + 1; j < near.size(); ++j) {
            const auto &r = m.elements().at(near[i]), &s = m.elements().at(near[j]);
            const Point3 p = m.point3d(r.start), q = m.point3d(s.start), u = minus(m.point3d(r.end), p), v = minus(m.point3d(s.end), q);
            const Point3 n = model::cross(u, v), w = minus(q, p);
            const double area = model::dot(n, n);
            if (area <= 1e-12 * model::dot(u, u) * model::dot(v, v)) continue;  // paralelas
            // Cruzam-se de verdade, e não só na tela: a distância entre as retas é zero.
            if (std::abs(model::dot(w, n)) > model::kCoincidence * std::sqrt(area)) continue;
            const double t = model::dot(model::cross(w, v), n) / area, k = model::dot(model::cross(w, u), n) / area;
            const double endT = model::kCoincidence / length(u), endK = model::kCoincidence / length(v);
            if (t <= endT || t >= 1 - endT || k <= endK || k >= 1 - endK) continue;
            offer(Snap::Crossing, model::sum(p, model::scaled(u, t)), near[i], near[j]);
        }
    return best;
}

Alignment aligned(const model::StructuralModel& m, const SnapView& view, Point3 at, std::array<double, 3> limit,
                  const std::optional<Point3>& from) {
    Alignment out;
    out.point = at;
    const double here[3] = {at.x, at.y, at.z};
    std::array<double, 3> gap = limit, far{1e18, 1e18, 1e18};
    const auto offer = [&](Point3 p) {
        const double there[3] = {p.x, p.y, p.z};
        const double distance = length(minus(p, at));
        for (int i = 0; i < 3; ++i) {
            const double off = std::abs(there[i] - here[i]);
            // Entre os que dão a mesma coordenada, o nó mais próximo.
            if (off > limit[i] || off > gap[i] + 1e-9 || (off > gap[i] - 1e-9 && distance >= far[i])) continue;
            gap[i] = off, far[i] = distance, out.with[i] = p;
        }
    };
    for (const auto& [id, n] : m.nodes())
        if (!view.node || view.node(id)) offer(m.point3d(id));
    if (from) offer(*from);
    if (out.with[0]) out.point.x = out.with[0]->x;
    if (out.with[1]) out.point.y = out.with[1]->y;
    if (out.with[2]) out.point.z = out.with[2]->z;
    return out;
}
}
