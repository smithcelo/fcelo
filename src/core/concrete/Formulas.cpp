#include "core/concrete/Formulas.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace viga::concrete {
namespace {
constexpr double kLambda = 0.8, kAlphaC = 0.85, kMaxNeutral = 0.45;
constexpr double kSteelDensity = 7850, kSteelModulus = 210e9, kCrushing = 0.0035;

double mpa(double pascal) { return pascal / 1e6; }
}

std::string paramError(const Params& p) {
    if (!(p.camber >= 0 && p.camber <= 0.2)) return "A contraflecha deve ficar entre 0 e 20 cm.";
    if (!(p.crackLimit >= 0 && p.crackLimit <= 0.001)) return "O limite de fissura deve ficar entre 0 e 1 mm.";
    if (!(p.fck >= 20e6 && p.fck <= kMaxFck)) return "O fck deve estar entre 20 e 50 MPa.";
    if (!(p.fyk >= 250e6 && p.fyk <= 600e6) || !(p.fywk >= 250e6 && p.fywk <= 600e6))
        return "O fyk do aço deve estar entre 250 e 600 MPa.";
    if (!(p.cover >= 0.015 && p.cover <= 0.1)) return "O cobrimento deve estar entre 1,5 e 10 cm.";
    if (!(p.gammaF >= 1) || !(p.gammaC >= 1) || !(p.gammaS >= 1) || !(p.gammaF <= 3) || !(p.gammaC <= 3) ||
        !(p.gammaS <= 3))
        return "Os coeficientes de segurança devem estar entre 1 e 3.";
    if (!(p.vibrator >= 0 && p.vibrator <= 0.1)) return "A agulha do vibrador deve ter até 100 mm (0 = não verificar).";
    if (!(p.drop >= -2 && p.drop <= 2)) return "O topo da viga deve ficar a no máximo 2 m do piso.";
    if (!(p.aggregate >= 0.005 && p.aggregate <= 0.05)) return "Diâmetro do agregado inválido.";
    return {};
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

namespace {
bool flanged(double bw, const Flange& f) { return f.bf > bw * (1 + 1e-9) && f.hf > 0; }

// Altura do bloco comprimido que equilibra a área de aço, sem limite.
double blockDepth(const Params& p, double bw, double area, const Flange& flange) {
    const double stress = blockStress(p), force = area * fyd(p);
    if (!flanged(bw, flange)) return force / (stress * bw);
    if (force <= stress * flange.bf * flange.hf) return force / (stress * flange.bf);
    return (force - stress * (flange.bf - bw) * flange.hf) / (stress * bw);
}

double blockMoment(const Params& p, double bw, double d, double y, const Flange& flange) {
    const double stress = blockStress(p);
    if (!flanged(bw, flange)) return stress * bw * y * (d - y / 2);
    if (y <= flange.hf) return stress * flange.bf * y * (d - y / 2);
    return stress * (flange.bf - bw) * flange.hf * (d - flange.hf / 2) + stress * bw * y * (d - y / 2);
}
}

double requiredSteel(const Params& p, double bw, double d, double md, Flange flange) {
    if (md <= 0) return 0;
    const double stress = blockStress(p), limit = kLambda * kMaxNeutral * d;
    double width = flanged(bw, flange) ? flange.bf : bw;
    double web = md, extra = 0;  // momento da alma e área comprimida das abas
    double k = web / (width * d * d * stress);
    double y = k < 0.5 ? d * (1 - std::sqrt(1 - 2 * k)) : d;
    if (flanged(bw, flange) && y > flange.hf) {
        // A linha neutra passa da mesa: abas com hf inteira, o resto na alma.
        extra = (flange.bf - bw) * flange.hf;
        web = md - stress * extra * (d - flange.hf / 2);
        width = bw;
        k = web / (width * d * d * stress);
        if (k >= 0.5) return -1;
        y = d * (1 - std::sqrt(1 - 2 * k));
    } else if (k >= 0.5) {
        return -1;
    }
    if (y > limit * (1 + 1e-9)) return -1;
    return stress * (width * y + extra) / fyd(p);
}

double neutralAxisRatio(const Params& p, double bw, double d, double area, Flange flange) {
    return blockDepth(p, bw, area, flange) / (kLambda * d);
}

double resistingMoment(const Params& p, double bw, double d, double area, Flange flange) {
    if (area <= 0) return 0;
    const double y = std::min(blockDepth(p, bw, area, flange), kLambda * kMaxNeutral * d);
    return blockMoment(p, bw, d, y, flange);
}

double compressedStress(const Params& p, double x, double dc) {
    if (x <= dc) return 0;
    return std::min(fyd(p), kSteelModulus * kCrushing * (x - dc) / x);
}

DoubleSteel requiredDouble(const Params& p, double bw, double d, double dc, double md, Flange flange) {
    if (const double single = requiredSteel(p, bw, d, md, flange); single >= 0) return {single, 0};
    const double x = kMaxNeutral * d, y = kLambda * x, stress = blockStress(p);
    const double most = blockMoment(p, bw, d, y, flange);
    // Resultante do concreto no limite.
    const double force = !flanged(bw, flange) ? stress * bw * y
                         : y <= flange.hf     ? stress * flange.bf * y
                                              : stress * ((flange.bf - bw) * flange.hf + bw * y);
    const double pressed = compressedStress(p, x, dc);
    if (!(pressed > 0) || d - dc < 0.05) return {-1, 0};  // baixa demais para um binário de aço
    const double extra = (md - most) / (d - dc);
    return {(force + extra) / fyd(p), extra / pressed};
}

double resistingDouble(const Params& p, double bw, double d, double area, double dc, double compressed,
                       Flange flange) {
    if (area <= 0) return 0;
    const double single = resistingMoment(p, bw, d, area, flange);
    if (compressed <= 0 || dc >= d) return single;
    const double stress = blockStress(p), limit = kMaxNeutral * d;
    const auto concrete = [&](double x) {
        const double y = kLambda * x;
        if (!flanged(bw, flange)) return stress * bw * y;
        return y <= flange.hf ? stress * flange.bf * y : stress * ((flange.bf - bw) * flange.hf + bw * y);
    };
    const auto pushed = [&](double x) { return concrete(x) + compressed * compressedStress(p, x, dc); };
    double x = limit;
    if (const double pull = area * fyd(p); pushed(limit) > pull) {
        double lo = 0, hi = limit;
        for (int i = 0; i < 60; ++i) {
            x = (lo + hi) / 2;
            (pushed(x) < pull ? lo : hi) = x;
        }
    }
    return std::max(single, blockMoment(p, bw, d, kLambda * x, flange) +
                                compressed * compressedStress(p, x, dc) * (d - dc));
}

Tube torsionTube(double bw, double h, double c1) {
    Tube tube;
    const double wall = bw * h / (2 * (bw + h));  // A/u
    if (wall >= 2 * c1) {
        tube.he = wall;
        tube.width = bw - wall;
        tube.height = h - wall;
    } else {
        // A/u menor que 2c1: parede A/u e linha média nos eixos das barras de canto.
        tube.he = std::min(wall, bw - 2 * c1);
        tube.width = bw - 2 * c1;
        tube.height = h - 2 * c1;
    }
    tube.area = tube.width * tube.height;
    return tube;
}

double torsionCrushing(const Params& p, const Tube& tube) {
    return 0.50 * (1 - mpa(p.fck) / 250) * fcd(p) * tube.area * tube.he;
}

double torsionRatioMinimum(const Params& p) { return 0.2 * fctm(p.fck) / std::min(p.fywk, 500e6); }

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
