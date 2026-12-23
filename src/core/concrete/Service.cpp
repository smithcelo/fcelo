#include "core/concrete/Service.h"

#include <algorithm>
#include <cmath>

namespace viga::concrete {

CrackedSection crackedSection(double bw, Flange flange, double d, double steel, double d2, double steel2,
                              double alphaE) {
    const double bf = std::max(flange.bf, bw), hf = flange.bf > bw ? flange.hf : 0;
    const double tension = alphaE * steel, compression = std::max(alphaE - 1, 0.0) * steel2;
    // Momento estático em relação à linha neutra: cresce sempre com x.
    const auto balance = [&](double x) {
        const double top = std::min(x, hf);
        return bw * x * x / 2 + (bf - bw) * top * (x - top / 2) + (x > d2 ? compression * (x - d2) : 0.0) -
               tension * (d - x);
    };
    double low = 0, high = d;
    for (int i = 0; i < 80; ++i) {
        const double middle = (low + high) / 2;
        (balance(middle) < 0 ? low : high) = middle;
    }
    CrackedSection out;
    const double x = out.x = (low + high) / 2, top = std::min(x, hf);
    out.inertia = bw * x * x * x / 3 +
                  (bf - bw) * (top * top * top / 12 + top * (x - top / 2) * (x - top / 2)) +
                  (x > d2 ? compression * (x - d2) * (x - d2) : 0.0) + tension * (d - x) * (d - x);
    return out;
}

double equivalentInertia(double gross, double cracked, double ma, double mr) {
    if (!(ma > mr)) return gross;
    const double part = std::pow(mr / ma, 3);
    return std::min(gross, part * gross + (1 - part) * cracked);
}

double crackWidth(double diameter, double stress, double ratio, double fctm) {
    if (!(stress > 0)) return 0;
    const double base = diameter / (12.5 * 2.25) * stress / kSteelModulus;  // η1 = 2,25: barra nervurada
    return std::min(base * 3 * stress / fctm, ratio > 0 ? base * (4 / ratio + 45) : HUGE_VAL);
}
}
