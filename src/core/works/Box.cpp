#include "core/works/Box.h"

#include <Eigen/Sparse>
#include <Eigen/SparseCholesky>

#include <algorithm>
#include <cmath>
#include <tuple>

namespace viga::works::box {
namespace {
constexpr int kCorners[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};

struct Term {
    int dof = -1;
    double weight = 0;
};
}

std::vector<std::vector<Field>> solve(const Model& model, const std::vector<Loading>& loads) {
    // Numeração: nós soltos têm três graus; nas arestas, só o giro em torno delas, comum às placas
    // ligadas. A chave da aresta é o eixo dela e a posição do nó; a de uma placa não ligada leva o painel.
    int count = 0;
    std::map<std::tuple<int, int, int, int, int>, int> turns;
    std::vector<std::vector<std::array<Term, 3>>> dofs(model.panels.size());
    bool ground = false;
    for (const auto& p : model.panels) ground = ground || p.spring > 0;
    const int rigid = ground ? (count += 3) - 3 : -1;  // descida, e ela por metro em X e em Y
    const auto length = [&](const Panel& p, int axis, int i) {
        const auto& g = model.grid[static_cast<std::size_t>(axis)];
        return g[static_cast<std::size_t>(p.origin[axis] + i)] - g[static_cast<std::size_t>(p.origin[axis])];
    };
    for (std::size_t k = 0; k < model.panels.size(); ++k) {
        const Panel& p = model.panels[k];
        for (int j = 0; j <= p.cellsV; ++j)
            for (int i = 0; i <= p.cellsU; ++i) {
                std::array<Term, 3> own{};
                int alongU = -1, alongV = -1;  // lado preso em que o nó está
                if (j == 0 && p.held[0]) alongU = 0;
                if (j == p.cellsV && p.held[2]) alongU = 2;
                if (i == p.cellsU && p.held[1]) alongV = 1;
                if (i == 0 && p.held[3]) alongV = 3;
                const auto turn = [&](int side, int axis) {
                    int at[3] = {p.origin[0], p.origin[1], p.origin[2]};
                    at[p.axisU] += i, at[p.axisV] += j;
                    const auto [found, fresh] = turns.try_emplace({axis, at[0], at[1], at[2], p.joined[static_cast<std::size_t>(side)] ? -1 : static_cast<int>(k)}, count);
                    if (fresh) ++count;
                    return found->second;
                };
                if (alongU < 0 && alongV < 0)
                    for (auto& t : own) t = {count++, 1};
                // Com a normal em u × v, o giro da placa é ω = (∂w/∂v)·u − (∂w/∂u)·v.
                else if (alongU >= 0 && alongV < 0) own[2] = {turn(alongU, p.axisU), 1};
                else if (alongV >= 0 && alongU < 0) own[1] = {turn(alongV, p.axisV), -1};
                dofs[k].push_back(own);
            }
    }

    std::vector<Eigen::Triplet<double>> entries;
    Eigen::MatrixXd f = Eigen::MatrixXd::Zero(count, static_cast<Eigen::Index>(loads.size()));
    std::vector<std::vector<slabs::PlateElement>> elements(model.panels.size());
    double largest = 0;
    for (std::size_t k = 0; k < model.panels.size(); ++k) {
        const Panel& p = model.panels[k];
        const auto node = [&](int i, int j) { return static_cast<std::size_t>(j * (p.cellsU + 1) + i); };
        for (int j = 0; j < p.cellsV; ++j)
            for (int i = 0; i < p.cellsU; ++i) {
                const double lu = length(p, p.axisU, i + 1) - length(p, p.axisU, i), lv = length(p, p.axisV, j + 1) - length(p, p.axisV, j);
                elements[k].push_back(slabs::plateElement(lu, lv, p.stiffness));
                const auto& e = elements[k].back();
                std::array<Term, 12> t;
                for (std::size_t c = 0; c < 4; ++c)
                    for (std::size_t d = 0; d < 3; ++d) t[3 * c + d] = dofs[k][node(i + kCorners[c][0], j + kCorners[c][1])][d];
                for (std::size_t r = 0; r < 12; ++r) {
                    if (t[r].dof < 0) continue;
                    for (std::size_t c = 0; c < 12; ++c)
                        if (t[c].dof >= 0) {
                            const double v = t[r].weight * t[c].weight * e.stiffness[12 * r + c];
                            entries.emplace_back(t[r].dof, t[c].dof, v), largest = std::max(largest, std::abs(v));
                        }
                    for (std::size_t q = 0; q < loads.size(); ++q)
                        f(t[r].dof, static_cast<Eigen::Index>(q)) +=
                            t[r].weight * e.load[r] * loads[q].pressure(k, length(p, p.axisU, i) + lu / 2, length(p, p.axisV, j) + lv / 2);
                }
            }
        if (!(p.spring > 0)) continue;
        // Molas nos nós, com o movimento do corpo rígido somado ao da placa.
        for (int j = 0; j <= p.cellsV; ++j)
            for (int i = 0; i <= p.cellsU; ++i) {
                const auto half = [&](int axis, int cells, int at) {
                    return ((at < cells ? length(p, axis, at + 1) : length(p, axis, at)) - (at > 0 ? length(p, axis, at - 1) : length(p, axis, at))) / 2;
                };
                const double spring = p.spring * half(p.axisU, p.cellsU, i) * half(p.axisV, p.cellsV, j);
                const double x = model.grid[0][static_cast<std::size_t>(p.origin[0] + i)], y = model.grid[1][static_cast<std::size_t>(p.origin[1] + j)];
                std::vector<Term> all{{rigid, 1}, {rigid + 1, x}, {rigid + 2, y}};
                if (const Term own = dofs[k][node(i, j)][0]; own.dof >= 0) all.push_back(own);
                for (const auto& a : all)
                    for (const auto& b : all) entries.emplace_back(a.dof, b.dof, spring * a.weight * b.weight);
            }
        // As pressões no fundo também empurram o corpo rígido; as demais verticais vêm em weight.
        for (std::size_t q = 0; q < loads.size(); ++q)
            for (int j = 0; j < p.cellsV; ++j)
                for (int i = 0; i < p.cellsU; ++i) {
                    const double lu = length(p, p.axisU, i + 1) - length(p, p.axisU, i), lv = length(p, p.axisV, j + 1) - length(p, p.axisV, j);
                    const double u = length(p, p.axisU, i) + lu / 2, v = length(p, p.axisV, j) + lv / 2, force = loads[q].pressure(k, u, v) * lu * lv;
                    const double x = model.grid[0][static_cast<std::size_t>(p.origin[0])] + u, y = model.grid[1][static_cast<std::size_t>(p.origin[1])] + v;
                    f(rigid, static_cast<Eigen::Index>(q)) += force, f(rigid + 1, static_cast<Eigen::Index>(q)) += force * x, f(rigid + 2, static_cast<Eigen::Index>(q)) += force * y;
                }
    }
    if (ground)
        for (std::size_t q = 0; q < loads.size(); ++q) {
            const auto c = static_cast<Eigen::Index>(q);
            f(rigid, c) -= loads[q].weight, f(rigid + 1, c) -= loads[q].moment[0], f(rigid + 2, c) -= loads[q].moment[1];
        }
    Eigen::SparseMatrix<double> stiffness(count, count);
    stiffness.setFromTriplets(entries.begin(), entries.end());
    Eigen::SimplicialLDLT<Eigen::SparseMatrix<double>> factor(stiffness);
    if (factor.info() != Eigen::Success) return {};
    const Eigen::MatrixXd d = factor.solve(f);
    if (!d.allFinite()) return {};

    std::vector<std::vector<Field>> out;
    for (std::size_t q = 0; q < loads.size(); ++q) {
        auto& all = out.emplace_back();
        for (std::size_t k = 0; k < model.panels.size(); ++k) {
            const Panel& p = model.panels[k];
            Field field;
            const int nu = p.cellsU, nv = p.cellsV;
            const auto node = [&](int i, int j) { return static_cast<std::size_t>(j * (nu + 1) + i); };
            field.nodes.resize(dofs[k].size());
            std::vector<double> reaction(dofs[k].size(), 0);
            std::vector<int> used(dofs[k].size(), 0);
            for (int j = 0; j <= nv; ++j)
                for (int i = 0; i <= nu; ++i) {
                    auto& n = field.nodes[node(i, j)];
                    n.u = length(p, p.axisU, i), n.v = length(p, p.axisV, j);
                    if (const Term t = dofs[k][node(i, j)][0]; t.dof >= 0) n.w = d(t.dof, static_cast<Eigen::Index>(q));
                }
            for (int j = 0; j < nv; ++j)
                for (int i = 0; i < nu; ++i) {
                    const auto& e = elements[k][static_cast<std::size_t>(j * nu + i)];
                    const double u = (length(p, p.axisU, i) + length(p, p.axisU, i + 1)) / 2, v = (length(p, p.axisV, j) + length(p, p.axisV, j + 1)) / 2;
                    const double pressure = loads[q].pressure(k, u, v);
                    std::array<double, 12> own{};
                    for (std::size_t c = 0; c < 4; ++c)
                        for (std::size_t r = 0; r < 3; ++r)
                            if (const Term t = dofs[k][node(i + kCorners[c][0], j + kCorners[c][1])][r]; t.dof >= 0) own[3 * c + r] = t.weight * d(t.dof, static_cast<Eigen::Index>(q));
                    for (std::size_t c = 0; c < 4; ++c) {
                        const std::size_t at = node(i + kCorners[c][0], j + kCorners[c][1]);
                        double m[3] = {0, 0, 0}, held = -e.load[3 * c] * pressure;
                        for (std::size_t s = 0; s < 12; ++s) {
                            for (std::size_t r = 0; r < 3; ++r) m[r] += e.moments[c][r][s] * own[s];
                            held += e.stiffness[12 * (3 * c) + s] * own[s];
                        }
                        field.nodes[at].mu += m[0], field.nodes[at].mv += m[1], field.nodes[at].muv += m[2];
                        ++used[at], reaction[at] += held;
                    }
                }
            for (std::size_t n = 0; n < used.size(); ++n) field.nodes[n].mu /= used[n], field.nodes[n].mv /= used[n], field.nodes[n].muv /= used[n];
            if (p.spring > 0)
                for (int j = 0; j <= nv; ++j)
                    for (int i = 0; i <= nu; ++i) {
                        const auto c = static_cast<Eigen::Index>(q);
                        const double x = model.grid[0][static_cast<std::size_t>(p.origin[0] + i)], y = model.grid[1][static_cast<std::size_t>(p.origin[1] + j)];
                        const double w = field.nodes[node(i, j)].w + d(rigid, c) + d(rigid + 1, c) * x + d(rigid + 2, c) * y;
                        field.soil.push_back(-p.spring * w);
                        // A mola também puxa o nó da aresta.
                        const auto half = [&](int axis, int cells, int at) {
                            return ((at < cells ? length(p, axis, at + 1) : length(p, axis, at)) - (at > 0 ? length(p, axis, at - 1) : length(p, axis, at))) / 2;
                        };
                        reaction[node(i, j)] += p.spring * w * half(p.axisU, nu, i) * half(p.axisV, nv, j);
                    }
            for (int side = 0; side < 4; ++side) {
                if (!p.held[static_cast<std::size_t>(side)]) continue;
                const bool alongU = side % 2 == 0;
                const int cells = alongU ? nu : nv, axis = alongU ? p.axisU : p.axisV;
                auto& edge = field.edge[static_cast<std::size_t>(side)];
                edge.assign(static_cast<std::size_t>(cells) + 1, 0);
                for (int i = 0; i <= cells; ++i) {
                    const std::size_t at = alongU ? node(i, side == 0 ? 0 : nv) : node(side == 1 ? nu : 0, i);
                    const double width = (length(p, axis, std::min(i + 1, cells)) - length(p, axis, std::max(i - 1, 0))) / 2;
                    // O apoio segura a placa com reaction; ela faz o contrário nele.
                    edge[static_cast<std::size_t>(i)] = -reaction[at] / width;
                }
                edge.front() = edge[1], edge.back() = edge[static_cast<std::size_t>(cells) - 1];
                for (int i = 0; i < cells; ++i)
                    field.total[static_cast<std::size_t>(side)] += (edge[static_cast<std::size_t>(i)] + edge[static_cast<std::size_t>(i) + 1]) / 2 * (length(p, axis, i + 1) - length(p, axis, i));
            }
            all.push_back(std::move(field));
        }
    }
    return out;
}
}
