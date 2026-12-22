#pragma once
#include "core/model/StructuralModel.h"
#include "visualization/Camera.h"

#include <cmath>
#include <optional>

namespace viga::view {
inline constexpr double kNodeRadiusPx = 8, kElementRadiusPx = 6;

inline std::optional<model::NodeId> nodeAt(const model::StructuralModel& m, const Camera& c, QPointF screen) {
    std::optional<model::NodeId> best;
    double bestDistance = kNodeRadiusPx;
    for (const auto& [id, n] : m.nodes()) {
        const QPointF d = c.toScreen({n.x, n.y}) - screen;
        const double distance = std::hypot(d.x(), d.y());
        if (distance <= bestDistance) { best = id; bestDistance = distance; }
    }
    return best;
}

inline std::optional<model::ElementId> elementAt(const model::StructuralModel& m, const Camera& c, QPointF screen) {
    for (const auto& [id, e] : m.elements()) {
        const QPointF a = c.toScreen({m.nodes().at(e.start).x, 0}), b = c.toScreen({m.nodes().at(e.end).x, 0});
        if (screen.x() >= a.x() && screen.x() <= b.x() && std::abs(screen.y() - a.y()) <= kElementRadiusPx)
            return id;
    }
    return std::nullopt;
}
}
