#include "core/steel/Composite.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace viga::metal {
namespace {
// O perfil em lâminas, de cima para baixo: mesa, filete, alma, filete, mesa. Os filetes levam a área que falta
// para a tabelada, junto às mesas.
struct Layer {
    double top = 0, thick = 0, width = 0;
};
std::array<Layer, 5> layersOf(const Profile& p) {
    const double web = p.d - 2 * p.tf, corner = std::max(p.area - 2 * p.bf * p.tf - web * p.tw, 0.0) / 2;
    const double high = std::clamp((web - p.flat) / 2, 0.0, web / 4);
    const double fillet = high > 1e-6 ? high : 0, extra = fillet > 0 ? corner / fillet : 0;
    return {{{0, p.tf, p.bf}, {p.tf, fillet, p.tw + extra}, {p.tf + fillet, web - 2 * fillet, p.tw}, {p.d - p.tf - fillet, fillet, p.tw + extra}, {p.d - p.tf, p.tf, p.bf}}};
}
}

double CompositeSection::ec() const { return modulus > 0 ? modulus : 4760e6 * std::sqrt(fck / 1e6); }
double CompositeSection::full() const { return std::min(steelForce(), slabForce()); }

StudFactors studFactors(double deck, bool alongDeck, int rows) {
    if (!(deck > 0)) return {1, 1};
    if (alongDeck) return {0.85, 0.75};
    return {rows <= 1 ? 1.0 : rows == 2 ? 0.85 : 0.70, 0.60};
}

double studCapacity(double diameter, double strength, double fck, double ec, const StudFactors& k) {
    const double area = std::acos(-1.0) * diameter * diameter / 4;
    return std::min(0.5 * area * std::sqrt(fck * ec), k.group * k.place * area * strength) / kGammaStud;
}

CompositeMoment compositeMoment(const CompositeSection& s, double shear) {
    CompositeMoment out;
    const auto& p = s.p;
    const double slender = p.flat / p.tw, root = std::sqrt(kModulus / s.fy), fyd = s.fy / kGammaYield;
    if (slender > 5.70 * root) return out.error = "alma esbelta demais para viga mista", out;
    out.force = std::clamp(shear, 0.0, s.full());
    out.depth = s.width > 0 ? out.force / (0.85 * s.fcd() * s.width) : 0;
    if (slender > 3.76 * root) {
        // Alma semicompacta: tensões elásticas até o escoamento embaixo ou o esmagamento em cima.
        out.elastic = true;
        const double interaction = s.full() > 0 ? out.force / s.full() : 0;
        const auto t = transformed(s, false);
        const double concrete = t.top * s.fcd() * kModulus / s.ec();
        out.value = std::min(effectiveBottom(s, interaction, false) * fyd, std::max(concrete, p.wx * fyd));
        return out;
    }
    // Parte de cima do aço comprimida: o que falta para a tração embaixo equilibrar a laje.
    double left = (p.area * fyd - out.force) / 2;
    out.value = out.force * (p.d + s.hf + s.tc - out.depth / 2);  // momentos em torno da face de baixo do aço
    for (const auto& layer : layersOf(p)) {
        const double whole = layer.thick * layer.width * fyd;
        const double pressed = whole > 0 ? std::clamp(left / whole, 0.0, 1.0) * layer.thick : 0;
        left -= pressed * layer.width * fyd;
        out.value += pressed * layer.width * fyd * (p.d - layer.top - pressed / 2);
        out.value -= (layer.thick - pressed) * layer.width * fyd * (p.d - (layer.top + pressed + layer.thick) / 2 - layer.top / 2);
        if (pressed > 0) out.neutral = layer.top + pressed;
    }
    return out;
}

double minimumInteraction(double fy, double span) {
    return span > 25 ? 1 : std::clamp(1 - kModulus / (578 * fy) * (0.75 - 0.03 * span), 0.4, 1.0);
}

Transformed transformed(const CompositeSection& s, bool slow) {
    const auto& p = s.p;
    const double ratio = kModulus / s.ec() * (slow ? 3 : 1), b = s.width / ratio, base = p.d + s.hf, whole = base + s.tc;
    Transformed out;
    // Toda a laje comprimida; se a linha neutra cair nela, só a parte de cima conta.
    double y = (p.area * p.d / 2 + b * s.tc * (base + s.tc / 2)) / (p.area + b * s.tc), pressed = s.tc;
    if (y > base) {
        // b x²/2 = A (H − x − d/2)
        const double arm = whole - p.d / 2, x = (-p.area + std::sqrt(p.area * p.area + 2 * b * p.area * arm)) / b;
        pressed = std::min(x, s.tc), y = whole - pressed;
    }
    const double steel = y - p.d / 2, slab = whole - pressed / 2 - y;
    out.axis = y;
    out.inertia = p.ix + p.area * steel * steel + b * pressed * pressed * pressed / 12 + b * pressed * slab * slab;
    out.bottom = out.inertia / y, out.top = out.inertia / (whole - y);
    return out;
}

double effectiveInertia(const CompositeSection& s, double interaction, bool slow) {
    return s.p.ix + std::sqrt(std::clamp(interaction, 0.0, 1.0)) * (transformed(s, slow).inertia - s.p.ix);
}
double effectiveBottom(const CompositeSection& s, double interaction, bool slow) {
    return s.p.wx + std::sqrt(std::clamp(interaction, 0.0, 1.0)) * (transformed(s, slow).bottom - s.p.wx);
}

Sewing sewing(double force, double along, double thickness, double fck, double fyk) {
    Sewing out;
    if (!(along > 0)) return out;
    const double mpa = fck / 1e6, tension = 0.7 * (mpa <= 50 ? 0.3 * std::pow(mpa, 2.0 / 3) : 2.12 * std::log(1 + 0.11 * mpa)) * 1e6;
    out.demand = force / along;
    out.concrete = 0.6 * thickness * tension / kGammaConcrete;
    out.most = 0.2 * thickness * fck / kGammaConcrete;
    out.steel = std::max({(out.demand - out.concrete) / (fyk / kGammaRebar), 0.002 * thickness, 1.5e-4});
    return out;
}
}
