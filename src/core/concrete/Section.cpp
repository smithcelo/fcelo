#include "core/concrete/Section.h"

#include "core/concrete/Formulas.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace viga::concrete {
namespace {
constexpr double kUltimate = 0.0035, kPlateau = 0.002, kTension = 0.010;  // εcu, εc2 e εsu (até C50)
constexpr double kBlock = 0.8;                                            // y = 0,8 x
constexpr double kEs = 210e9;
using Point = std::array<double, 2>;

// Área e momentos estáticos (∫z dA, ∫y dA).
struct Area {
    double a = 0, z = 0, y = 0;
};
Area areaOf(const std::vector<Point>& polygon) {
    Area out;
    for (std::size_t i = 0; i < polygon.size(); ++i) {
        const Point& p = polygon[i];
        const Point& q = polygon[(i + 1) % polygon.size()];
        const double cross = p[0] * q[1] - q[0] * p[1];
        out.a += cross / 2;
        out.z += (p[0] + q[0]) * cross / 6;
        out.y += (p[1] + q[1]) * cross / 6;
    }
    if (out.a < 0) out.a = -out.a, out.z = -out.z, out.y = -out.y;
    return out;
}

// Área e momentos da parte do contorno com n·p >= level, sem montar o polígono:
// a conta roda milhares de vezes por pilar.
Area clippedArea(const std::vector<Point>& outline, double nz, double ny, double level) {
    Area out;
    Point first{}, last{};
    bool any = false;
    const auto edge = [&out](const Point& p, const Point& q) {
        const double cross = p[0] * q[1] - q[0] * p[1];
        out.a += cross / 2;
        out.z += (p[0] + q[0]) * cross / 6;
        out.y += (p[1] + q[1]) * cross / 6;
    };
    const auto push = [&](const Point& p) {
        if (any) edge(last, p);
        else first = p, any = true;
        last = p;
    };
    const std::size_t count = outline.size();
    for (std::size_t i = 0; i < count; ++i) {
        const Point& a = outline[i];
        const Point& b = outline[i + 1 == count ? 0 : i + 1];
        const double fa = nz * a[0] + ny * a[1] - level, fb = nz * b[0] + ny * b[1] - level;
        if (fa >= 0) push(a);
        if ((fa >= 0) != (fb >= 0)) {
            const double t = fa / (fa - fb);
            push({a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t});
        }
    }
    if (any) edge(last, first);
    if (out.a < 0) out.a = -out.a, out.z = -out.z, out.y = -out.y;
    return out;
}

struct Extent {
    double top = 0, bottom = 0, deepest = 0;  // maior e menor n·p; barra mais tracionada
};
Extent extentOf(const Section2d& s, double nz, double ny) {
    Extent out{-1e30, 1e30, 0};
    for (const auto& p : s.outline) {
        const double t = nz * p[0] + ny * p[1];
        out.top = std::max(out.top, t), out.bottom = std::min(out.bottom, t);
    }
    for (const auto& bar : s.bars) out.deepest = std::max(out.deepest, out.top - (nz * bar.z + ny * bar.y));
    if (!(out.deepest > 0)) out.deepest = out.top - out.bottom;
    return out;
}

double steelStress(const Params& p, double strain) { return std::clamp(kEs * strain, -fyd(p), fyd(p)); }
}

Section2d rectangleSection(double b, double h) {
    Section2d s;
    s.outline = {{-b / 2, -h / 2}, {b / 2, -h / 2}, {b / 2, h / 2}, {-b / 2, h / 2}};
    return s;
}

namespace {
// O que só depende do ângulo, calculado uma vez para toda a busca da linha neutra.
struct Direction {
    double nz = 0, ny = 1;
    Extent e;
};
Direction directionOf(const Section2d& section, double angle) {
    Direction out{std::sin(angle), std::cos(angle), {}};
    out.e = extentOf(section, out.nz, out.ny);
    return out;
}

Resultant resultantIn(const Params& p, const Section2d& section, const Direction& way, double depth) {
    const double nz = way.nz, ny = way.ny;
    const Extent& e = way.e;
    const double height = e.top - e.bottom, d = e.deepest, x = std::max(depth, 1e-9);
    // Deformação (compressão +) à distância "from" da borda mais comprimida.
    const double balanced = kUltimate / (kUltimate + kTension) * d;
    const auto strain = [&](double from) {
        if (x <= balanced) return kTension * (x - from) / (d - x);
        if (x <= height) return kUltimate * (x - from) / x;
        const double pivot = (1 - kPlateau / kUltimate) * height;
        return kPlateau * (x - from) / (x - pivot);
    };
    // Largura que diminui em direção à borda comprimida: 0,9 da tensão.
    const bool tilted = std::abs(nz * ny) > 0.01;
    const double stress = blockStress(p) * (tilted ? 0.9 : 1.0);
    const double block = std::min(kBlock * x, height);
    const Area concrete = clippedArea(section.outline, nz, ny, e.top - block);
    Resultant out{stress * concrete.a, stress * concrete.y, stress * concrete.z};
    for (const auto& bar : section.bars) {
        const double from = e.top - (nz * bar.z + ny * bar.y);
        double sigma = steelStress(p, strain(from));
        if (from < block) sigma -= stress;  // o concreto que a barra ocupa
        const double force = bar.area * sigma;
        out.n += force, out.mz += force * bar.y, out.my += force * bar.z;
    }
    return out;
}
}

Resultant resultant(const Params& p, const Section2d& section, double angle, double depth) {
    return resultantIn(p, section, directionOf(section, angle), depth);
}

std::array<double, 2> axialLimits(const Params& p, const Section2d& section) {
    double area = 0;
    for (const auto& bar : section.bars) area += bar.area;
    const double concrete = areaOf(section.outline).a;
    return {blockStress(p) * (concrete - area) + area * steelStress(p, kPlateau), -area * fyd(p)};
}

namespace {
// Profundidade da linha neutra que dá a normal pedida (N cresce com x).
double depthFor(const Params& p, const Section2d& section, const Direction& way, double n) {
    const Extent& e = way.e;
    const double height = e.top - e.bottom;
    // x = altura · s / (1 − s). Falsa posição com a correção de Illinois, que
    // converge em poucos passos; se ela emperrar, cai na bissecção.
    const auto excess = [&](double s) { return resultantIn(p, section, way, height * s / (1 - s)).n - n; };
    double low = 0, high = 1 - 1e-12, fLow = excess(low), fHigh = excess(high);
    if (fLow >= 0) return 0;
    if (fHigh <= 0) return height * high / (1 - high);
    const double enough = 1e-9 * (std::abs(fLow) + std::abs(fHigh));
    int side = 0;
    double s = 0.5;
    for (int i = 0; i < 80 && high - low > 1e-13; ++i) {
        s = i % 8 == 7 ? (low + high) / 2 : (low * fHigh - high * fLow) / (fHigh - fLow);
        if (!(s > low && s < high)) s = (low + high) / 2;
        const double f = excess(s);
        if (std::abs(f) <= enough) break;
        if (f < 0) {
            low = s, fLow = f;
            if (side == -1) fHigh /= 2;
            side = -1;
        } else {
            high = s, fHigh = f;
            if (side == 1) fLow /= 2;
            side = 1;
        }
    }
    return height * s / (1 - s);
}
}

std::vector<std::array<double, 2>> interaction(const Params& p, const Section2d& section, double n, int points) {
    const auto limit = axialLimits(p, section);
    if (n >= limit[0] || n <= limit[1]) return {};
    std::vector<std::array<double, 2>> out;
    out.reserve(static_cast<std::size_t>(points));
    for (int i = 0; i < points; ++i) {
        const Direction way = directionOf(section, 2 * std::numbers::pi * i / points);
        const Resultant r = resultantIn(p, section, way, depthFor(p, section, way, n));
        out.push_back({r.mz, r.my});
    }
    return out;
}

double capacityRatio(const Params& p, const Section2d& section, double n, double mz, double my, int points) {
    return contourRatio(interaction(p, section, n, points), mz, my);
}

std::vector<std::array<double, 2>> InteractionTable::at(double n) const {
    if (levels_.empty() || n < levels_.front() - 1e-6 || n > levels_.back() + 1e-6) return {};
    std::size_t i = 1;
    while (i + 1 < levels_.size() && n > levels_[i]) ++i;
    if (levels_.size() == 1) return contours_[0];
    const auto &a = contours_[i - 1], &b = contours_[i];
    if (a.empty() || b.empty()) return {};
    const double t = std::clamp((n - levels_[i - 1]) / (levels_[i] - levels_[i - 1]), 0.0, 1.0);
    std::vector<std::array<double, 2>> out(a.size());
    for (std::size_t k = 0; k < a.size(); ++k)
        out[k] = {a[k][0] + (b[k][0] - a[k][0]) * t, a[k][1] + (b[k][1] - a[k][1]) * t};
    return out;
}

InteractionTable::InteractionTable(const Params& p, const Section2d& section, double least, double most, int points) {
    const auto limit = axialLimits(p, section);
    const double range = limit[0] - limit[1];
    // Um nível a cada 2,5% da faixa de normais; um só se não há variação.
    const int steps = most - least < 1 ? 0 : std::max(1, static_cast<int>(std::ceil((most - least) / (0.025 * range))));
    for (int i = 0; i <= steps; ++i) {
        const double n = steps ? least + (most - least) * i / steps : least;
        levels_.push_back(n);
        contours_.push_back(interaction(p, section, n, points));
    }
}

double contourRatio(const std::vector<std::array<double, 2>>& contour, double mz, double my) {
    const double demand = std::hypot(mz, my);
    if (contour.empty()) return kBeyond;
    const double uz = demand > 1 ? mz / demand : 1, uy = demand > 1 ? my / demand : 0;
    // Cruzamentos da semirreta do momento atuante com o contorno.
    double nearest = 1e30, farthest = -1;
    for (std::size_t i = 0; i < contour.size(); ++i) {
        const Point a = contour[i], b = contour[(i + 1) % contour.size()];
        const double dz = b[0] - a[0], dy = b[1] - a[1];
        const double det = uz * -dy + uy * dz;
        if (std::abs(det) < 1e-12) continue;
        const double r = (a[0] * -dy + a[1] * dz) / det, t = (uz * a[1] - uy * a[0]) / det;
        if (t < -1e-9 || t > 1 + 1e-9 || r < 0) continue;
        nearest = std::min(nearest, r), farthest = std::max(farthest, r);
    }
    if (farthest < 0) return kBeyond;
    // A origem fora do contorno (normal alta e armadura assimétrica) exige um
    // momento mínimo: abaixo dele também não há equilíbrio.
    int crossings = 0;
    for (std::size_t i = 0; i < contour.size(); ++i) {
        const Point a = contour[i], b = contour[(i + 1) % contour.size()];
        if ((a[1] > 0) != (b[1] > 0) && a[0] + (b[0] - a[0]) * (-a[1]) / (b[1] - a[1]) > 0) ++crossings;
    }
    if (crossings % 2 == 0 && demand < nearest) return kBeyond;
    return std::min(demand / farthest, kBeyond);
}

double symmetricRatio(const Params& p, const Section2d& section, double n, double mz, double my) {
    const auto limit = axialLimits(p, section);
    if (n >= limit[0] || n <= limit[1]) return kBeyond;
    mz = std::abs(mz), my = std::abs(my);
    const double demand = std::hypot(mz, my);
    if (demand < 1) return std::max(n / limit[0], n / limit[1]);
    const double wanted = std::atan2(my, mz);
    const auto at = [&](double angle) {
        const Direction way = directionOf(section, angle);
        return resultantIn(p, section, way, depthFor(p, section, way, n));
    };
    Resultant r;
    constexpr double quarter = std::numbers::pi / 2;
    if (my < 1e-6 * demand) {
        r = at(0);
    } else if (mz < 1e-6 * demand) {
        r = at(quarter);
    } else {
        // A direção do momento resistente gira junto com o lado comprimido.
        double low = 0, high = quarter;
        for (int i = 0; i < 24; ++i) {
            const double middle = (low + high) / 2;
            r = at(middle);
            (std::atan2(std::max(r.my, 0.0), std::max(r.mz, 0.0)) < wanted ? low : high) = middle;
        }
    }
    const double resisted = std::hypot(r.mz, r.my);
    return resisted > 0 ? std::min(demand / resisted, kBeyond) : kBeyond;
}
}
