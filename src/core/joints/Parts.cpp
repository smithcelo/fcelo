#include "core/joints/Parts.h"

#include "core/steel/Strength.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace viga::joints {
namespace {
using metal::kGammaRupture;
using metal::kGammaYield;
using metal::kModulus;
}

const std::vector<BoltGrade>& boltGrades() {
    static const std::vector<BoltGrade> all{{"ASTM A325", 635e6, 825e6}, {"ASTM A307 (comum)", 0, 415e6}, {"ISO 8.8", 640e6, 800e6}, {"ASTM A490", 895e6, 1035e6}};
    return all;
}
const std::vector<BoltSize>& boltSizes() {
    static const std::vector<BoltSize> all{{"1/2\" (12,7 mm)", 0.0127}, {"5/8\" (15,9 mm)", 0.0159}, {"3/4\" (19,1 mm)", 0.0191}, {"7/8\" (22,2 mm)", 0.0222}, {"1\" (25,4 mm)", 0.0254},
                                           {"1 1/8\" (28,6 mm)", 0.0286}, {"1 1/4\" (31,8 mm)", 0.0318}, {"M12", 0.012}, {"M16", 0.016}, {"M20", 0.020}, {"M22", 0.022}, {"M24", 0.024}, {"M27", 0.027}, {"M30", 0.030}, {"M36", 0.036}};
    return all;
}
const std::vector<BoltSize>& anchorSizes() {
    static const std::vector<BoltSize> all{{"1/2\" (12,7 mm)", 0.0127}, {"5/8\" (15,9 mm)", 0.0159}, {"3/4\" (19,1 mm)", 0.0191}, {"7/8\" (22,2 mm)", 0.0222}, {"1\" (25,4 mm)", 0.0254}, {"1 1/8\" (28,6 mm)", 0.0286},
                                           {"1 1/4\" (31,8 mm)", 0.0318}, {"1 1/2\" (38,1 mm)", 0.0381}, {"1 3/4\" (44,5 mm)", 0.0445}, {"2\" (50,8 mm)", 0.0508}, {"2 1/2\" (63,5 mm)", 0.0635}};
    return all;
}
const std::vector<PlateSteel>& plateSteels() {
    static const std::vector<PlateSteel> all{{"ASTM A36", 250e6, 400e6}, {"ASTM A572 grau 50", 345e6, 450e6}};
    return all;
}
const std::vector<PlateSteel>& anchorSteels() {
    static const std::vector<PlateSteel> all{{"ASTM A36", 250e6, 400e6}, {"ASTM F1554 grau 55", 380e6, 517e6}, {"ASTM F1554 grau 105", 724e6, 862e6}};
    return all;
}
const std::vector<double>& plateSizes() {
    static const std::vector<double> all{0.0048, 0.0063, 0.008, 0.0095, 0.0125, 0.016, 0.019, 0.0222, 0.025, 0.0315, 0.0375, 0.0445, 0.050, 0.063, 0.075, 0.100};
    return all;
}
double boltMass(double d, double grip) {
    // Haste com o aperto, porca, duas arruelas e 1/4" para fora; cabeça e porca sextavadas de 1,5 d entre faces.
    const double hex = 0.866 * 2.25 * d * d;
    return 7850 * (area(d) * (grip + d + 0.006 + 0.008) + hex * 0.65 * d + (hex - area(d)) * d + 2 * std::numbers::pi / 4 * (4 - 1.1) * d * d * 0.004);
}

double area(double d) { return std::numbers::pi * d * d / 4; }

double minimumEdge(double d) {
    static constexpr double table[][2] = {{0.0127, 0.019}, {0.0159, 0.022}, {0.0191, 0.026}, {0.0222, 0.028}, {0.0254, 0.032}, {0.0286, 0.038}, {0.0318, 0.042}};
    for (const auto& [size, edge] : table)
        if (d <= size + 5e-4) return edge;
    return 1.25 * d + 0.0025;
}

namespace {
double strengthOf(const BoltGrade& g, double d) { return g.fu == 825e6 && d > 0.0256 ? 725e6 : g.fu; }
}
double thinBearing(double t, double fu, double d, double clear) {
    if (t > 0.00475 + 1e-9) return bearing(t, fu, d, clear);
    return std::max(0.0, std::min((0.183 * t * 1000 + 1.53) * d * t * fu / 1.55, t * clear * fu / 1.45));
}
double thinFillet(double t, double length, double fu, double leg, double fw) {
    if (!(length > 0)) return 0;
    const double ratio = length / t;
    double out = ratio < 25 ? t * length * fu * (1 - 0.01 * ratio) / 1.65 : 0.75 * t * length * fu / 2.00;
    if (t > 0.0025) out = std::min(out, 0.75 * 0.7 * leg * length * fw / 1.65);
    return out;
}
double thinRupture(double net, double ct, double fu) { return ct * net * fu / 1.65; }

double boltShear(const BoltGrade& g, double d) { return 0.4 * area(d) * strengthOf(g, d) / kGammaRupture; }
double boltTension(const BoltGrade& g, double d) { return 0.75 * area(d) * strengthOf(g, d) / kGammaRupture; }
double bearing(double t, double fu, double d, double clear) { return std::min(1.2 * std::max(clear, 0.0), 2.4 * d) * t * fu / kGammaRupture; }
double blockShear(double grossShear, double netShear, double netTension, double ct, double fy, double fu) {
    return (std::min(0.6 * fu * netShear, 0.6 * fy * grossShear) + ct * fu * netTension) / kGammaRupture;
}
double shearYield(double gross, double fy) { return 0.6 * gross * fy / kGammaYield; }
double shearRupture(double net, double fu) { return 0.6 * std::max(net, 0.0) * fu / kGammaRupture; }
double tensionYield(double gross, double fy) { return gross * fy / kGammaYield; }
double tensionRupture(double net, double fu) { return std::max(net, 0.0) * fu / kGammaRupture; }
double fillet(double leg, double fw) { return 0.6 * fw * leg / std::numbers::sqrt2 / kGammaRupture; }
double electrode(int kind) { return kind == 0 ? 415e6 : 485e6; }
double minimumLeg(double t) { return t <= 0.00635 + 1e-9 ? 0.003 : t <= 0.0125 + 1e-9 ? 0.005 : t <= 0.019 + 1e-9 ? 0.006 : 0.008; }
double maximumLeg(double t) { return t < 0.00635 ? t : t - 0.0015; }

Prying prying(double force, double bolt, double b, double a, double p, double d, double fu) {
    Prying out;
    a = std::min(a, 1.25 * b);
    out.a = a + d / 2, out.b = std::max(b - d / 2, 1e-4);
    out.delta = std::clamp(1 - hole(d) / p, 0.0, 1.0);
    if (!(force > 0)) return out;
    out.rigid = std::sqrt(4 * out.b * force * kGammaYield / (p * fu));
    out.beta = out.a / out.b * (bolt / force - 1);
    if (out.beta < 0) {
        out.bolt = false, out.needed = out.rigid;
        return out;
    }
    out.alpha = out.beta >= 1 || !(out.delta > 0) ? 1 : std::min(1.0, out.beta / (1 - out.beta) / out.delta);
    out.needed = out.rigid / std::sqrt(1 + out.delta * out.alpha);
    return out;
}
double Prying::extra(double force, double thickness) const {
    if (!(force > 0) || !(delta > 0) || !(rigid > 0)) return 0;
    // α que equilibra a chapa de espessura dada.
    const double ratio = rigid / thickness, own = std::clamp((ratio * ratio - 1) / delta, 0.0, 1.0);
    return force * b / a * delta * own / (1 + delta * own);
}

double groupForce(const std::vector<Spot>& bolts, double fx, double fy, double moment) {
    if (bolts.empty()) return 1e30;
    double x = 0, y = 0, polar = 0, most = 0;
    const double n = static_cast<double>(bolts.size());
    for (const auto& b : bolts) x += b.x / n, y += b.y / n;
    for (const auto& b : bolts) polar += (b.x - x) * (b.x - x) + (b.y - y) * (b.y - y);
    if (!(polar > 0) && std::abs(moment) > 0) return 1e30;
    // O sinal do momento que mais soma, em cada parafuso.
    for (const auto& b : bolts)
        for (double sign : {-1.0, 1.0}) {
            const double turn = polar > 0 ? sign * moment / polar : 0;
            most = std::max(most, std::hypot(fx / n - turn * (b.y - y), fy / n + turn * (b.x - x)));
        }
    return most;
}

double webYield(const Web& w, double length, bool end) { return 1.10 * ((end ? 2.5 : 5) * w.k + length) * w.fy * w.tw / kGammaYield; }
double webCrippling(const Web& w, double length, bool end) {
    const double slope = end && length / w.d > 0.2 ? (4 * length / w.d - 0.2) : 3 * length / w.d;
    return (end ? 0.33 : 0.66) * w.tw * w.tw / kGammaYield * (1 + slope * std::pow(w.tw / w.tf, 1.5)) * std::sqrt(kModulus * w.fy * w.tf / w.tw);
}
double webBuckling(const Web& w, bool end) { return (end ? 12 : 24) * w.tw * w.tw * w.tw * std::sqrt(kModulus * w.fy) / (kGammaYield * w.flat); }
}
