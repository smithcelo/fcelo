#include "core/concrete/Formulas.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace viga::concrete {
namespace {
constexpr double kLambda = 0.8, kAlphaC = 0.85, kMaxNeutral = 0.45;
constexpr double kSteelDensity = 7850;

double mpa(double pascal) { return pascal / 1e6; }
}

const std::vector<double>& barDiameters() {
    static const std::vector<double> all = {0.008, 0.010, 0.0125, 0.016, 0.020, 0.025, 0.032};
    return all;
}

const std::vector<double>& stirrupDiameters() {
    static const std::vector<double> all = {0.005, 0.0063, 0.008, 0.010, 0.0125};
    return all;
}

double barArea(double diameter) { return std::numbers::pi * diameter * diameter / 4; }
double barMass(double diameter) { return barArea(diameter) * kSteelDensity; }

double fcd(const Params& p) { return p.fck / p.gammaC; }
double fyd(const Params& p) { return p.fyk / p.gammaS; }
double fywd(const Params& p) { return std::min(p.fywk / p.gammaS, 435e6); }
double fctm(double fck) { return 0.3 * std::cbrt(mpa(fck) * mpa(fck)) * 1e6; }
double fctd(const Params& p) { return 0.7 * fctm(p.fck) / p.gammaC; }

double blockStress(const Params& p) {
    const double eta = p.fck > 40e6 ? std::cbrt(40e6 / p.fck) : 1.0;
    return kAlphaC * eta * fcd(p);
}

double minimumRatio(double fck) {
    // Tabela 17.3, CA-50, para concretos até C50.
    const double f = mpa(fck);
    if (f <= 30) return 0.00150;
    if (f <= 35) return 0.00164;
    if (f <= 40) return 0.00179;
    if (f <= 45) return 0.00194;
    return 0.00208;
}

double requiredSteel(const Params& p, double bw, double d, double md) {
    if (md <= 0) return 0;
    const double stress = blockStress(p);
    const double k = md / (bw * d * d * stress);
    if (k >= 0.5) return -1;
    const double y = d * (1 - std::sqrt(1 - 2 * k));
    if (y / kLambda > kMaxNeutral * d * (1 + 1e-9)) return -1;
    return stress * bw * y / fyd(p);
}

double neutralAxisRatio(const Params& p, double bw, double d, double area) {
    return area * fyd(p) / (blockStress(p) * bw * kLambda * d);
}

double resistingMoment(const Params& p, double bw, double d, double area) {
    if (area <= 0) return 0;
    const double stress = blockStress(p);
    const double y = std::min(area * fyd(p) / (stress * bw), kLambda * kMaxNeutral * d);
    return stress * bw * y * (d - y / 2);
}

double shearConcrete(const Params& p, double bw, double d) { return 0.6 * fctd(p) * bw * d; }

double shearCrushing(const Params& p, double bw, double d) {
    const double av2 = 1 - mpa(p.fck) / 250;
    return 0.27 * av2 * fcd(p) * bw * d;
}

double minimumStirrups(const Params& p, double bw) {
    return 0.2 * fctm(p.fck) / std::min(p.fywk, 500e6) * bw;
}

double requiredStirrups(const Params& p, double bw, double d, double vd) {
    const double calculated = std::max(vd - shearConcrete(p, bw, d), 0.0) / (0.9 * d * fywd(p));
    return std::max(calculated, minimumStirrups(p, bw));
}

double anchorageLength(const Params& p, double diameter, bool good) {
    // η1 = 2,25 (barra nervurada), η2 = 1,0 ou 0,7, η3 = 1,0 (até 32 mm).
    const double bond = 2.25 * (good ? 1.0 : 0.7) * fctd(p);
    return std::max(diameter / 4 * fyd(p) / bond, 25 * diameter);
}
}
