#pragma once
#include <cmath>

namespace viga::view {
struct SnapGrid {
    bool enabled = true;
    double spacing = 1.0;  // metros
    double apply(double x) const {
        if (!enabled || spacing <= 0) return x;
        const double snapped = std::round(x / spacing) * spacing;
        return snapped == 0 ? 0.0 : snapped;
    }
};
}
