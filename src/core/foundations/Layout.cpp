#include "core/foundations/Parts.h"
#include "core/solver/Spatial.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace viga::foundations {
namespace {
using namespace parts;
using model::Footing;
using model::FootingKind;

using Points = std::vector<std::array<double, 2>>;

Points box(double x0, double y0, double x1, double y1) { return {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}; }

double areaOf(const Points& p) {
    double out = 0;
    for (std::size_t i = 0; i < p.size(); ++i) {
        const auto &a = p[i], &b = p[(i + 1) % p.size()];
        out += (a[0] * b[1] - b[0] * a[1]) / 2;
    }
    return std::abs(out);
}

Points pilesOf(const Footing& f) {
    const double e = f.pileSpacing;
    Points out;
    switch (f.piles) {
    case 1: out = {{0, 0}}; break;
    case 2: out = {{-e / 2, 0}, {e / 2, 0}}; break;
    case 3: {
        const double low = e * std::sqrt(3.0) / 6;
        out = {{-e / 2, -low}, {e / 2, -low}, {0, 2 * low}};
        break;
    }
    case 4: out = {{-e / 2, -e / 2}, {e / 2, -e / 2}, {e / 2, e / 2}, {-e / 2, e / 2}}; break;
    default: {
        const double k = e / std::numbers::sqrt2;  // da central a cada uma das outras: e
        out = {{-k, -k}, {k, -k}, {k, k}, {-k, k}, {0, 0}};
    }
    }
    if (f.turned)
        for (auto& p : out) p = {-p[1], p[0]};
    return out;
}

// Triângulo com os cantos cortados, a "reach" do eixo das estacas.
Points hexagon(const Points& piles, double reach) {
    Points out;
    const auto meet = [&](std::array<double, 2> n1, double c1, std::array<double, 2> n2, double c2) {
        const double det = n1[0] * n2[1] - n1[1] * n2[0];
        out.push_back({(c1 * n2[1] - c2 * n1[1]) / det, (n1[0] * c2 - n2[0] * c1) / det});
    };
    const auto side = [&](std::size_t i) {
        const auto &a = piles[i], &b = piles[(i + 1) % 3];
        const double length = std::hypot(b[0] - a[0], b[1] - a[1]);
        const std::array<double, 2> n{(b[1] - a[1]) / length, -(b[0] - a[0]) / length};
        return std::pair{n, n[0] * a[0] + n[1] * a[1] + reach};
    };
    for (std::size_t i = 0; i < 3; ++i) {
        const double r = std::hypot(piles[i][0], piles[i][1]);
        const std::array<double, 2> u{piles[i][0] / r, piles[i][1] / r};
        const auto [n0, c0] = side((i + 2) % 3);
        const auto [n1, c1] = side(i);
        meet(n0, c0, u, r + reach);
        meet(u, r + reach, n1, c1);
    }
    return out;
}
}

Taper taperOf(const Footing& f, double ap, double bp) {
    Taper out{f.h, f.a, f.b, f.a * f.b * f.h, false};
    if (!f.sloped || f.kind != FootingKind::Isolated) return out;
    constexpr double kSeat = 0.05;
    const double topA = std::min(f.a, ap + 2 * kSeat), topB = std::min(f.b, bp + 2 * kSeat);
    const double run = std::min(f.a - topA, f.b - topB) / 2;
    if (run < 0.05) return out;
    const double edge = upTo(std::max({0.15, f.h / 3, 2 * f.cover + 8 * 0.010, f.h - run * std::tan(std::numbers::pi / 6)}));
    if (edge > f.h - 0.05 + 1e-6) return out;
    out.sloped = true, out.edge = edge, out.topA = topA, out.topB = topB;
    // Prismatoide: áreas de baixo, do meio e de cima da parte inclinada.
    out.volume = f.a * f.b * edge + (f.h - edge) / 6 * (f.a * f.b + (f.a + topA) * (f.b + topB) + topA * topB);
    return out;
}

Layout layoutOf(const model::StructuralModel& m, const Footing& f) {
    Layout out;
    Column column;
    out.error = columnAt(m, f.node, column);
    out.column = column.id, out.ap = column.ap, out.bp = column.bp;
    out.height = out.edge = f.h;
    if (f.kind == FootingKind::PileCap) {
        out.piles = pilesOf(f);
        const double reach = f.pileDiameter / 2 + f.pileMargin;
        if (f.piles == 3) {
            out.outline = hexagon(out.piles, reach);
        } else {
            double x = 0, y = 0;
            for (const auto& p : out.piles) x = std::max(x, std::abs(p[0])), y = std::max(y, std::abs(p[1]));
            out.outline = box(-x - reach, -y - reach, x + reach, y + reach);
        }
        out.area = areaOf(out.outline), out.volume = out.area * f.h;
        return out;
    }
    if (f.elastic()) {
        const auto origin = m.nodes().count(f.node) ? m.point3d(f.node) : model::Point3{};
        std::vector<model::NodeId> nodes{f.node};
        nodes.insert(nodes.end(), f.others.begin(), f.others.end());
        bool lineX = true, lineY = true;
        for (model::NodeId node : nodes) {
            Column own;
            if (!out.error.empty()) break;
            if (const auto why = columnAt(m, node, own); !why.empty()) {
                out.error = "No pilar do nó N" + std::to_string(node) + ": " + why;
                break;
            }
            const auto at = m.point3d(node);
            if (std::abs(at.z - origin.z) > 1e-4) out.error = "Os apoios precisam estar na mesma cota.";
            lineX = lineX && std::abs(at.y - origin.y) < 0.011, lineY = lineY && std::abs(at.x - origin.x) < 0.011;
            out.pillars.push_back({node, own.id, at.x - origin.x, at.y - origin.y, own.ap, own.bp, own.round});
        }
        out.cx = f.shift, out.cy = f.shiftY;
        out.volume = f.a * f.b * f.h;
        if (f.kind == FootingKind::Strip) {
            if (out.error.empty() && lineX == lineY) out.error = "Os pilares da sapata corrida precisam estar alinhados em X ou em Y.";
            out.beam = true, out.alongX = lineX, out.height = f.beamHeight;
            (out.alongX ? out.cy : out.cx) = 0;
            const double length = out.alongX ? f.a : f.b, centre = out.alongX ? out.cx : out.cy;
            out.from = centre - length / 2, out.to = centre + length / 2;
            out.volume += f.beamWidth * std::max(0.0, f.beamHeight - f.h) * length;
        }
        out.outline = box(out.cx - f.a / 2, out.cy - f.b / 2, out.cx + f.a / 2, out.cy + f.b / 2);
        out.area = f.a * f.b;
        return out;
    }
    if (f.kind != FootingKind::Isolated) {
        out.beam = true, out.height = f.beamHeight;
        Column other;
        if (out.error.empty()) {
            if (!f.partner || f.partner == f.node) out.error = "Escolha o outro pilar.";
            else if (const auto why = columnAt(m, f.partner, other); !why.empty()) out.error = "No outro pilar: " + why;
        }
        if (out.error.empty()) {
            const auto p = m.point3d(f.node), q = m.point3d(f.partner);
            out.partner = other.id, out.ap2 = other.ap, out.bp2 = other.bp;
            const double dx = q.x - p.x, dy = q.y - p.y;
            if (std::abs(q.z - p.z) > 1e-4) out.error = "Os dois apoios precisam estar na mesma cota.";
            else if (std::min(std::abs(dx), std::abs(dy)) > 0.011)
                out.error = "Os dois pilares precisam estar alinhados em X ou em Y.";
            out.alongX = std::abs(dx) > std::abs(dy);
            out.distance = std::max(std::abs(dx), std::abs(dy));
            out.sign = (out.alongX ? dx : dy) < 0 ? -1 : 1;
        }
        const double length = out.alongX ? f.a : f.b;
        const double edge = -((out.alongX ? out.ap : out.bp) / 2 + f.gap);  // a divisa
        const double centre = f.kind == FootingKind::Boundary ? edge + length / 2
                              : f.atLimit                     ? edge + length / 2
                                                              : f.shift;
        (out.alongX ? out.cx : out.cy) = out.sign * centre;
        out.from = centre - length / 2;
        out.to = f.kind == FootingKind::Boundary ? std::max(out.distance, centre + length / 2) : centre + length / 2;
        out.volume = f.beamWidth * (std::max(0.0, f.beamHeight - f.h) * length + f.beamHeight * (out.to - centre - length / 2));
    }
    out.outline = box(out.cx - f.a / 2, out.cy - f.b / 2, out.cx + f.a / 2, out.cy + f.b / 2);
    out.area = f.a * f.b;
    const Taper taper = taperOf(f, out.ap, out.bp);
    out.edge = taper.edge, out.topA = taper.topA, out.topB = taper.topB;
    out.volume += taper.volume;
    return out;
}
}
