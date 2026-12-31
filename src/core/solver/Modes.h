#pragma once
// Autovalores de um sistema esparso grande: os maiores μ de B φ = μ K φ, com K
// positiva definida. Serve à flambagem (B = −Kg, μ = 1/λ) e à vibração (B = M,
// μ = 1/ω²).
#include <Eigen/Sparse>

#include <memory>
#include <optional>
#include <vector>

namespace viga::solver::detail {
struct Eigenmode {
    double mu = 0;
    Eigen::VectorXd shape;  // em todos os graus de liberdade
};

// K já fatorada, para vários B.
class ModeSolver {
public:
    ModeSolver(const Eigen::SparseMatrix<double>& k, const std::vector<int>& free);
    ~ModeSolver();
    // Modos com μ positivo, do maior para o menor; no máximo "count". Vazio se não houver nenhum; nullopt se K não
    // puder ser fatorada. close > 0: para assim que os valores mudam menos que isso de uma conferência para a outra.
    std::optional<std::vector<Eigenmode>> largest(const Eigen::SparseMatrix<double>& b, int count, double close = 0) const;

private:
    struct Data;
    std::unique_ptr<const Data> data_;
};

std::optional<std::vector<Eigenmode>> largestModes(const Eigen::SparseMatrix<double>& k,
                                                   const Eigen::SparseMatrix<double>& b,
                                                   const std::vector<int>& free, int count);
}
