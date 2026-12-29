#include "core/foundations/Beds.h"
#include "core/foundations/Raft.h"
#include "core/foundations/Strip.h"

#include <Eigen/Dense>

namespace viga::foundations {

std::vector<Bed> bedsOf(const model::StructuralModel& m) {
    std::vector<Bed> out;
    for (const auto& [id, f] : m.footings()) {
        if (!f.elastic() || !m.materials().count(f.material)) continue;
        const Layout plan = layoutOf(m, f);
        if (!plan.error.empty() || plan.pillars.empty()) continue;
        Bed bed;
        bed.footing = id, bed.guessed = !(f.subgrade > 0);
        for (const auto& q : plan.pillars) bed.nodes.push_back(q.node);
        bed.flexibility = f.kind == model::FootingKind::Raft ? raftFlexibility(m, f, plan) : stripFlexibility(m, f, plan);
        if (bed.flexibility.size() == 9 * bed.nodes.size() * bed.nodes.size()) out.push_back(std::move(bed));
    }
    return out;
}

std::vector<double> bedStiffness(const Bed& bed, const std::vector<bool>& use) {
    std::vector<int> kept;
    for (std::size_t i = 0; i < use.size(); ++i)
        if (use[i]) kept.push_back(static_cast<int>(i));
    const int n = static_cast<int>(kept.size()), all = static_cast<int>(use.size());
    if (!n) return {};
    // Metros e radianos na mesma matriz: escala pela diagonal antes de inverter.
    Eigen::MatrixXd f(n, n);
    Eigen::VectorXd scale(n);
    for (int i = 0; i < n; ++i) scale(i) = std::sqrt(bed.flexibility[static_cast<std::size_t>(kept[static_cast<std::size_t>(i)] * (all + 1))]);
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < n; ++j)
            f(i, j) = bed.flexibility[static_cast<std::size_t>(kept[static_cast<std::size_t>(i)] * all + kept[static_cast<std::size_t>(j)])] / scale(i) / scale(j);
    const Eigen::LLT<Eigen::MatrixXd> llt(f);
    if (llt.info() != Eigen::Success) return {};
    const Eigen::MatrixXd k = llt.solve(Eigen::MatrixXd::Identity(n, n));
    if (!k.allFinite()) return {};
    std::vector<double> out(static_cast<std::size_t>(n * n));
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < n; ++j) out[static_cast<std::size_t>(i * n + j)] = (k(i, j) + k(j, i)) / 2 / scale(i) / scale(j);
    return out;
}
}
