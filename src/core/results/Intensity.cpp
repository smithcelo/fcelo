#include "core/results/Intensity.h"

#include "core/sections/Shapes.h"

#include <cmath>

namespace viga::solver {

Intensity::Intensity(const model::StructuralModel& m, Stressor what) : what_(what) {
    for (const auto& [id, e] : m.elements()) {
        Factor f;
        const auto found = m.sections().find(e.section);
        if (found == m.sections().end()) {
            stress_ = false;
            break;
        }
        const auto& s = found->second;
        const auto shape = s.shape == "custom" ? std::nullopt : sections::compute(s.shape, s.dimensions);
        if (what == Stressor::Axial || what == Stressor::Shear) {
            if (!(s.area > 0)) stress_ = false;
            f.a = f.b = 1 / s.area;
        } else if (!shape) {
            stress_ = false;  // sem as medidas não há distância até a borda
        } else if (what == Stressor::Moment) {
            for (const auto& [y, z] : sections::corners(s.shape, s.dimensions))
                f.corners.emplace_back(std::abs(y) / s.inertia, std::abs(z) / shape->inertiaWeak);
            f.round = f.corners.empty();
            f.a = std::max(shape->top, shape->bottom) / s.inertia;
            f.b = shape->width / 2 / shape->inertiaWeak;
        } else {
            f.a = f.b = shape->thickness / shape->torsion;
        }
        if (!stress_) break;
        factors_[id] = f;
    }
}

double Intensity::of(model::ElementId element, double a, double b) const {
    static const Factor kForce;
    const Factor* f = &kForce;
    if (stress_)
        if (const auto it = factors_.find(element); it != factors_.end()) f = &it->second;
    if (what_ == Stressor::Shear) return std::hypot(a, b) * f->a;
    if (what_ == Stressor::Moment && stress_) {
        if (f->round) return std::hypot(a, b) * f->a;
        double largest = 0;
        for (const auto& [y, z] : f->corners) largest = std::max(largest, std::abs(a) * y + std::abs(b) * z);
        return largest;
    }
    return std::abs(a) * f->a + std::abs(b) * f->b;
}

}
