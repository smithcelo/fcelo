#include "core/foundations/Elastic.h"

#include <Eigen/Dense>
#include <Eigen/SparseCholesky>

#include <algorithm>
#include <cmath>
#include <map>

namespace viga::foundations::elastic {
namespace {
using Sparse = Eigen::SparseMatrix<double>;
using Vector = Eigen::VectorXd;
constexpr int kMostPasses = 40;
constexpr double kSunk = 5;  // recalque de 5 m: a base tombou

// Molas ligadas onde a base desce. Devolve os deslocamentos; springs[i] é a mola do grau at(i).
template <class At>
std::optional<Vector> contact(const Sparse& own, const std::vector<double>& springs, const At& at, const Vector& load,
                              const Eigen::SimplicialLDLT<Sparse>* whole, std::vector<char>& on) {
    on.assign(springs.size(), 1);
    Vector u;
    for (int pass = 0; pass < kMostPasses; ++pass) {
        if (pass == 0 && whole) {
            u = whole->solve(load);
        } else {
            Sparse k = own;
            for (std::size_t i = 0; i < springs.size(); ++i)
                if (on[i]) k.coeffRef(at(i), at(i)) += springs[i];
            Eigen::SimplicialLDLT<Sparse> ldlt(k);
            if (ldlt.info() != Eigen::Success) return std::nullopt;
            u = ldlt.solve(load);
        }
        if (!u.allFinite()) return std::nullopt;
        bool changed = false, any = false;
        for (std::size_t i = 0; i < springs.size(); ++i) {
            const double w = u(at(i));
            if (std::abs(w) > kSunk) return std::nullopt;
            const char now = w > 0;
            changed = changed || now != on[i], any = any || now;
            on[i] = now;
        }
        if (!any) return std::nullopt;
        if (!changed) return u;
    }
    return u;  // oscila entre nós vizinhos da linha de descolamento: a diferença é de um nó
}

// Metade do trecho para cada ponta.
std::vector<double> halves(const std::vector<double>& s) {
    std::vector<double> out(s.size(), 0);
    for (std::size_t i = 1; i < s.size(); ++i) out[i - 1] += (s[i] - s[i - 1]) / 2, out[i] += (s[i] - s[i - 1]) / 2;
    return out;
}

// Trecho da malha que contém o ponto, e a fração dentro dele.
std::pair<std::size_t, double> locate(const std::vector<double>& s, double at) {
    const auto up = std::upper_bound(s.begin(), s.end(), at);
    const std::size_t i = std::clamp<std::size_t>(static_cast<std::size_t>(up - s.begin()), 1, s.size() - 1) - 1;
    return {i, std::clamp((at - s[i]) / (s[i + 1] - s[i]), 0.0, 1.0)};
}

// Posições de n partes iguais num lado, com o peso que soma 1 e o que dá o momento unitário.
constexpr int kParts = 8;
double placeOf(double centre, double side, int k) { return centre + ((k + 0.5) / kParts - 0.5) * side; }
double tiltOf(double side, int k) {
    // Pressão linear: soma de t·p = 1.
    const double t = ((k + 0.5) / kParts - 0.5) * side;
    double inertia = 0;
    for (int q = 0; q < kParts; ++q) {
        const double at = ((q + 0.5) / kParts - 0.5) * side;
        inertia += at * at;
    }
    return inertia > 0 ? t / inertia : 0;
}
}

std::vector<double> grid(double a, double b, std::vector<double> marks, double size) {
    std::sort(marks.begin(), marks.end());
    std::vector<double> fixed{a};
    // Marcas a menos de um quarto do passo ficam na mesma linha.
    for (double t : marks)
        if (t - fixed.back() > size / 4 && b - t > size / 4) fixed.push_back(t);
    fixed.push_back(b);
    std::vector<double> out{a};
    for (std::size_t i = 1; i < fixed.size(); ++i) {
        const double length = fixed[i] - fixed[i - 1];
        const int n = std::max(1, static_cast<int>(std::ceil(length / size - 1e-9)));
        for (int k = 1; k <= n; ++k) out.push_back(k == n ? fixed[i] : fixed[i - 1] + length * k / n);
    }
    return out;
}

struct Plate::Parts {
    std::vector<double> xs, ys, wx, wy;
    double subgrade = 0;
    std::map<std::pair<double, double>, slabs::PlateElement> kinds;
    std::vector<const slabs::PlateElement*> elements;
    Sparse own;
    std::vector<double> springs;
    Eigen::SimplicialLDLT<Sparse> whole;
    std::size_t node(std::size_t i, std::size_t j) const { return j * xs.size() + i; }
    std::array<std::size_t, 4> corners(std::size_t i, std::size_t j) const {
        return {node(i, j), node(i + 1, j), node(i + 1, j + 1), node(i, j + 1)};
    }
    // O pilar aperta a área dele, repartida em pontos; cada ponto vai para os quatro nós em volta
    // sem mudar a força nem o momento.
    void press(const Column& at, const Force& q, Vector& f) const {
        const auto put = [&](std::size_t to, double value) { f(static_cast<int>(3 * to)) += value; };
        for (int kx = 0; kx < kParts; ++kx)
            for (int ky = 0; ky < kParts; ++ky) {
                const double value = q.n / (kParts * kParts) + q.mx * tiltOf(at.ap, kx) / kParts + q.my * tiltOf(at.bp, ky) / kParts;
                const auto [i, u] = locate(xs, placeOf(at.x, at.ap, kx));
                const auto [j, v] = locate(ys, placeOf(at.y, at.bp, ky));
                const auto to = corners(i, j);
                put(to[0], value * (1 - u) * (1 - v)), put(to[1], value * u * (1 - v));
                put(to[2], value * u * v), put(to[3], value * (1 - u) * v);
            }
    }
};

Plate::Plate(std::vector<double> xs, std::vector<double> ys, const slabs::PlateStiffness& stiffness, double subgrade)
    : parts_(std::make_unique<Parts>()) {
    Parts& p = *parts_;
    p.xs = std::move(xs), p.ys = std::move(ys), p.wx = halves(p.xs), p.wy = halves(p.ys), p.subgrade = subgrade;
    const std::size_t nodes = p.xs.size() * p.ys.size();
    std::vector<Eigen::Triplet<double>> entries;
    entries.reserve((p.xs.size() - 1) * (p.ys.size() - 1) * 144);
    const auto key = [](double v) { return std::round(v * 1e6) / 1e6; };
    for (std::size_t j = 0; j + 1 < p.ys.size(); ++j)
        for (std::size_t i = 0; i + 1 < p.xs.size(); ++i) {
            const double lx = key(p.xs[i + 1] - p.xs[i]), ly = key(p.ys[j + 1] - p.ys[j]);
            auto found = p.kinds.find({lx, ly});
            if (found == p.kinds.end()) found = p.kinds.emplace(std::pair{lx, ly}, slabs::plateElement(lx, ly, stiffness)).first;
            p.elements.push_back(&found->second);
            const auto at = p.corners(i, j);
            for (std::size_t r = 0; r < 12; ++r)
                for (std::size_t c = 0; c < 12; ++c)
                    entries.emplace_back(static_cast<int>(3 * at[r / 3] + r % 3), static_cast<int>(3 * at[c / 3] + c % 3),
                                         found->second.stiffness[12 * r + c]);
        }
    p.own.resize(static_cast<int>(3 * nodes), static_cast<int>(3 * nodes));
    p.own.setFromTriplets(entries.begin(), entries.end());
    p.springs.resize(nodes);
    Sparse k = p.own;
    for (std::size_t j = 0; j < p.ys.size(); ++j)
        for (std::size_t i = 0; i < p.xs.size(); ++i) {
            const std::size_t n = p.node(i, j);
            p.springs[n] = subgrade * p.wx[i] * p.wy[j];
            k.coeffRef(static_cast<int>(3 * n), static_cast<int>(3 * n)) += p.springs[n];
        }
    p.whole.compute(k);
}
Plate::~Plate() = default;
Plate::Plate(Plate&&) noexcept = default;

const std::vector<double>& Plate::xs() const { return parts_->xs; }
const std::vector<double>& Plate::ys() const { return parts_->ys; }
double Plate::tributary(std::size_t i, std::size_t j) const { return parts_->wx[i] * parts_->wy[j]; }

namespace {
// Pᵀ·K⁻¹·P: cada coluna de P é um carregamento unitário; o deslocamento que trabalha com ele é a
// média com os mesmos pesos. Por isso a matriz sai simétrica.
std::vector<double> response(const Eigen::SimplicialLDLT<Sparse>& k, const std::vector<Vector>& loads) {
    std::vector<double> out(loads.size() * loads.size());
    for (std::size_t c = 0; c < loads.size(); ++c) {
        const Vector u = k.solve(loads[c]);
        for (std::size_t r = 0; r < loads.size(); ++r) out[r * loads.size() + c] = loads[r].dot(u);
    }
    for (std::size_t r = 0; r < loads.size(); ++r)
        for (std::size_t c = 0; c < r; ++c)
            out[r * loads.size() + c] = out[c * loads.size() + r] = (out[r * loads.size() + c] + out[c * loads.size() + r]) / 2;
    return out;
}
}

std::vector<double> Plate::flexibility(const std::vector<Column>& columns) const {
    const Parts& p = *parts_;
    if (p.whole.info() != Eigen::Success) return {};
    std::vector<Vector> loads;
    for (const auto& c : columns)
        for (const Force& unit : {Force{1, 0, 0}, Force{0, 1, 0}, Force{0, 0, 1}}) {
            loads.push_back(Vector::Zero(static_cast<int>(3 * p.springs.size())));
            p.press(c, unit, loads.back());
        }
    return response(p.whole, loads);
}

std::optional<PlateField> Plate::solve(const std::vector<Column>& columns, const LoadCase& load) const {
    const Parts& p = *parts_;
    if (p.whole.info() != Eigen::Success) return std::nullopt;
    const std::size_t nodes = p.springs.size();
    Vector f = Vector::Zero(static_cast<int>(3 * nodes));
    for (std::size_t j = 0; j < p.ys.size(); ++j)
        for (std::size_t i = 0; i < p.xs.size(); ++i) f(static_cast<int>(3 * p.node(i, j))) += load.weight * p.wx[i] * p.wy[j];
    for (std::size_t c = 0; c < columns.size() && c < load.forces.size(); ++c) p.press(columns[c], load.forces[c], f);
    std::vector<char> on;
    const auto u = contact(p.own, p.springs, [](std::size_t i) { return static_cast<int>(3 * i); }, f, &p.whole, on);
    if (!u) return std::nullopt;
    PlateField out;
    out.w.resize(nodes), out.mx.assign(nodes, 0), out.my.assign(nodes, 0), out.mxy.assign(nodes, 0);
    double pressed = 0, all = 0;
    for (std::size_t n = 0; n < nodes; ++n) {
        out.w[n] = (*u)(static_cast<int>(3 * n));
        all += p.springs[n], pressed += on[n] ? p.springs[n] : 0;
    }
    out.share = pressed / all;
    std::vector<int> shared(nodes, 0);
    std::size_t e = 0;
    for (std::size_t j = 0; j + 1 < p.ys.size(); ++j)
        for (std::size_t i = 0; i + 1 < p.xs.size(); ++i, ++e) {
            const auto at = p.corners(i, j);
            std::array<double, 12> local{};
            for (std::size_t s = 0; s < 12; ++s) local[s] = (*u)(static_cast<int>(3 * at[s / 3] + s % 3));
            for (std::size_t k = 0; k < 4; ++k) {
                std::array<double, 3> m{};
                for (std::size_t q = 0; q < 3; ++q)
                    for (std::size_t s = 0; s < 12; ++s) m[q] += p.elements[e]->moments[k][q][s] * local[s];
                out.mx[at[k]] += m[0], out.my[at[k]] += m[1], out.mxy[at[k]] += m[2], ++shared[at[k]];
            }
        }
    for (std::size_t n = 0; n < nodes; ++n) out.mx[n] /= shared[n], out.my[n] /= shared[n], out.mxy[n] /= shared[n];
    return out;
}

namespace {
Sparse beamStiffness(const std::vector<double>& ts, double ei) {
    const int size = static_cast<int>(2 * ts.size());
    std::vector<Eigen::Triplet<double>> entries;
    for (std::size_t i = 0; i + 1 < ts.size(); ++i) {
        const double l = ts[i + 1] - ts[i], k = ei / (l * l * l);
        const double own[4][4] = {{12, 6 * l, -12, 6 * l}, {6 * l, 4 * l * l, -6 * l, 2 * l * l}, {-12, -6 * l, 12, -6 * l}, {6 * l, 2 * l * l, -6 * l, 4 * l * l}};
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c) entries.emplace_back(static_cast<int>(2 * i) + r, static_cast<int>(2 * i) + c, k * own[r][c]);
    }
    Sparse stiffness(size, size);
    stiffness.setFromTriplets(entries.begin(), entries.end());
    return stiffness;
}
// Os graus de deslocamento ficam de step em step.
void pressLine(const std::vector<double>& ts, const Column& at, const Force& q, int step, Vector& f) {
    for (int k = 0; k < kParts; ++k) {
        const double value = q.n / kParts + q.mx * tiltOf(at.ap, k);
        const auto [i, u] = locate(ts, placeOf(at.x, at.ap, k));
        f(step * static_cast<int>(i)) += value * (1 - u), f(step * static_cast<int>(i) + step) += value * u;
    }
}
}

std::vector<double> beamFlexibility(const std::vector<double>& ts, double ei, double line, const std::vector<Column>& columns) {
    const auto half = halves(ts);
    Sparse k = beamStiffness(ts, ei);
    for (std::size_t i = 0; i < ts.size(); ++i) k.coeffRef(static_cast<int>(2 * i), static_cast<int>(2 * i)) += line * half[i];
    const Eigen::SimplicialLDLT<Sparse> ldlt(k);
    if (ldlt.info() != Eigen::Success) return {};
    std::vector<Vector> loads;
    for (const auto& c : columns)
        for (const Force& unit : {Force{1, 0, 0}, Force{0, 1, 0}}) {
            loads.push_back(Vector::Zero(static_cast<int>(2 * ts.size())));
            pressLine(ts, c, unit, 2, loads.back());
        }
    return response(ldlt, loads);
}

std::vector<double> twistFlexibility(const std::vector<double>& ts, double gj, double turn, const std::vector<Column>& columns) {
    const auto half = halves(ts);
    const int size = static_cast<int>(ts.size());
    std::vector<Eigen::Triplet<double>> entries;
    for (int i = 0; i < size; ++i) entries.emplace_back(i, i, turn * half[static_cast<std::size_t>(i)]);
    for (int i = 0; i + 1 < size; ++i) {
        const double k = gj / (ts[static_cast<std::size_t>(i) + 1] - ts[static_cast<std::size_t>(i)]);
        entries.emplace_back(i, i, k), entries.emplace_back(i + 1, i + 1, k), entries.emplace_back(i, i + 1, -k), entries.emplace_back(i + 1, i, -k);
    }
    Sparse k(size, size);
    k.setFromTriplets(entries.begin(), entries.end());
    const Eigen::SimplicialLDLT<Sparse> ldlt(k);
    if (ldlt.info() != Eigen::Success) return {};
    std::vector<Vector> loads;
    for (const auto& c : columns) {
        loads.push_back(Vector::Zero(size));
        pressLine(ts, c, {1, 0, 0}, 1, loads.back());
    }
    return response(ldlt, loads);
}

std::optional<BeamField> solveBeam(const std::vector<double>& ts, double ei, double line, const std::vector<Column>& columns,
                                   const LoadCase& load) {
    const auto half = halves(ts);
    const Sparse stiffness = beamStiffness(ts, ei);
    std::vector<double> springs(ts.size());
    Vector f = Vector::Zero(static_cast<int>(2 * ts.size()));
    for (std::size_t i = 0; i < ts.size(); ++i) springs[i] = line * half[i], f(static_cast<int>(2 * i)) = load.weight * half[i];
    for (std::size_t c = 0; c < columns.size() && c < load.forces.size(); ++c) pressLine(ts, columns[c], load.forces[c], 2, f);
    std::vector<char> on;
    const auto u = contact(stiffness, springs, [](std::size_t i) { return static_cast<int>(2 * i); }, f, nullptr, on);
    if (!u) return std::nullopt;
    BeamField out;
    double pressed = 0, all = 0;
    for (std::size_t i = 0; i < ts.size(); ++i) {
        out.w.push_back((*u)(static_cast<int>(2 * i)));
        all += springs[i], pressed += on[i] ? springs[i] : 0;
    }
    out.share = pressed / all;
    return out;
}
}
