// Espaço de Krylov por blocos, ortogonal na métrica de K, e Rayleigh-Ritz. O
// bloco inicial de vários vetores encontra modos de mesma frequência (estruturas
// simétricas), que um único vetor não separaria.
#include "core/solver/Modes.h"

#include <Eigen/Dense>
#include <Eigen/SparseCholesky>

#include <algorithm>
#include <cmath>
#include <deque>

namespace viga::solver::detail {
using Sparse = Eigen::SparseMatrix<double>;

struct ModeSolver::Data {
    int rows = 0;
    std::vector<int> free, position;
    Eigen::VectorXd scale;
    Sparse a;
    Eigen::SimplicialLDLT<Sparse> ldlt;
    bool good = false;

    Sparse reduce(const Sparse& full) const {
        std::vector<Eigen::Triplet<double>> entries;
        entries.reserve(static_cast<std::size_t>(full.nonZeros()));
        for (int column = 0; column < full.outerSize(); ++column)
            for (Sparse::InnerIterator it(full, column); it; ++it) {
                const int i = position[static_cast<std::size_t>(it.row())];
                const int j = position[static_cast<std::size_t>(it.col())];
                if (i >= 0 && j >= 0) entries.emplace_back(i, j, scale(i) * it.value() * scale(j));
            }
        const auto n = static_cast<int>(free.size());
        Sparse reduced(n, n);
        reduced.setFromTriplets(entries.begin(), entries.end());
        return reduced;
    }
};

ModeSolver::ModeSolver(const Sparse& k, const std::vector<int>& free) {
    auto made = std::make_unique<Data>();
    Data& d = *made;
    const int n = static_cast<int>(free.size());
    d.rows = static_cast<int>(k.rows()), d.free = free;
    d.position.assign(static_cast<std::size_t>(k.rows()), -1);
    for (int i = 0; i < n; ++i) d.position[static_cast<std::size_t>(free[i])] = i;
    // Escala pela diagonal de K, como no sistema estático.
    d.scale.resize(n);
    for (int i = 0; i < n; ++i) {
        const double diagonal = std::abs(k.coeff(free[i], free[i]));
        d.scale(i) = diagonal > 0 ? 1 / std::sqrt(diagonal) : 1;
    }
    if (n) {
        d.a = d.reduce(k);
        d.ldlt.compute(d.a);
        d.good = d.ldlt.info() == Eigen::Success && d.ldlt.vectorD().minCoeff() > 0;
    }
    data_ = std::move(made);
}
ModeSolver::~ModeSolver() = default;

std::optional<std::vector<Eigenmode>> largestModes(const Sparse& k, const Sparse& b, const std::vector<int>& free, int count) {
    return ModeSolver(k, free).largest(b, count);
}

std::optional<std::vector<Eigenmode>> ModeSolver::largest(const Sparse& b, int count, double close) const {
    const Data& d = *data_;
    const auto& free = d.free;
    const auto& scale = d.scale;
    const auto& a = d.a;
    const auto& ldlt = d.ldlt;
    const int n = static_cast<int>(free.size());
    std::vector<Eigenmode> out;
    if (!n) return out;
    if (!d.good) return std::nullopt;
    const Sparse c = d.reduce(b);

    const int size = std::min(n, std::max(8 * count + 40, 100));
    Eigen::MatrixXd v(n, size), av(n, size);
    int used = 0;
    std::deque<Eigen::VectorXd> queue;
    int seed = 1;
    const auto random = [&] {
        Eigen::VectorXd x(n);
        for (int i = 0; i < n; ++i) x(i) = std::sin(12.9898 * (i + 1) * seed) + 0.5 * std::cos(78.233 * (i + seed));
        ++seed;
        return x;
    };
    const int block = std::min(n, 8);
    for (int i = 0; i < block; ++i) queue.push_back(ldlt.solve(c * random()));
    int restarts = 0;
    // Valores de Ritz com a base de agora, para saber se já pararam de mudar.
    Eigen::VectorXd before = Eigen::VectorXd::Zero(count);
    const auto settled = [&] {
        Eigen::MatrixXd small = v.leftCols(used).transpose() * (c * v.leftCols(used));
        small = 0.5 * (small + small.transpose()).eval();
        const Eigen::VectorXd values = Eigen::SelfAdjointEigenSolver<Eigen::MatrixXd>(small, Eigen::EigenvaluesOnly).eigenvalues();
        Eigen::VectorXd now = Eigen::VectorXd::Zero(count);
        for (int i = 0; i < std::min(count, used); ++i) now(i) = std::max(values(used - 1 - i), 0.0);
        const bool same = (now - before).cwiseAbs().maxCoeff() <= close * std::max(now(0), 1e-300);
        before = now;
        return same;
    };
    while (used < size) {
        if (close > 0 && used >= 24 && used % 8 == 0 && settled()) break;
        if (queue.empty()) {
            if (++restarts > 20) break;
            queue.push_back(ldlt.solve(c * random()));
        }
        Eigen::VectorXd w = std::move(queue.front());
        queue.pop_front();
        Eigen::VectorXd kw = a * w;
        const double whole = std::sqrt(std::max(w.dot(kw), 0.0));
        if (!(whole > 0) || !std::isfinite(whole)) continue;
        // Duas passagens bastam para manter a base ortogonal.
        for (int pass = 0; pass < 2 && used; ++pass) {
            const Eigen::VectorXd h = av.leftCols(used).transpose() * w;
            w -= v.leftCols(used) * h;
        }
        kw = a * w;
        const double norm = std::sqrt(std::max(w.dot(kw), 0.0));
        if (!(norm > 1e-8 * whole)) continue;
        v.col(used) = w / norm;
        av.col(used) = kw / norm;
        queue.push_back(ldlt.solve(c * v.col(used)));
        ++used;
    }
    if (!used) return out;
    Eigen::MatrixXd h = v.leftCols(used).transpose() * (c * v.leftCols(used));
    h = 0.5 * (h + h.transpose()).eval();
    const Eigen::SelfAdjointEigenSolver<Eigen::MatrixXd> solver(h);
    if (solver.info() != Eigen::Success) return std::nullopt;
    const double largest = solver.eigenvalues().cwiseAbs().maxCoeff();
    for (int i = used - 1; i >= 0 && static_cast<int>(out.size()) < count; --i) {
        const double mu = solver.eigenvalues()(i);
        if (!(mu > 1e-12 * largest) || !(mu > 0)) break;
        const Eigen::VectorXd y = v.leftCols(used) * solver.eigenvectors().col(i);
        Eigenmode mode{mu, Eigen::VectorXd::Zero(d.rows)};
        for (int j = 0; j < n; ++j) mode.shape(free[j]) = scale(j) * y(j);
        out.push_back(std::move(mode));
    }
    return out;
}
}
