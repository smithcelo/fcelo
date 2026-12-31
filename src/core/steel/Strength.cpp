#include "core/steel/Strength.h"

#include "core/sections/Folded.h"
#include "core/sections/Shapes.h"
#include "core/steel/ColdFormed.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace viga::metal {
namespace {
constexpr double kPi = std::numbers::pi;
double square(double v) { return v * v; }
double cube(double v) { return v * v * v; }
double limitOf(double factor, double fy) { return factor * std::sqrt(kModulus / fy); }
// Coeficiente das mesas de perfis soldados.
double weldedFactor(const Profile& p) { return std::clamp(4 / std::sqrt(p.flat / p.tw), 0.35, 0.76); }

// Largura efetiva de um elemento comprimido (5.3.4.2 da edição de 2024): c1 e c2 da tabela dela.
double effectiveWidth(double b, double t, double limit, double c1, double c2, double chi, double fy) {
    const double ratio = b / t;
    if (ratio <= limit / std::sqrt(chi)) return b;
    const double elastic = square(c2 * limit / ratio) * fy, root = std::sqrt(elastic / (chi * fy));
    return std::min(b, b * (1 - c1 * root) * root);
}

double reduction(double slender) { return slender <= 1.5 ? std::pow(0.658, slender * slender) : 0.877 / (slender * slender); }
}

double Profile::rx() const { return std::sqrt(ix / area); }
double Profile::ry() const { return std::sqrt(iy / area); }

std::optional<Profile> profileOf(const model::Section& section) {
    const auto& v = section.dimensions;
    const auto shape = sections::compute(section.shape, v);
    if (!shape) return std::nullopt;
    Profile p;
    p.area = shape->area, p.ix = shape->inertia, p.iy = shape->inertiaWeak, p.j = shape->torsion;
    p.wx = p.ix / std::max(shape->top, shape->bottom);
    const auto& id = section.shape;
    if (id == "i" || id == "h" || id == "w") {
        const double R = id == "w" ? v[4] : 0;
        p.family = Family::I, p.welded = id != "w";
        p.d = v[0], p.bf = v[1], p.tw = v[2], p.tf = v[3], p.flat = p.d - 2 * p.tf - 2 * R;
        const double web = p.d - 2 * p.tf, corner = (1 - kPi / 4) * R * R;
        const double centre = R > 0 ? (cube(R) / 2 - kPi * R * R / 4 * (R - 4 * R / (3 * kPi))) / corner : 0;
        p.cw = p.iy * square(p.d - p.tf) / 4;
        p.wy = p.iy / (p.bf / 2);
        p.zx = p.bf * p.tf * (p.d - p.tf) + p.tw * web * web / 4 + 4 * corner * (web / 2 - centre);
        p.zy = p.tf * p.bf * p.bf / 2 + web * p.tw * p.tw / 4 + 4 * corner * (p.tw / 2 + centre);
        return p;
    }
    if (id == "u") {
        p.family = Family::Channel;
        p.d = v[0], p.bf = v[1], p.tw = v[2], p.tf = v[3], p.flat = p.d - 2 * p.tf;
        const double web = p.d - 2 * p.tf, centre = (p.tf * p.bf * p.bf + web * p.tw * p.tw / 2) / p.area;
        p.wy = p.iy / std::max(centre, p.bf - centre);
        p.zx = p.bf * p.tf * (p.d - p.tf) + p.tw * web * web / 4;
        // Eixo plástico vertical: metade da área de cada lado.
        const double half = p.area / 2, inWeb = p.d * p.tw;
        const double at = inWeb >= half ? half / p.d : p.tw + (half - inWeb) / (2 * p.tf);
        const auto spread = [at](double from, double to) { return (to - at) * std::abs(to - at) / 2 - (from - at) * std::abs(from - at) / 2; };  // ∫|x − at|
        p.zy = p.d * spread(0, p.tw) + 2 * p.tf * spread(p.tw, p.bf);
        // Centro de cisalhamento e empenamento pela linha média.
        const double b = p.bf - p.tw / 2, h = p.d - p.tf, e = 3 * b * b * p.tf / (6 * b * p.tf + h * p.tw);
        p.x0 = e + centre - p.tw / 2;
        p.cw = p.tf * cube(b) * h * h / 12 * (3 * b * p.tf + 2 * h * p.tw) / (6 * b * p.tf + h * p.tw);
        return p;
    }
    if (sections::isFolded(id)) {
        const sections::Folded f = sections::foldedOf(id, v);
        const auto q = sections::propertiesOf(f);
        p.family = Family::Folded, p.welded = false;
        p.d = f.h, p.bf = f.b, p.lip = f.lip, p.tw = p.tf = f.t, p.flat = f.h - 2 * (f.t + f.radius());
        p.cw = q.cw, p.x0 = q.shear, p.skew = q.skew;
        p.wyWeb = q.wyWeb, p.wyLip = q.wyLip, p.wy = std::min(q.wyWeb, q.wyLip);
        p.hat = f.hat, p.tube = f.tube;
        if (f.hat) p.d = f.b, p.bf = f.h, p.flat = f.b - 2 * (f.t + f.radius()), p.wx = p.ix / std::max(shape->top, shape->bottom), p.wy = q.wx;
        p.zed = f.zed, p.ixy = q.ixy, p.imin = q.least, p.wxFree = q.wxFree;
        p.zx = p.wx, p.zy = p.wy;  // a plastificação não é aproveitada na chapa fina
        return p;
    }
    if (id == "l") {
        p.family = Family::Angle;
        p.d = v[0], p.bf = v[1], p.tw = p.tf = v[2], p.flat = p.d;
        const double t = p.tw, h = p.d, b = p.bf, cx = (h * t * t / 2 + t * (b * b - t * t) / 2) / p.area, cy = (t * h * h / 2 + (b - t) * t * t / 2) / p.area;
        // Produto de inércia: dois retângulos.
        const double product = t * h * (t / 2 - cx) * (h / 2 - cy) + (b - t) * t * ((b + t) / 2 - cx) * (t / 2 - cy);
        p.imin = (p.ix + p.iy) / 2 - std::hypot((p.ix - p.iy) / 2, product);
        p.wy = p.iy / std::max(cx, b - cx);
        p.zx = 1.5 * p.wx, p.zy = 1.5 * p.wy;
        return p;
    }
    if (id == "rectangular_tube") {
        p.family = Family::Box;
        p.bf = v[0], p.d = v[1], p.tw = p.tf = v[2], p.flat = p.d - 3 * v[2];
        const double t = v[2];
        p.wy = p.iy / (p.bf / 2);
        p.zx = (p.bf * p.d * p.d - (p.bf - 2 * t) * square(p.d - 2 * t)) / 4;
        p.zy = (p.d * p.bf * p.bf - (p.d - 2 * t) * square(p.bf - 2 * t)) / 4;
        return p;
    }
    if (id == "circular_tube") {
        p.family = Family::Pipe;
        p.d = p.bf = v[0], p.tw = p.tf = v[1], p.flat = p.d;
        p.wy = p.wx;
        p.zx = p.zy = (cube(p.d) - cube(p.d - 2 * p.tw)) / 6;
        return p;
    }
    return std::nullopt;
}

Steel steelOf(double fy) {
    // A36, A572 grau 50 e A992, e os que ficam entre eles.
    if (std::abs(fy - 250e6) < 3e6) return {fy, 400e6};
    if (std::abs(fy - 300e6) < 3e6) return {fy, 400e6};
    if (std::abs(fy - 345e6) < 6e6) return {fy, 450e6};
    return {fy, 1.18 * fy};
}

Capacity tension(const Profile& p, const Steel& s, double net) {
    Capacity out;
    const double yield = p.area * s.fy / kGammaYield, rupture = net * p.area * s.fu / kGammaRupture;
    out.value = std::min(yield, rupture);
    out.mode = yield <= rupture ? "escoamento da seção bruta" : "ruptura da seção líquida";
    out.steps = {{"Escoamento da seção bruta (N)", yield}, {"Ruptura da seção líquida (N)", rupture}};
    return out;
}

Capacity compression(const Profile& p, const Steel& s, double lx, double ly, double lz, bool oneLeg) {
    if (p.family == Family::Folded) return cold::compression(p, s, lx, ly, lz);
    Capacity out;
    const auto euler = [](double inertia, double length) { return length > 1e-6 ? kPi * kPi * kModulus * inertia / (length * length) : 1e30; };
    double critical = 0;
    if (p.family == Family::Angle) {
        double inertia = p.imin, length = std::max(lx, ly);
        if (oneLeg) {
            // Presa por uma aba nas duas pontas: comprimento equivalente que já traz a excentricidade.
            inertia = std::min(p.ix, p.iy);
            const double r = std::sqrt(inertia / p.area), ratio = length / r;
            length = ratio <= 80 ? 72 * r + 0.75 * length : 32 * r + 1.25 * length;
        }
        critical = euler(inertia, length), out.mode = "flambagem por flexão";
        out.steps.emplace_back("Comprimento de flambagem (m)", length);
    } else {
        const double nex = euler(p.ix, lx), ney = euler(p.iy, ly), polar = (p.ix + p.iy) / p.area + p.x0 * p.x0;
        critical = std::min(nex, ney), out.mode = nex < ney ? "flambagem em torno de x" : "flambagem em torno de y";
        if (p.family == Family::I || p.family == Family::Channel) {
            const double nez = (euler(p.cw, lz) + kShearModulus * p.j) / polar;
            if (p.family == Family::I) {
                if (nez < critical) critical = nez, out.mode = "flambagem por torção";
            } else {
                // No U, a flexão em torno de x vem junto com a torção.
                const double h = 1 - p.x0 * p.x0 / polar, sum = nex + nez, both = sum / (2 * h) * (1 - std::sqrt(std::max(0.0, 1 - 4 * nex * nez * h / (sum * sum))));
                if (nex < 1e29 && both < critical) critical = both, out.mode = "flambagem por flexo-torção";
                if (nex >= 1e29 && nez < critical) critical = nez, out.mode = "flambagem por torção";
            }
            out.steps.emplace_back("Força crítica de torção Nez (N)", nez);
        }
        if (nex < 1e29) out.steps.emplace_back("Força crítica Nex (N)", nex);
        if (ney < 1e29) out.steps.emplace_back("Força crítica Ney (N)", ney);
    }
    const double slender = std::sqrt(p.area * s.fy / critical), chi = reduction(slender);
    // Flambagem local: o que sobra de cada elemento.
    double effective = p.area;
    switch (p.family) {
    case Family::I: {
        const double flange = p.welded ? limitOf(0.64 * std::sqrt(weldedFactor(p)), s.fy) : limitOf(0.56, s.fy), half = p.bf / 2;
        effective -= 4 * (half - effectiveWidth(half, p.tf, flange, 0.22, 1.49, chi, s.fy)) * p.tf;
        effective -= (p.flat - effectiveWidth(p.flat, p.tw, limitOf(1.49, s.fy), 0.18, 1.31, chi, s.fy)) * p.tw;
        break;
    }
    case Family::Channel:
        effective -= 2 * (p.bf - effectiveWidth(p.bf, p.tf, limitOf(0.56, s.fy), 0.22, 1.49, chi, s.fy)) * p.tf;
        effective -= (p.flat - effectiveWidth(p.flat, p.tw, limitOf(1.49, s.fy), 0.18, 1.31, chi, s.fy)) * p.tw;
        break;
    case Family::Angle:
        for (double leg : {p.d, p.bf}) effective -= (leg - effectiveWidth(leg, p.tw, limitOf(0.45, s.fy), 0.22, 1.49, chi, s.fy)) * p.tw;
        break;
    case Family::Box:
        for (double side : {p.d - 3 * p.tw, p.bf - 3 * p.tw}) effective -= 2 * (side - effectiveWidth(side, p.tw, limitOf(1.40, s.fy), 0.20, 1.38, chi, s.fy)) * p.tw;
        break;
    case Family::Pipe: {
        const double ratio = p.d / p.tw;
        if (ratio > 0.45 * kModulus / s.fy) out.error = "Tubo fino demais: D/t passa de 0,45 E/fy.";
        else if (ratio > 0.11 * kModulus / s.fy) effective *= 0.038 * kModulus / (ratio * s.fy) + 2.0 / 3;
        break;
    }
    case Family::Folded: break;  // já tratada
    }
    out.steps.emplace_back("Esbeltez reduzida λ0", slender), out.steps.emplace_back("Fator χ", chi);
    out.steps.emplace_back("Área efetiva (m²)", effective);
    if (effective < 0.999 * p.area) out.mode += ", com flambagem local";
    out.value = chi * effective * s.fy / kGammaYield;
    return out;
}

double momentFactor(double most, double a, double b, double c) {
    if (!(most > 0)) return 1;
    return std::max(1.0, 12.5 * most / (2.5 * most + 3 * a + 4 * b + 3 * c));
}

namespace {
struct Limits {
    double slender = 0, compact = 0, elastic = 0;  // λ, λp e λr
    double yield = 0;                              // Mr
    double critical = 0;                           // Mcr na esbeltez dada
};
// Entre λp e λr, reta de Mpl a Mr.
double interpolated(double plastic, const Limits& l) {
    if (l.slender <= l.compact) return plastic;
    if (l.slender <= l.elastic) return plastic - (plastic - l.yield) * (l.slender - l.compact) / (l.elastic - l.compact);
    return std::min(l.critical, l.yield);
}
}

Capacity bendingStrong(const Profile& p, const Steel& s, double lb, double cb) {
    if (p.family == Family::Folded) return cold::bendingStrong(p, s, lb, cb);
    Capacity out;
    const double plastic = p.zx * s.fy, residual = 0.7 * s.fy;
    double least = plastic;
    out.mode = "plastificação";
    const auto take = [&](double value, const char* mode) {
        out.steps.emplace_back(std::string("Momento, ") + mode + " (N·m)", value);
        if (value < least - 1e-9 * plastic) least = value, out.mode = mode;
    };
    out.steps.emplace_back("Momento de plastificação (N·m)", plastic);
    switch (p.family) {
    case Family::I:
    case Family::Channel: {
        // Tombamento: na edição de 2024 o Cb só entra no trecho elástico, e com ele em λr.
        Limits lateral;
        lateral.slender = lb / p.ry(), lateral.compact = limitOf(1.76, s.fy), lateral.yield = residual * p.wx;
        const double beta = lateral.yield / (kModulus * p.j) / cb;
        lateral.elastic = 1.38 * std::sqrt(p.iy * p.j) / (p.ry() * p.j * beta) * std::sqrt(1 + std::sqrt(1 + 27 * p.cw * beta * beta / p.iy));
        if (lb > 1e-6) lateral.critical = cb * kPi * kPi * kModulus * p.iy / (lb * lb) * std::sqrt(p.cw / p.iy * (1 + 0.039 * p.j * lb * lb / p.cw));
        out.steps.emplace_back("Comprimento destravado Lb (m)", lb), out.steps.emplace_back("Cb", cb);
        out.steps.emplace_back("Lp (m)", lateral.compact * p.ry()), out.steps.emplace_back("Lr (m)", lateral.elastic * p.ry());
        take(interpolated(plastic, lateral), "tombamento lateral (FLT)");
        Limits flange;
        const bool welded = p.family == Family::I && p.welded;
        flange.slender = (p.family == Family::I ? p.bf / 2 : p.bf) / p.tf, flange.compact = limitOf(0.38, s.fy), flange.yield = residual * p.wx;
        const double kc = welded ? weldedFactor(p) : 1;
        flange.elastic = welded ? 0.95 * std::sqrt(kModulus * kc / residual) : 0.83 * std::sqrt(kModulus / residual);
        flange.critical = (welded ? 0.90 * kc : 0.69) * kModulus * p.wx / square(flange.slender);
        take(interpolated(plastic, flange), "flambagem da mesa (FLM)");
        const double web = p.flat / p.tw, webCompact = limitOf(3.76, s.fy), webElastic = limitOf(5.70, s.fy);
        if (web > webElastic) out.error = "Alma esbelta demais (h/tw = " + std::to_string(static_cast<int>(web)) + "): viga de alma esbelta não é verificada. Use alma mais grossa.";
        take(interpolated(plastic, {web, webCompact, webElastic, s.fy * p.wx, s.fy * p.wx}), "flambagem da alma (FLA)");
        break;
    }
    case Family::Box: {
        Limits lateral;
        const double root = std::sqrt(p.j * p.area);
        lateral.slender = lb / p.ry(), lateral.compact = 0.13 * kModulus / plastic * root, lateral.yield = residual * p.wx;
        lateral.elastic = std::max(lateral.compact * 1.001, 2.00 * kModulus / lateral.yield * root * cb);
        if (lb > 1e-6) lateral.critical = 2.00 * kModulus * cb * root / lateral.slender;
        if (p.d > p.bf + 1e-9) take(interpolated(plastic, lateral), "tombamento lateral (FLT)");
        const double wall = (p.bf - 3 * p.tw) / p.tw, web = (p.d - 3 * p.tw) / p.tw;
        if (wall > limitOf(1.40, s.fy) || web > limitOf(5.70, s.fy)) out.error = "Paredes esbeltas demais para a flexão do tubo. Use parede mais grossa.";
        take(interpolated(plastic, {wall, limitOf(1.12, s.fy), limitOf(1.40, s.fy), s.fy * p.wx, s.fy * p.wx}), "flambagem da mesa (FLM)");
        take(interpolated(plastic, {web, limitOf(2.42, s.fy), limitOf(5.70, s.fy), s.fy * p.wx, s.fy * p.wx}), "flambagem da alma (FLA)");
        break;
    }
    case Family::Pipe: {
        const double ratio = p.d / p.tw, e = kModulus / s.fy;
        if (ratio > 0.45 * e) out.error = "Tubo fino demais: D/t passa de 0,45 E/fy.";
        if (ratio > 0.07 * e) take(ratio <= 0.31 * e ? (0.021 * kModulus / ratio + s.fy) * p.wx : 0.33 * kModulus / ratio * p.wx, "flambagem da parede");
        break;
    }
    case Family::Angle: {
        // Em torno do eixo paralelo à aba, sem travamento: 0,8 do escoamento e o tombamento da cantoneira.
        const double yield = 0.8 * s.fy * p.wx, leg = std::max(p.d, p.bf);
        double value = yield;
        if (lb > 1e-6) {
            const double elastic = 0.46 * kModulus * square(leg) * square(p.tw) * cb / lb;
            value = elastic < yield ? (0.92 - 0.17 * elastic / yield) * elastic : std::min(1.5, 1.92 - 1.17 * std::sqrt(yield / elastic)) * yield;
        }
        least = std::min(yield, value), out.mode = value < yield ? "tombamento lateral (FLT)" : "escoamento";
        if (leg / p.tw > limitOf(0.91, s.fy)) out.error = "Aba esbelta demais para a flexão da cantoneira.";
        break;
    }
    case Family::Folded: break;  // já tratada
    }
    if (const double cap = 1.5 * p.wx * s.fy; least > cap) least = cap, out.mode = "limite de 1,5 W fy";
    out.value = least / kGammaYield;
    return out;
}

Capacity bendingWeak(const Profile& p, const Steel& s, double lb) {
    if (p.family == Family::Folded) return cold::bendingWeak(p, s, lb);
    Capacity out;
    const double plastic = p.zy * s.fy;
    double least = plastic;
    out.mode = "plastificação";
    out.steps.emplace_back("Momento de plastificação (N·m)", plastic);
    if (p.family == Family::I || p.family == Family::Channel) {
        const double ratio = (p.family == Family::I ? p.bf / 2 : p.bf) / p.tf, residual = 0.7 * s.fy;
        const double value = interpolated(plastic, {ratio, limitOf(0.38, s.fy), 0.83 * std::sqrt(kModulus / residual), residual * p.wy, 0.69 * kModulus * p.wy / square(ratio)});
        if (value < least) least = value, out.mode = "flambagem da mesa (FLM)";
    } else if (p.family == Family::Box || p.family == Family::Pipe) {
        // O tubo virado: a parede da altura passa a ser a mesa.
        Profile turned = p;
        std::swap(turned.d, turned.bf), std::swap(turned.ix, turned.iy), std::swap(turned.wx, turned.wy), std::swap(turned.zx, turned.zy);
        return bendingStrong(turned, s, 0, 1);
    } else if (p.family == Family::Angle) {
        Profile turned = p;
        std::swap(turned.d, turned.bf), std::swap(turned.ix, turned.iy), std::swap(turned.wx, turned.wy), std::swap(turned.zx, turned.zy);
        return bendingStrong(turned, s, 0, 1);
    }
    if (const double cap = 1.5 * p.wy * s.fy; least > cap) least = cap, out.mode = "limite de 1,5 W fy";
    out.value = least / kGammaYield;
    return out;
}

namespace {
Capacity sheared(double area, double slender, double kv, double fy) {
    Capacity out;
    const double full = 0.60 * area * fy, compact = 1.10 * std::sqrt(kv * kModulus / fy), elastic = 1.37 * std::sqrt(kv * kModulus / fy);
    const double share = slender <= compact ? 1 : slender <= elastic ? compact / slender : 1.24 * square(compact / slender);
    out.mode = share < 1 ? "flambagem por cisalhamento" : "escoamento por cisalhamento";
    out.steps = {{"Força de plastificação (N)", full}, {"Esbeltez da alma", slender}};
    out.value = share * full / kGammaYield;
    return out;
}
}

Capacity shearStrong(const Profile& p, const Steel& s) {
    switch (p.family) {
    case Family::Box: return sheared(2 * (p.d - 3 * p.tw) * p.tw, (p.d - 3 * p.tw) / p.tw, 5.0, s.fy);
    case Family::Pipe: return sheared(0.5 * p.area, 0, 5.0, s.fy);
    case Family::Angle: return sheared(p.d * p.tw, p.d / p.tw, 1.2, s.fy);
    case Family::Folded: return cold::shearWeb(p, s);
    default: return sheared(p.d * p.tw, p.flat / p.tw, 5.34, s.fy);  // 5,0 na edição de 2008
    }
}

Capacity shearWeak(const Profile& p, const Steel& s) {
    switch (p.family) {
    case Family::Box: return sheared(2 * (p.bf - 3 * p.tw) * p.tw, (p.bf - 3 * p.tw) / p.tw, 5.0, s.fy);
    case Family::Pipe: return shearStrong(p, s);
    case Family::Angle: return sheared(p.bf * p.tw, p.bf / p.tw, 1.2, s.fy);
    case Family::Folded: return cold::shearFlanges(p, s);
    default: return sheared(2 * p.bf * p.tf, (p.family == Family::I ? p.bf / 2 : p.bf) / p.tf, 1.2, s.fy);
    }
}

double interaction(double n, double nr, double mx, double mrx, double my, double mry) {
    const double axial = nr > 0 ? n / nr : 0, bent = (mrx > 0 ? mx / mrx : 0) + (mry > 0 ? my / mry : 0);
    return axial >= 0.2 ? axial + 8.0 / 9 * bent : axial / 2 + bent;
}
}
