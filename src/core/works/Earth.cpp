#include "core/works/Earth.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace viga::works {
namespace {
double rad(double degrees) { return degrees * std::numbers::pi / 180; }
double sq(double v) { return v * v; }
}

double rankineActive(double phi, double slope) {
    const double b = std::cos(rad(slope)), root = std::sqrt(std::max(0.0, sq(b) - sq(std::cos(rad(phi)))));
    return b * (b - root) / (b + root);
}
double coulombActive(double phi, double slope, double friction) {
    const double f = rad(phi), b = rad(slope), d = rad(friction);
    const double root = std::sqrt(std::max(0.0, std::sin(f + d) * std::sin(f - b) / (std::cos(d) * std::cos(b))));
    return sq(std::cos(f)) / (std::cos(d) * sq(1 + root));
}
double rankinePassive(double phi) { return sq(std::tan(rad(45 + phi / 2))); }
double atRest(double phi, double slope) { return (1 - std::sin(rad(phi))) * (1 + std::sin(rad(slope))); }

Push pushOf(const model::RetainingWall& w) {
    if (w.pressure == 1) return {coulombActive(w.friction, w.slope, w.wallFriction), w.wallFriction};
    if (w.pressure == 2) return {atRest(w.friction, w.slope), w.slope};
    return {rankineActive(w.friction, w.slope), w.slope};
}

std::vector<Depth> pressures(const model::RetainingWall& w, double depth, double water) {
    const Push push = pushOf(w);
    const double k = push.coefficient * std::cos(rad(push.tilt));
    // Bell: a coesão alivia 2c√K. No repouso ela não é contada.
    const double relief = w.pressure == 2 ? 0 : 2 * w.cohesion * std::sqrt(push.coefficient) * std::cos(rad(push.tilt));
    const double dry = std::max(0.0, depth - water);
    const auto vertical = [&](double z) { return w.soil * std::min(z, dry) + (w.saturated - kWater) * std::max(0.0, z - dry); };
    std::vector<double> stops{0, dry, depth};
    // Onde a pressão passa de zero, com e sem a sobrecarga.
    for (double q : {0.0, w.surcharge}) {
        for (const auto& [a, b] : {std::pair{0.0, dry}, std::pair{dry, depth}}) {
            const double pa = k * (q + vertical(a)) - relief, pb = k * (q + vertical(b)) - relief;
            if (pa < 0 && pb > 0) stops.push_back(a + (b - a) * pa / (pa - pb));
        }
    }
    std::sort(stops.begin(), stops.end());
    std::vector<Depth> out;
    for (double z : stops) {
        if (!out.empty() && z - out.back().z < 1e-9) continue;
        Depth d;
        d.z = z;
        d.earth = std::max(0.0, k * vertical(z) - relief);
        d.surcharge = std::max(0.0, k * (w.surcharge + vertical(z)) - relief) - d.earth;
        d.water = kWater * std::max(0.0, z - dry);
        out.push_back(d);
    }
    return out;
}

Thrust thrust(const std::vector<Depth>& diagram, double z, Share share) {
    const auto value = [&](const Depth& d) {
        return share == Share::Earth ? d.earth : share == Share::Surcharge ? d.surcharge : share == Share::Water ? d.water : d.total();
    };
    Thrust out;
    for (std::size_t i = 1; i < diagram.size(); ++i) {
        const Depth &a = diagram[i - 1], &b = diagram[i];
        if (a.z >= z - 1e-12) break;
        const double end = std::min(b.z, z), length = end - a.z;
        const double p0 = value(a), p1 = p0 + (value(b) - p0) * length / (b.z - a.z);
        // Trapézio: um retângulo e um triângulo.
        const double box = p0 * length, wedge = (p1 - p0) * length / 2;
        out.force += box + wedge;
        out.moment += box * (z - a.z - length / 2) + wedge * (z - a.z - length * 2 / 3);
    }
    return out;
}
}
