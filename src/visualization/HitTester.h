#pragma once
#include "core/model/StructuralModel.h"
#include "visualization/Camera.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace viga::view {
inline constexpr double kNodeRadiusPx = 8, kElementRadiusPx = 6;

inline std::optional<model::NodeId> nodeAt(const model::StructuralModel& m, const Camera& c, QPointF screen,
                                           double radius = kNodeRadiusPx) {
    std::optional<model::NodeId> best;
    double bestDistance = radius;
    for (const auto& [id, n] : m.nodes()) {
        const QPointF d = c.toScreen({n.x, n.y}) - screen;
        const double distance = std::hypot(d.x(), d.y());
        if (distance <= bestDistance) { best = id; bestDistance = distance; }
    }
    return best;
}

// Barra mais próxima do ponto da tela, se estiver dentro do raio.
inline std::optional<model::ElementId> elementAt(const model::StructuralModel& m, const Camera& c, QPointF screen,
                                                 double radius = kElementRadiusPx) {
    std::optional<model::ElementId> best;
    for (const auto& [id, e] : m.elements()) {
        const QPointF a = c.toScreen({m.nodes().at(e.start).x, m.nodes().at(e.start).y});
        const QPointF b = c.toScreen({m.nodes().at(e.end).x, m.nodes().at(e.end).y});
        const QPointF d = b - a, p = screen - a;
        const double squared = d.x() * d.x() + d.y() * d.y();
        const double share = squared > 0 ? std::clamp((p.x() * d.x() + p.y() * d.y()) / squared, 0.0, 1.0) : 0;
        const QPointF off = p - d * share;
        const double distance = std::hypot(off.x(), off.y());
        if (distance <= radius) { best = id; radius = distance; }
    }
    return best;
}
}
