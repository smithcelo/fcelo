// Não linearidade geométrica: pórtico plano corrotacional. Cada trecho acompanha
// a própria corda (grandes deslocamentos e giros) e permanece elástico e com
// deformações pequenas em relação a ela. As cargas não mudam de direção.
#include "core/solver/Internal.h"

#include <Eigen/Dense>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace viga::solver::detail {
namespace {
using model::StructuralModel;

double wrap(double angle) { return std::remainder(angle, 2 * std::numbers::pi); }

std::array<int, 6> degrees(const Bar& bar) {
    const int a = 3 * bar.node[0], b = 3 * bar.node[1];
    return {a, a + 1, bar.own[2] >= 0 ? bar.own[2] : a + 2, b, b + 1, bar.own[5] >= 0 ? bar.own[5] : b + 2};
}

struct Corotated {
    double length, c, s, turn;   // corda atual e giro em relação à inicial
    double r1, r2;               // rotações das pontas em relação à corda
    double n, m1, m2;            // normal e momentos nas pontas
};

Corotated corotate(const Mesh& mesh, const Bar& bar, const Eigen::VectorXd& u) {
    const auto g = degrees(bar);
    const auto& a = mesh.points[bar.node[0]];
    const auto& b = mesh.points[bar.node[1]];
    const double dx = b.x + u(g[3]) - a.x - u(g[0]), dy = b.y + u(g[4]) - a.y - u(g[1]);
    Corotated e;
    e.length = std::hypot(dx, dy);
    e.c = dx / e.length, e.s = dy / e.length;
    e.turn = std::atan2(bar.c * e.s - bar.s * e.c, bar.c * e.c + bar.s * e.s);
    e.r1 = wrap(u(g[2]) - e.turn);
    e.r2 = wrap(u(g[5]) - e.turn);
    const double L = bar.length;
    e.n = bar.ea / L * (e.length * e.length - L * L) / (e.length + L);
    e.m1 = bar.ei / L * (4 * e.r1 + 2 * e.r2);
    e.m2 = bar.ei / L * (2 * e.r1 + 4 * e.r2);
    return e;
}

// Forças internas e matriz tangente.
Sparse tangent(const Mesh& mesh, const Eigen::VectorXd& u, Eigen::VectorXd& internal) {
    internal = Eigen::VectorXd::Zero(mesh.dofs);
    std::vector<Eigen::Triplet<double>> entries;
    entries.reserve(mesh.bars.size() * 36);
    for (const auto& bar : mesh.bars) {
        const Corotated e = corotate(mesh, bar, u);
        const auto g = degrees(bar);
        Vector6 r, z;
        r << -e.c, -e.s, 0, e.c, e.s, 0;
        z << e.s, -e.c, 0, -e.s, e.c, 0;
        Eigen::Matrix<double, 3, 6> B;
        B.row(0) = r.transpose();
        B.row(1) = -z.transpose() / e.length;
        B.row(2) = B.row(1);
        B(1, 2) += 1;
        B(2, 5) += 1;
        const double ea = bar.ea / bar.length, ei = bar.ei / bar.length;
        Eigen::Matrix3d local;
        local << ea, 0, 0, 0, 4 * ei, 2 * ei, 0, 2 * ei, 4 * ei;
        const Vector6 f = B.transpose() * Eigen::Vector3d(e.n, e.m1, e.m2);
        const Matrix6 k = B.transpose() * local * B + e.n / e.length * z * z.transpose() +
                          (e.m1 + e.m2) / (e.length * e.length) * (r * z.transpose() + z * r.transpose());
        for (int i = 0; i < 6; ++i) {
            internal(g[i]) += f(i);
            for (int j = 0; j < 6; ++j) entries.emplace_back(g[i], g[j], k(i, j));
        }
    }
    for (const auto& s : mesh.springs) {
        internal(s.a) += s.k * (u(s.a) - u(s.b));
        internal(s.b) += s.k * (u(s.b) - u(s.a));
        entries.emplace_back(s.a, s.a, s.k);
        entries.emplace_back(s.b, s.b, s.k);
        entries.emplace_back(s.a, s.b, -s.k);
        entries.emplace_back(s.b, s.a, -s.k);
    }
    for (const auto& t : mesh.beds) internal(t.a) += t.k * u(t.b), entries.emplace_back(t.a, t.b, t.k);
    Sparse k(mesh.dofs, mesh.dofs);
    k.setFromTriplets(entries.begin(), entries.end());
    return k;
}

std::vector<Piece> pieces(const StructuralModel& m, const std::map<model::ElementId, Member>& members,
                          const Mesh& mesh, const Eigen::VectorXd& u) {
    std::vector<Piece> out;
    for (const auto& bar : mesh.bars) {
        const Member& member = members.at(bar.element);
        const Corotated e = corotate(mesh, bar, u);
        const auto g = degrees(bar);
        Fit fit;
        fit.corotational = true;
        fit.piece = placed(m, member, bar, bar.s0 == 0);
        // Deslocamentos das pontas nos eixos originais do elemento.
        const auto along = [&](int i) { return u(g[i]) * member.c + u(g[i + 1]) * member.s; };
        const auto across = [&](int i) { return -u(g[i]) * member.s + u(g[i + 1]) * member.c; };
        fit.u0 = along(0), fit.w0 = across(0), fit.u1 = along(3), fit.w1 = across(3);
        fit.th0 = e.r1, fit.th1 = e.r2;
        fit.alpha = u(g[2]) - e.r1;  // giro da corda, sem saltos de uma volta

        // Cargas: fixas no espaço, projetadas na corda atual.
        const auto project = [&](double t, double n) {
            const double x = t * bar.c - n * bar.s, y = t * bar.s + n * bar.c;
            return std::pair{x * e.c + y * e.s, -x * e.s + y * e.c};
        };
        double p0, p1, q0, q1;
        spreadAt(bar.loads, bar.length, p0, p1, q0, q1);
        std::tie(fit.p0, fit.q0) = project(p0, q0);
        std::tie(fit.p1, fit.q1) = project(p1, q1);
        const Vector6 equivalents = equivalent(bar);
        double t0 = 0, t1 = 0, moment0 = 0, moment1 = 0;
        for (const auto& p : bar.loads.forces) (p.a < bar.length / 2 ? t0 : t1) += project(p.t, p.n).first;
        for (const auto& p : bar.loads.moments) (p.a < bar.length / 2 ? moment0 : moment1) += p.m;
        fit.n0 = e.n + project(equivalents(0), equivalents(1)).first - t0;
        fit.m0 = -(e.m1 - equivalents(2)) - moment0;
        fit.m1 = e.m2 - equivalents(5) + moment1;
        fit.axialForDelta = e.n;
        out.push_back(fitted(fit));
    }
    return out;
}
}

NonlinearResult solveNonlinear(const StructuralModel& m, const std::map<model::ElementId, Member>& members,
                               const Mesh& mesh, const std::map<model::NodeId, NodeLoad>& nodal,
                               const std::vector<int>& free, int steps, double total) {
    NonlinearResult out;
    const Eigen::VectorXd loads = assembleLoads(mesh, nodal);
    const auto norm = [&free](const Eigen::VectorXd& v) {
        double sum = 0;
        for (int i : free) sum += v(i) * v(i);
        return std::sqrt(sum);
    };
    const double scale = std::max({norm(loads), 1e-3 * total, 1e-6});
    const double largest = 1.0 / std::clamp(steps, 1, 1000);

    Eigen::VectorXd u = Eigen::VectorXd::Zero(mesh.dofs), internal;
    double done = 0, step = largest;
    for (int attempts = 0; done < 1 - 1e-12; ++attempts) {
        if (step < largest / 256 || attempts > 5000) {
            out.error = "A análise não linear não convergiu a partir de " +
                        std::to_string(static_cast<int>(100 * done)) +
                        "% da carga: a estrutura perde a estabilidade ou os incrementos são poucos.";
            return out;
        }
        const double target = std::min(1.0, done + step);
        Eigen::VectorXd trial = u;
        bool converged = false;
        int iteration = 0;
        double previous = 0;
        for (; iteration < 30; ++iteration) {
            const Sparse k = tangent(mesh, trial, internal);
            const Eigen::VectorXd residual = target * loads - internal;
            const double size = norm(residual);
            if (!std::isfinite(size)) break;
            // Perto da solução, o arredondamento limita o resíduo alcançável em
            // barras curtas e rígidas: se ele é pequeno e parou de cair, basta.
            if (size <= 1e-7 * scale || (iteration > 2 && size <= 1e-5 * scale && size > 0.5 * previous)) {
                converged = true;
                break;
            }
            previous = size;
            const Solution solution = solveSystem(k, residual, free);
            if (!solution.d) break;
            trial += *solution.d;
        }
        if (!converged) {
            step /= 2;
            continue;
        }
        u = trial;
        done = target;
        if (iteration < 5) step = std::min(largest, step * 1.5);
    }

    const Sparse k = tangent(mesh, u, out.internal);
    const Solution check = solveSystem(k, Eigen::VectorXd::Zero(mesh.dofs), free);
    out.stable = check.positive;
    out.d = u;
    out.pieces = pieces(m, members, mesh, u);
    return out;
}
}
