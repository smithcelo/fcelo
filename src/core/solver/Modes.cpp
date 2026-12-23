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

std::optional<std::vector<Eigenmode>> largestModes(const Sparse& k, const Sparse& b, const std::vector<int>& free,
                                                   int count) {
    const int n = static_cast<int>(free.size());
    std::vector<Eigenmode> out;
    if (!n) return out;
    std::vector<int> position(static_cast<std::size_t>(k.rows()), -1);
    for (int i = 0; i < n; ++i) position[static_cast<std::size_t>(free[i])] = i;
    // Escala pela diagonal de K, como no sistema estático.
    Eigen::VectorXd scale(n);
    for (int i = 0; i < n; ++i) {
        const double diagonal = std::abs(k.coeff(free[i], free[i]));
        scale(i) = diagonal > 0 ? 1 / std::sqrt(diagonal) : 1;
    }
    const auto reduce = [&](const Sparse& full) {
        std::vector<Eigen::Triplet<double>> entries;
        entries.reserve(static_cast<std::size_t>(full.nonZeros()));
        for (int column = 0; column < full.outerSize(); ++column)
            for (Sparse::InnerIterator it(full, column); it; ++it) {
                const int i = position[static_cast<std::size_t>(it.row())];
                const int j = position[static_cast<std::size_t>(it.col())];
                if (i >= 0 && j >= 0) entries.emplace_back(i, j, scale(i) * it.value() * scale(j));
            }
        Sparse reduced(n, n);
        reduced.setFromTriplets(entries.begin(), entries.end());
        return reduced;
    };
    const Sparse a = reduce(k), c = reduce(b);
    const Eigen::SimplicialLDLT<Sparse> ldlt(a);
    if (ldlt.info() != Eigen::Success || !(ldlt.vectorD().minCoeff() > 0)) return std::nullopt;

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
    while (used < size) {
        if (queue.empty()) {
            if (++restarts > 20) break;
            queue.push_back(ldlt.solve(c * random()));
        }
        Eigen::VectorXd w = std::move(queue.front());
        queue.pop_front();
        Eigen::VectorXd kw = a * w;
        const double before = std::sqrt(std::max(w.dot(kw), 0.0));
        if (!(before > 0) || !std::isfinite(before)) continue;
        // Duas passagens bastam para manter a base ortogonal.
        for (int pass = 0; pass < 2 && used; ++pass) {
            const Eigen::VectorXd h = av.leftCols(used).transpose() * w;
            w -= v.leftCols(used) * h;
        }
        kw = a * w;
        const double norm = std::sqrt(std::max(w.dot(kw), 0.0));
        if (!(norm > 1e-8 * before)) continue;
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
        Eigenmode mode{mu, Eigen::VectorXd::Zero(k.rows())};
        for (int j = 0; j < n; ++j) mode.shape(free[j]) = scale(j) * y(j);
        out.push_back(std::move(mode));
    }
    return out;
}
}
