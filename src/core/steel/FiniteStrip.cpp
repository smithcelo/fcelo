#include "core/steel/FiniteStrip.h"

#include "core/steel/Strength.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace viga::metal {
namespace {
constexpr int kDofs = 4, kBand = 2 * kDofs;  // por nó: x, y, ao longo da barra e giro

// Matriz simétrica em faixa: só a metade de baixo, linha a linha.
struct Banded {
    explicit Banded(int n) : size(n), values(static_cast<std::size_t>(n) * kBand, 0.0) {}
    double& at(int row, int column) { return values[static_cast<std::size_t>(row) * kBand + static_cast<std::size_t>(row - column)]; }
    double at(int row, int column) const { return values[static_cast<std::size_t>(row) * kBand + static_cast<std::size_t>(row - column)]; }
    int size;
    std::vector<double> values;
};

// Quantos autovalores de K − f G são negativos: quantos modos já flambaram com a tensão multiplicada por f.
bool buckled(const Banded& k, const Banded& g, double f, std::vector<double>& work) {
    work.resize(k.values.size());
    for (std::size_t i = 0; i < work.size(); ++i) work[i] = k.values[i] - f * g.values[i];
    const auto at = [&](int row, int column) -> double& { return work[static_cast<std::size_t>(row) * kBand + static_cast<std::size_t>(row - column)]; };
    for (int c = 0; c < k.size; ++c) {
        const double pivot = at(c, 0 + c);
        if (!(pivot > 0)) return true;
        const int last = std::min(k.size - 1, c + kBand - 1);
        for (int r = c + 1; r <= last; ++r) {
            const double l = at(r, c) / pivot;
            if (l == 0) continue;
            for (int q = c + 1; q <= r; ++q) at(r, q) -= l * at(q, c);
        }
    }
    return false;
}
}

double bucklingFactor(const Strips& s, double length, double ceiling) {
    constexpr double nu = 0.3;
    const double e = kModulus, shear = kShearModulus, t = s.thickness, plane = e / (1 - nu * nu);
    const double d = plane * t * t * t / 12, dxy = shear * t * t * t / 12, wave = std::numbers::pi / length;
    const int count = static_cast<int>(s.nodes.size());
    Banded k(count * kDofs), g(count * kDofs);
    constexpr double at[] = {-0.8611363115940526, -0.3399810435848563, 0.3399810435848563, 0.8611363115940526};
    constexpr double weight[] = {0.3478548451374538, 0.6521451548625461, 0.6521451548625461, 0.3478548451374538};
    for (int i = 0; i + 1 < count; ++i) {
        const auto &p = s.nodes[i], &q = s.nodes[i + 1];
        const double b = std::hypot(q[0] - p[0], q[1] - p[1]), c = (q[0] - p[0]) / b, n = (q[1] - p[1]) / b;
        double own[kBand][kBand] = {}, geometric[kBand][kBand] = {};
        for (int point = 0; point < 4; ++point) {
            const double z = (at[point] + 1) / 2, dA = weight[point] / 2 * b;
            // Valores no ponto por grau de liberdade: u no plano da faixa, w fora dele, v ao longo da barra.
            const double n1 = 1 - z, n2 = z, h[] = {1 - 3 * z * z + 2 * z * z * z, b * (z - 2 * z * z + z * z * z), 3 * z * z - 2 * z * z * z, b * (z * z * z - z * z)};
            const double h1[] = {(6 * z * z - 6 * z) / b, 1 - 4 * z + 3 * z * z, (6 * z - 6 * z * z) / b, 3 * z * z - 2 * z};
            const double h2[] = {(12 * z - 6) / (b * b), (6 * z - 4) / b, (6 - 12 * z) / (b * b), (6 * z - 2) / b};
            const double u[kBand] = {n1 * c, n1 * n, 0, 0, n2 * c, n2 * n, 0, 0}, du[kBand] = {-c / b, -n / b, 0, 0, c / b, n / b, 0, 0};
            const double v[kBand] = {0, 0, n1, 0, 0, 0, n2, 0}, dv[kBand] = {0, 0, -1 / b, 0, 0, 0, 1 / b, 0};
            const double w[kBand] = {-h[0] * n, h[0] * c, 0, h[1], -h[2] * n, h[2] * c, 0, h[3]};
            const double dw[kBand] = {-h1[0] * n, h1[0] * c, 0, h1[1], -h1[2] * n, h1[2] * c, 0, h1[3]};
            const double ddw[kBand] = {-h2[0] * n, h2[0] * c, 0, h2[1], -h2[2] * n, h2[2] * c, 0, h2[3]};
            const double sigma = (1 - z) * s.stress[i] + z * s.stress[i + 1];
            for (int r = 0; r < kBand; ++r)
                for (int q2 = 0; q2 <= r; ++q2) {
                    const double er = -wave * v[r], eq = -wave * v[q2], gr = wave * u[r] + dv[r], gq = wave * u[q2] + dv[q2];
                    const double kr = -wave * wave * w[r], kq = -wave * wave * w[q2];
                    own[r][q2] += dA * (t * (plane * (du[r] * du[q2] + er * eq + nu * (du[r] * eq + er * du[q2])) + shear * gr * gq)
                                        + d * (ddw[r] * ddw[q2] + kr * kq + nu * (ddw[r] * kq + kr * ddw[q2])) + 4 * dxy * wave * wave * dw[r] * dw[q2]);
                    geometric[r][q2] += dA * sigma * t * wave * wave * (u[r] * u[q2] + v[r] * v[q2] + w[r] * w[q2]);
                }
        }
        for (int r = 0; r < kBand; ++r)
            for (int q2 = 0; q2 <= r; ++q2) k.at(i * kDofs + r, i * kDofs + q2) += own[r][q2], g.at(i * kDofs + r, i * kDofs + q2) += geometric[r][q2];
    }
    const auto hold = [&](int dof) {
        for (int other = std::max(0, dof - kBand + 1); other <= std::min(k.size - 1, dof + kBand - 1); ++other) {
            const int row = std::max(dof, other), column = std::min(dof, other);
            k.at(row, column) = row == column ? 1 : 0, g.at(row, column) = 0;
        }
    };
    for (int i = 0; i < count; ++i) {
        if (!s.fixedX.empty() && s.fixedX[i]) hold(i * kDofs);
        if (!s.fixedY.empty() && s.fixedY[i]) hold(i * kDofs + 1);
    }
    std::vector<double> work;
    if (!buckled(k, g, ceiling, work)) return ceiling;
    double low = 0, high = ceiling;
    while (high - low > 1e-4 * high && high > 1e-12) {
        const double middle = low > 0 ? std::sqrt(low * high) : high / 4;
        (buckled(k, g, middle, work) ? high : low) = middle;
    }
    return (low + high) / 2;
}
}
