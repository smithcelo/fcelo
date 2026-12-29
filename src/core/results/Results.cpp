#include "core/results/Results.h"

#include <algorithm>
#include <cmath>

namespace viga::solver {
double evaluate(const std::array<double, 6>& c, double h) {
    double v = 0;
    for (int i = 5; i >= 0; --i) v = v * h + c[i];
    return v;
}

// Entre duas raízes da derivada o polinômio é monótono: basta a bisseção.
std::vector<double> roots(const std::array<double, 6>& c, double h) {
    int degree = 5;
    double largest = 0, term = 1;
    std::array<double, 6> size{};
    for (int i = 0; i <= 5; ++i, term *= h) largest = std::max(largest, size[i] = std::abs(c[i]) * term);
    while (degree > 0 && size[degree] <= 1e-12 * largest) --degree;
    if (degree == 0 || !(h > 0)) return {};
    std::array<double, 6> derivative{};
    for (int i = 1; i <= degree; ++i) derivative[i - 1] = i * c[i];
    std::vector<double> cuts = {0};
    for (double r : roots(derivative, h)) cuts.push_back(r);
    cuts.push_back(h);
    std::array<double, 6> used{};
    for (int i = 0; i <= degree; ++i) used[i] = c[i];
    std::vector<double> out;
    const double zero = 1e-12 * largest;
    for (std::size_t i = 0; i + 1 < cuts.size(); ++i) {
        double a = cuts[i], b = cuts[i + 1];
        const double fa = evaluate(used, a), fb = evaluate(used, b);
        if (std::abs(fb) <= zero) {  // raiz sobre um ponto de corte
            if (i + 2 < cuts.size()) out.push_back(b);
            continue;
        }
        if (std::abs(fa) <= zero || (fa < 0) == (fb < 0)) continue;
        for (int k = 0; k < 100; ++k) {
            const double middle = (a + b) / 2;
            if ((evaluate(used, middle) < 0) == (fa < 0)) a = middle;
            else b = middle;
        }
        out.push_back((a + b) / 2);
    }
    return out;
}

std::array<double, 6> Piece::polynomial(Quantity quantity) const {
    if (fitted) return (*fitted)[static_cast<std::size_t>(quantity)];
    switch (quantity) {
    case Quantity::Axial: return {n0, -p, -dp / 2, 0, 0, 0};
    case Quantity::Shear: return {v0, q, dq / 2, 0, 0, 0};
    case Quantity::Moment: return {m0, v0, q / 2, dq / 6, 0, 0};
    case Quantity::Rotation: return {th0, m0 / ei, v0 / (2 * ei), q / (6 * ei), dq / (24 * ei), 0};
    case Quantity::Deflection:
        return {w0, th0, m0 / (2 * ei), v0 / (6 * ei), q / (24 * ei), dq / (120 * ei)};
    case Quantity::AxialDisplacement: return {u0, n0 / ea + strain, -p / (2 * ea), -dp / (6 * ea), 0, 0};
    }
    return {};
}

double Piece::value(Quantity quantity, double s) const { return evaluate(polynomial(quantity), s - s0); }

std::vector<KeyPoint> keyPoints(const Results& r, Quantity quantity) {
    std::vector<KeyPoint> out;
    if (r.pieces.empty()) return out;
    double largest = 0;
    for (const auto& p : r.pieces)
        for (double s : {p.s0, (p.s0 + p.s1) / 2, p.s1}) largest = std::max(largest, std::abs(p.value(quantity, s)));
    const double zero = 1e-6 * largest;
    const auto x = [](const Piece& p, double s) { return p.ox + p.cx * s; };
    const auto add = [&](std::size_t i, double s, int side) {
        const Piece& p = r.pieces[i];
        const double v = p.value(quantity, s);
        if (std::abs(v) > zero) out.push_back({x(p, s), v, side, i, s});
    };
    // Derivada: onde ela se anula há um extremo local.
    const auto derivative = [&](const Piece& p, double s) {
        const auto c = p.polynomial(quantity);
        std::array<double, 6> d{};
        for (int i = 1; i < 6; ++i) d[i - 1] = i * c[i];
        return std::pair{d, evaluate(d, s - p.s0)};
    };
    double slope = 0;
    for (const auto& p : r.pieces)
        for (double s : {p.s0, p.s1}) slope = std::max(slope, std::abs(derivative(p, s).second));
    const double zeroSlope = 1e-6 * std::max(slope, largest * 1e-6);
    const bool smooth = quantity == Quantity::Moment || quantity == Quantity::Rotation ||
                        quantity == Quantity::Deflection;

    add(0, r.pieces.front().s0, 1);
    for (std::size_t i = 0; i < r.pieces.size(); ++i) {
        const Piece& p = r.pieces[i];
        for (double h : roots(derivative(p, p.s0).first, p.s1 - p.s0))
            if (h > 1e-9 && h < p.s1 - p.s0 - 1e-9) add(i, p.s0 + h, 0);
        if (i + 1 == r.pieces.size()) {
            add(i, p.s1, -1);
            break;
        }
        const Piece& next = r.pieces[i + 1];
        const double gap = std::hypot(next.ox + next.cx * next.s0 - (p.ox + p.cx * p.s1),
                                      next.oy + next.cy * next.s0 - (p.oy + p.cy * p.s1));
        const bool straight = std::abs(p.cx - next.cx) < 1e-9 && std::abs(p.cy - next.cy) < 1e-9;
        const double left = p.value(quantity, p.s1), right = next.value(quantity, next.s0);
        if (next.continuation) {  // divisão interna do cálculo: só interessam os extremos
            const double a = derivative(p, p.s1).second, b = derivative(next, next.s0).second;
            if ((a > zeroSlope && b < -zeroSlope) || (a < -zeroSlope && b > zeroSlope)) add(i, p.s1, 0);
            continue;
        }
        if (gap > 1e-6 || !straight || std::abs(left - right) > zero) {  // outra barra ou salto
            add(i, p.s1, -1);
            add(i + 1, next.s0, 1);
            continue;
        }
        const double a = derivative(p, p.s1).second, b = derivative(next, next.s0).second;
        bool relevant = false;
        if (quantity == Quantity::Shear || quantity == Quantity::Axial) {
            relevant = std::abs(a - b) > zeroSlope;  // a carga muda aqui
        } else if (smooth) {
            // Muda a carga ou há um salto de cortante, ou o extremo está na divisa.
            const bool loadChanges = quantity == Quantity::Moment &&
                                     (std::abs(p.shear(p.s1) - next.v0) > zeroSlope || std::abs(p.q + p.dq * (p.s1 - p.s0) - next.q) > 1e-6);
            relevant = loadChanges || (std::abs(b) <= zeroSlope && std::abs(a) <= zeroSlope) ||
                       (a > zeroSlope && b < -zeroSlope) || (a < -zeroSlope && b > zeroSlope);
        }
        if (relevant) add(i, p.s1, 0);
    }
    return out;
}
}
