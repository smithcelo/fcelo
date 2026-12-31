#pragma once
#include "core/model/StructuralModel.h"

#include <cmath>

// Eixos locais de uma barra que ainda não está no modelo, pela mesma regra de solver::localAxes.
namespace viga::model {
struct Axes {
    Point3 x, y, z;
};
inline double dot(Point3 a, Point3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Point3 cross(Point3 a, Point3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline Point3 scaled(Point3 a, double k) { return {a.x * k, a.y * k, a.z * k}; }
inline Point3 sum(Point3 a, Point3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Axes axesOf(Point3 a, Point3 b, double roll) {
    const Point3 d{b.x - a.x, b.y - a.y, b.z - a.z};
    const Point3 x = scaled(d, 1 / std::sqrt(dot(d, d)));
    const bool vertical = std::abs(d.x) <= kCoincidence && std::abs(d.y) <= kCoincidence;
    Point3 y = vertical ? Point3{x.z > 0 ? -1.0 : 1.0, 0, 0} : sum({0, 0, 1}, scaled(x, -x.z));
    y = scaled(y, 1 / std::sqrt(dot(y, y)));
    const Point3 z = cross(x, y);
    const double c = std::cos(roll), s = std::sin(roll);
    return {x, sum(scaled(y, c), scaled(z, s)), sum(scaled(z, c), scaled(y, -s))};
}
}
