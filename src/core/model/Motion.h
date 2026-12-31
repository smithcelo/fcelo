#pragma once
#include "core/model/StructuralModel.h"

#include <array>
#include <cmath>
#include <numbers>

// Espelhar e girar: uma transformação que não muda medidas, em torno de um ponto fixo. Eixos da tela (z é a cota).
namespace viga::model {
struct Motion {
    std::array<std::array<double, 3>, 3> r{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
    Point3 pivot;

    // Espelho num plano que passa por `at`, com esta normal (de qualquer comprimento).
    static Motion mirror(Point3 at, Point3 normal) {
        const double n = std::hypot(normal.x, normal.y, normal.z);
        const double v[3] = {normal.x / n, normal.y / n, normal.z / n};
        Motion out;
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) out.r[i][j] = clean((i == j) - 2 * v[i] * v[j]);
        out.pivot = at;
        return out;
    }
    // Giro em torno de um eixo da tela (0 = X, 1 = Y, 2 = Z), em radianos. Em Y o sentido positivo é o
    // anti-horário de quem olha o desenho de frente, como nos momentos.
    static Motion turn(Point3 at, int axis, double angle) {
        const double c = clean(std::cos(angle)), s = clean(std::sin(angle));
        Motion out;
        const int i = axis == 0 ? 1 : 0, j = axis == 2 ? 1 : 2;
        out.r[i][i] = c, out.r[i][j] = -s, out.r[j][i] = s, out.r[j][j] = c;
        out.pivot = at;
        return out;
    }
    Point3 direction(Point3 v) const {
        return {r[0][0] * v.x + r[0][1] * v.y + r[0][2] * v.z, r[1][0] * v.x + r[1][1] * v.y + r[1][2] * v.z,
                r[2][0] * v.x + r[2][1] * v.y + r[2][2] * v.z};
    }
    // Nanômetro inteiro: 2 × 5 − 3,1 dá 6,9, e não 6,900000000000001.
    Point3 operator()(Point3 p) const {
        const Point3 d = direction({p.x - pivot.x, p.y - pivot.y, p.z - pivot.z});
        const auto round = [](double v) { return std::round(v * 1e9) / 1e9 + 0.0; };
        return {round(pivot.x + d.x), round(pivot.y + d.y), round(pivot.z + d.z)};
    }
    bool mirrored() const {
        const auto& m = r;
        return m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
                   m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]) < 0;
    }
    Motion power(int times) const {
        Motion out;
        out.pivot = pivot;
        for (int k = 0; k < times; ++k) {
            const auto before = out.r;
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j) {
                    double sum = 0;
                    for (int l = 0; l < 3; ++l) sum += r[i][l] * before[l][j];
                    out.r[i][j] = clean(sum);
                }
        }
        return out;
    }

private:
    // Ângulos retos saem exatos.
    static double clean(double v) {
        return std::abs(v) < 1e-12 ? 0 : std::abs(v - 1) < 1e-12 ? 1 : std::abs(v + 1) < 1e-12 ? -1 : v;
    }
};
}
