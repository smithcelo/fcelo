// Barras, malha e montagem do sistema de equações.
#include "core/solver/Internal.h"
#include "core/solver/Joints.h"
#include "core/solver/Solver.h"

#include <Eigen/Dense>
#include <Eigen/SparseCholesky>

#include <algorithm>
#include <cmath>
#include <functional>

namespace viga::solver {
std::array<double, 16> elementStiffness(double ei, double L) {
    const double a = 12 * ei / (L * L * L), b = 6 * ei / (L * L), c = 4 * ei / L, d = 2 * ei / L;
    return {a,  b,  -a, b,
            b,  c,  -b, d,
            -a, -b, a,  -b,
            b,  d,  -b, c};
}
}

namespace viga::solver::detail {
using model::ElementId;
using model::LoadDirection;
using model::LoadType;
using model::NodeId;
using model::Point;
using model::StructuralModel;

// Barras em ordem de X (e de Y nas verticais).
std::vector<ElementId> ordered(const StructuralModel& m) {
    std::vector<ElementId> ids;
    for (const auto& [id, e] : m.elements()) ids.push_back(id);
    std::stable_sort(ids.begin(), ids.end(), [&m](ElementId a, ElementId b) {
        const Point p = m.position(m.elements().at(a).start), q = m.position(m.elements().at(b).start);
        return p.x != q.x ? p.x < q.x : p.y < q.y;
    });
    return ids;
}

std::string list(const std::vector<int>& ids, const char* prefix) {
    std::string out;
    for (int id : ids) out += (out.empty() ? "" : ", ") + std::string(prefix) + std::to_string(id);
    return out;
}

// Componentes (t, n) nos eixos locais de um valor dado na direção da carga.
std::pair<double, double> local(LoadDirection direction, double value, double c, double s) {
    switch (direction) {
    case LoadDirection::Y: return {value * s, value * c};
    case LoadDirection::X: return {value * c, -value * s};
    case LoadDirection::Local: return {0, value};
    case LoadDirection::ProjectedY: return {value * std::abs(c) * s, value * std::abs(c) * c};
    case LoadDirection::Depth: break;  // fora do plano: só no cálculo 3D
    }
    return {0, 0};
}

// Forças nodais equivalentes: linear para o axial, Hermite para a flexão.
Vector6 equivalent(const Bar& bar) {
    const auto& loads = bar.loads;
    const double L = bar.length;
    Vector6 f = Vector6::Zero();
    f(3) = bar.ea * bar.strain, f(0) = -f(3);
    const auto force = [&](double x, double t, double n) {
        const double s = x / L;
        f(0) += t * (1 - s);
        f(3) += t * s;
        f(1) += n * (1 - 3 * s * s + 2 * s * s * s);
        f(2) += n * L * (s - 2 * s * s + s * s * s);
        f(4) += n * (3 * s * s - 2 * s * s * s);
        f(5) += n * L * (s * s * s - s * s);
    };
    for (const auto& p : loads.forces) force(p.a, p.t, p.n);
    for (const auto& p : loads.moments) {  // trabalho do momento: derivada das funções de forma
        const double s = p.a / L;
        f(1) += p.m * (6 * s * s - 6 * s) / L;
        f(2) += p.m * (1 - 4 * s + 3 * s * s);
        f(4) += p.m * (6 * s - 6 * s * s) / L;
        f(5) += p.m * (3 * s * s - 2 * s);
    }
    // Gauss com três pontos: exato para carga linear vezes forma cúbica.
    const double g = std::sqrt(0.6);
    const double points[] = {-g, 0, g}, weights[] = {5.0 / 9, 8.0 / 9, 5.0 / 9};
    for (const auto& u : loads.spread) {
        const double half = (u.b - u.a) / 2;
        for (int i = 0; i < 3; ++i) {
            const double r = (points[i] + 1) / 2, x = u.a + (u.b - u.a) * r, w = weights[i] * half;
            force(x, w * (u.pa + (u.pb - u.pa) * r), w * (u.qa + (u.qb - u.qa) * r));
        }
    }
    return f;
}

Matrix6 stiffness(double ea, double ei, double L) {
    Matrix6 k = Matrix6::Zero();
    const double a = ea / L;
    k(0, 0) = k(3, 3) = a;
    k(0, 3) = k(3, 0) = -a;
    const auto bending = elementStiffness(ei, L);
    const int map[] = {1, 2, 4, 5};
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) k(map[i], map[j]) = bending[4 * i + j];
    return k;
}

// Nós que precisam de uma trava horizontal fictícia: trechos sem apoio em X cujas
// cargas não têm resultante horizontal (o movimento de translação não é excitado).
std::set<NodeId> horizontalAnchors(const StructuralModel& m, const std::map<ElementId, Member>& members,
                                   const std::map<NodeId, NodeLoad>& nodal, double total) {
    std::map<NodeId, NodeId> parent;
    const std::function<NodeId(NodeId)> root = [&](NodeId n) {
        return parent.at(n) == n ? n : parent[n] = root(parent.at(n));
    };
    for (const auto& [id, e] : members) {
        parent.emplace(e.start, e.start);
        parent.emplace(e.end, e.end);
        parent[root(e.start)] = root(e.end);
    }
    std::map<NodeId, double> resultant;
    std::set<NodeId> held;
    std::map<NodeId, NodeId> chosen;
    for (const auto& [node, up] : parent) {
        const NodeId r = root(node);
        resultant[r] += nodal.count(node) ? nodal.at(node).x : 0;
        if (m.supports().count(node) && m.supports().at(node).ux) held.insert(r);
        if (!chosen.count(r) || (m.supports().count(node) && !m.supports().count(chosen.at(r)))) chosen[r] = node;
    }
    for (const auto& [id, e] : members) {
        const NodeId r = root(e.start);
        for (const auto& p : e.loads.forces) resultant[r] += p.t * e.c - p.n * e.s;
        for (const auto& u : e.loads.spread)
            resultant[r] += ((u.pa + u.pb) * e.c - (u.qa + u.qb) * e.s) / 2 * (u.b - u.a);
    }
    std::set<NodeId> out;
    for (const auto& [r, node] : chosen)
        if (!held.count(r) && std::abs(resultant[r]) <= 1e-9 * std::max(total, 1.0)) out.insert(node);
    return out;
}

// Mecanismo: existe movimento sem deformar nenhuma barra. Cada barra é um corpo
// rígido ligado aos nós nas direções não liberadas. A verificação só usa a
// geometria, portanto não depende de E, A, I nem de arredondamentos da rigidez.
std::string mechanism(const StructuralModel& m, const std::map<ElementId, Member>& members,
                      const std::set<NodeId>& anchors) {
    std::vector<NodeId> nodes;  // somente nós ligados a barras
    std::set<NodeId> seen;
    for (ElementId id : ordered(m))
        for (NodeId node : {members.at(id).start, members.at(id).end})
            if (seen.insert(node).second) nodes.push_back(node);
    const int bars = static_cast<int>(members.size()), points = static_cast<int>(nodes.size());
    std::map<NodeId, int> at;
    for (int i = 0; i < points; ++i) at[nodes[i]] = 3 * bars + 3 * i;
    const Point origin = m.position(nodes.front());
    double span = 0;
    for (NodeId node : nodes)
        span = std::max(span, std::hypot(m.position(node).x - origin.x, m.position(node).y - origin.y));

    std::vector<Eigen::RowVectorXd> rows;
    const int size = 3 * (bars + points);
    const auto row = [&] { return Eigen::RowVectorXd::Zero(size).eval(); };
    int bar = 0;
    for (const auto& [id, e] : members) {
        const Point ref = m.position(e.start);
        for (int side = 0; side < 2; ++side) {
            const NodeId node = side ? e.end : e.start;
            const Point p = m.position(node);
            const double dx = (p.x - ref.x) / span, dy = (p.y - ref.y) / span;
            const auto released = [&](int k) { return (e.release[side] & (1u << k)) != 0; };
            // Movimento relativo barra - nó, projetado em um eixo local.
            const auto along = [&](double ax, double ay) {
                auto r = row();
                r(3 * bar) = ax, r(3 * bar + 1) = ay, r(3 * bar + 2) = -ax * dy + ay * dx;
                r(at[node]) = -ax, r(at[node] + 1) = -ay;
                rows.push_back(r);
            };
            if (!released(0)) along(e.c, e.s);
            if (!released(1)) along(-e.s, e.c);
            if (!released(2)) {
                auto r = row();
                r(3 * bar + 2) = 1, r(at[node] + 2) = -1;
                rows.push_back(r);
            }
        }
        ++bar;
    }
    for (NodeId node : nodes) {
        const model::Support s = m.supports().count(node) ? m.supports().at(node) : model::Support{};
        const bool held[] = {s.ux || anchors.count(node) > 0, s.uy, s.rz};
        for (int k = 0; k < 3; ++k)
            if (held[k]) {
                auto r = row();
                r(at[node] + k) = 1;
                rows.push_back(r);
            }
    }
    Eigen::MatrixXd c = Eigen::MatrixXd::Zero(std::max<std::size_t>(rows.size(), 1), size);
    for (std::size_t i = 0; i < rows.size(); ++i) c.row(i) = rows[i];
    // Atalho: se CᵀC é claramente positiva definida, não há movimento livre. A
    // decomposição densa, muito mais lenta, só é feita quando há dúvida.
    const Sparse sparse = c.sparseView();
    const Eigen::SimplicialLDLT<Sparse> normal(Sparse(sparse.transpose() * sparse));
    if (normal.info() == Eigen::Success &&
        normal.vectorD().minCoeff() > 1e-9 * std::max(1.0, normal.vectorD().maxCoeff()))
        return "";
    Eigen::FullPivLU<Eigen::MatrixXd> lu(c);
    lu.setThreshold(1e-10);
    if (lu.dimensionOfKernel() == 0) return "";
    const Eigen::MatrixXd modes = lu.kernel();
    std::vector<int> moving, floating;
    bar = 0;
    for (const auto& [id, e] : members) {
        if (modes.middleRows(3 * bar, 3).norm() > 1e-8) moving.push_back(id);
        ++bar;
    }
    for (NodeId node : nodes)  // o giro solto de um nó articulado não é mecanismo
        if (modes.middleRows(at[node], 2).norm() > 1e-8) floating.push_back(node);
    if (!moving.empty()) return m.elementNames(moving);
    return list(floating, "N");
}

std::vector<std::string> preconditions(const StructuralModel& m) {
    std::vector<std::string> errors = m.diagnose();
    if (m.elements().empty()) {
        errors.push_back("Não há elementos para calcular.");
        return errors;
    }
    std::vector<int> noMaterial, noSection;
    for (const auto& [id, e] : m.elements()) {
        if (!m.materials().count(e.material)) noMaterial.push_back(id);
        if (!m.sections().count(e.section)) noSection.push_back(id);
    }
    if (!noMaterial.empty()) errors.push_back("Defina o material de: " + m.elementNames(noMaterial) + ".");
    if (!noSection.empty()) errors.push_back("Defina a seção de: " + m.elementNames(noSection) + ".");
    for (NodeId node : m.hinges())
        if (m.supports().count(node) && m.supports().at(node).rz)
            errors.push_back("O nó N" + std::to_string(node) + " tem rótula e um apoio que impede o giro.");
    return errors;
}

double stiffnessFactor(const StructuralModel& m, ElementId id, bool physical) {
    if (!physical) return 1;
    const auto material = m.materials().find(m.elements().at(id).material);
    if (material == m.materials().end() || !model::looksConcrete(material->second)) return 1;
    return m.vertical(id) ? 0.8 : 0.4;
}

std::map<ElementId, Member> buildMembers(const StructuralModel& m, bool physical, bool rigid, const Strain& strain) {
    std::map<ElementId, Member> members;
    const auto ends = barEnds(m, rigid);
    for (const auto& [id, e] : m.elements()) {
        Member& member = members[id];
        if (const auto found = ends.find(id); found != ends.end()) {
            member.rigid = found->second.rigid;
            member.jump[found->second.jumpAtStart ? 0 : 1] = found->second.jump[0];
        }
        const Point t = m.direction(id);
        const double modulus = m.materials().at(e.material).e;
        member.id = id, member.start = e.start, member.end = e.end;
        member.length = m.length(id), member.c = t.x, member.s = t.y;
        member.ea = modulus * m.sections().at(e.section).area;
        member.ei = stiffnessFactor(m, id, physical) * modulus * m.sections().at(e.section).inertia;
        member.strain = model::looksConcrete(m.materials().at(e.material)) ? strain.concrete : strain.other;
        member.release = {e.releaseStart, e.releaseEnd};
        member.spring = {e.springStart, e.springEnd};
        for (int side = 0; side < 2; ++side)
            if (m.hinges().count(side ? e.end : e.start)) member.release[side] |= model::kReleaseMoment;
    }
    for (const auto& [id, load] : m.loads()) {
        if (load.node) continue;
        double total = 0, at = 0;
        for (const auto& seg : load.segments) total += seg.b - seg.a;
        for (const auto& seg : load.segments) {
            Member& e = members.at(seg.element);
            const double a = std::clamp(seg.a, 0.0, e.length), b = std::clamp(seg.b, 0.0, e.length);
            if (load.type == LoadType::PointMoment) {
                e.loads.moments.push_back({a, load.value});
            } else if (load.type == LoadType::PointForce) {
                const auto [t, n] = local(load.direction, load.value, e.c, e.s);
                e.loads.forces.push_back({a, t, n});
                if (load.offset != 0) e.loads.moments.push_back({a, -load.offset * t});
            } else {
                // A intensidade varia linearmente ao longo de toda a carga.
                const auto value = [&](double along) {
                    return total > 0 ? load.value + (load.endValue() - load.value) * along / total : load.value;
                };
                const auto [ta, na] = local(load.direction, value(at), e.c, e.s);
                at += seg.b - seg.a;
                const auto [tb, nb] = local(load.direction, value(at), e.c, e.s);
                if (b > a) e.loads.spread.push_back({a, b, ta, tb, na, nb});
            }
        }
    }
    return members;
}

std::map<NodeId, NodeLoad> nodeLoads(const StructuralModel& m) {
    std::map<NodeId, NodeLoad> nodal;
    for (const auto& [id, load] : m.loads()) {
        if (!load.node) continue;
        NodeLoad& n = nodal[load.node];
        if (load.type == LoadType::PointMoment) n.m += load.value;
        else if (load.direction == LoadDirection::X) n.x += load.value;
        else n.y += load.value;
    }
    return nodal;
}

double loadScale(const std::map<ElementId, Member>& members, const std::map<NodeId, NodeLoad>& nodal) {
    double total = 0;
    for (const auto& [node, load] : nodal) total += std::abs(load.x) + std::abs(load.y) + std::abs(load.m);
    for (const auto& [id, e] : members) {
        for (const auto& p : e.loads.forces) total += std::abs(p.t) + std::abs(p.n);
        for (const auto& p : e.loads.moments) total += std::abs(p.m);
        for (const auto& u : e.loads.spread)
            total += (std::abs(u.pa) + std::abs(u.pb) + std::abs(u.qa) + std::abs(u.qb)) / 2 * (u.b - u.a);
    }
    return total;
}

Mesh buildMesh(const StructuralModel& m, const std::map<ElementId, Member>& members,
               const std::set<NodeId>& anchors, int divisions, const Beds& beds) {
    Mesh mesh;
    const auto ids = ordered(m);
    for (ElementId id : ids)
        for (NodeId node : {members.at(id).start, members.at(id).end})
            if (mesh.index.emplace(node, static_cast<int>(mesh.nodes.size())).second) {
                mesh.nodes.push_back(node);
                mesh.points.push_back(m.position(node));
            }
    for (ElementId id : ids) {
        const Member& e = members.at(id);
        const double L = e.length;
        std::vector<double> cuts = {0, L};
        for (double a : {e.rigid[0], L - e.rigid[1]})
            if (a > model::kCoincidence && a < L - model::kCoincidence) cuts.push_back(a);
        std::sort(cuts.begin(), cuts.end());
        if (divisions > 0) {
            // Pontos onde a carga começa, termina ou se concentra viram divisas.
            std::vector<double> loaded;
            for (const auto& p : e.loads.forces) loaded.push_back(p.a);
            for (const auto& p : e.loads.moments) loaded.push_back(p.a);
            for (const auto& u : e.loads.spread) loaded.insert(loaded.end(), {u.a, u.b});
            std::sort(loaded.begin(), loaded.end());
            for (double a : loaded)
                if (a > model::kCoincidence && a < L - model::kCoincidence &&
                    std::none_of(cuts.begin(), cuts.end(),
                                 [a](double c) { return std::abs(c - a) <= model::kCoincidence; }))
                    cuts.push_back(a);
            const double step = L / divisions;
            const auto marked = cuts;
            for (int i = 1; i < divisions; ++i) {
                const double a = i * step;
                if (std::none_of(marked.begin(), marked.end(),
                                 [a, step](double c) { return std::abs(c - a) < 0.2 * step; }))
                    cuts.push_back(a);
            }
            std::sort(cuts.begin(), cuts.end());
        }
        int previous = mesh.index.at(e.start);
        for (std::size_t i = 0; i + 1 < cuts.size(); ++i) {
            const bool last = i + 2 == cuts.size();
            int next = mesh.index.at(e.end);
            if (!last) {
                next = static_cast<int>(mesh.points.size());
                mesh.points.push_back(m.pointOn(id, cuts[i + 1]));
            }
            Bar bar;
            bar.element = id, bar.s0 = cuts[i], bar.s1 = cuts[i + 1];
            bar.node = {previous, next};
            bar.length = bar.s1 - bar.s0, bar.c = e.c, bar.s = e.s, bar.ea = e.ea, bar.ei = e.ei, bar.strain = e.strain;
            if (bar.s1 <= e.rigid[0] + model::kCoincidence || bar.s0 >= L - e.rigid[1] - model::kCoincidence)
                bar.ea *= kRigid, bar.ei *= kRigid;
            if (i == 0) bar.jump[0] = e.jump[0];
            if (last) bar.jump[1] = e.jump[1];
            const auto here = [&](double a) {
                return a >= bar.s0 - model::kCoincidence && (last || a < bar.s1 - model::kCoincidence);
            };
            const auto local = [&](double a) { return std::clamp(a - bar.s0, 0.0, bar.length); };
            for (const auto& p : e.loads.forces)
                if (here(p.a)) bar.loads.forces.push_back({local(p.a), p.t, p.n});
            for (const auto& p : e.loads.moments)
                if (here(p.a)) bar.loads.moments.push_back({local(p.a), p.m});
            for (const auto& u : e.loads.spread) {
                const double a = std::max(u.a, bar.s0), b = std::min(u.b, bar.s1);
                if (b - a <= model::kCoincidence / 10) continue;
                const auto at = [&](double va, double vb, double x) { return va + (vb - va) * (x - u.a) / (u.b - u.a); };
                bar.loads.spread.push_back({local(a), local(b), at(u.pa, u.pb, a), at(u.pa, u.pb, b),
                                            at(u.qa, u.qb, a), at(u.qa, u.qb, b)});
            }
            mesh.bars.push_back(std::move(bar));
            previous = next;
        }
    }

    // Graus de liberdade: três por nó e um próprio para cada ligação liberada ou mola.
    mesh.dofs = 3 * static_cast<int>(mesh.points.size());
    for (auto& bar : mesh.bars) {
        const Member& e = members.at(bar.element);
        for (int side = 0; side < 2; ++side) {
            const bool atEnd = side ? std::abs(bar.s1 - e.length) <= model::kCoincidence : bar.s0 == 0;
            if (!atEnd) continue;
            for (int k = 0; k < 3; ++k) {
                const bool released = (e.release[side] & (1u << k)) != 0;
                const bool sprung = k == 2 && !released && e.spring[side] > 0;
                if (!released && !sprung) continue;
                bar.own[3 * side + k] = mesh.dofs++;
                if (sprung) mesh.springs.push_back({3 * bar.node[side] + 2, bar.own[3 * side + k], e.spring[side]});
            }
        }
    }
    mesh.fixed.assign(mesh.dofs, false);
    for (NodeId node : mesh.nodes) {
        const model::Support s = m.supports().count(node) ? m.supports().at(node) : model::Support{};
        const int i = 3 * mesh.index.at(node);
        if (s.ux || anchors.count(node)) mesh.fixed[i] = true;
        if (s.uy) mesh.fixed[i + 1] = true;
        if (s.rz) mesh.fixed[i + 2] = true;
    }
    // Sapata sobre solo elástico: a trava vira uma mola até um grau fixo, o chão.
    for (const auto& [node, soil] : m.soilSprings()) {
        const auto at = mesh.index.find(node);
        if (at == mesh.index.end()) continue;
        for (const auto& [k, stiffness] : {std::pair{1, soil.vertical}, std::pair{2, soil.aboutY}}) {
            const int dof = 3 * at->second + k;
            if (!mesh.fixed[dof]) continue;
            mesh.fixed[dof] = false;
            mesh.fixed.push_back(true);
            mesh.springs.push_back({dof, mesh.dofs, stiffness});
            mesh.ground[dof] = mesh.dofs++;
        }
    }
    for (const auto& bed : beds ? *beds : std::vector<foundations::Bed>{}) {
        std::vector<int> dofs;
        for (const NodeId node : bed.nodes) {
            const auto at = mesh.index.find(node);
            // No plano, o giro é o do desenho: anti-horário, ao contrário do Y interno do 3D.
            const int v = at == mesh.index.end() ? -1 : 3 * at->second + 1;
            dofs.push_back(v >= 0 && mesh.fixed[static_cast<std::size_t>(v)] ? v : -1);
            dofs.push_back(-1);
            dofs.push_back(v >= 0 && mesh.fixed[static_cast<std::size_t>(v) + 1] ? v + 1 : -1);
        }
        std::vector<Coupling> terms;
        couple(bed, dofs, mesh.dofs, [&](int dof, int floor) {
            mesh.fixed[static_cast<std::size_t>(dof)] = false;
            mesh.fixed.push_back(true);
            mesh.ground[dof] = floor;
        }, terms);
        for (auto& t : terms) {
            const auto turned = [&](int dof) {
                for (std::size_t i = 2; i < dofs.size(); i += 3)
                    if (dofs[i] >= 0 && (dof == dofs[i] || dof == mesh.ground.at(dofs[i]))) return true;
                return false;
            };
            if (turned(t.a) != turned(t.b)) t.k = -t.k;
            mesh.beds.push_back(t);
        }
    }
    return mesh;
}

void couple(const foundations::Bed& bed, const std::vector<int>& dofs, int& next, const std::function<void(int, int)>& hold,
            std::vector<Coupling>& out) {
    std::vector<bool> use;
    for (int dof : dofs) use.push_back(dof >= 0);
    // A flexibilidade está em (w, dw/dX, dw/dY); os graus, em (z, giro X, giro Y): w = −z, dw/dX = +giro
    // Y e dw/dY = −giro X, pela mão direita.
    std::vector<bool> kept(use.size());
    std::vector<int> of(use.size());
    for (std::size_t i = 0; i < use.size(); i += 3) {
        const std::size_t order[] = {i, i + 2, i + 1};  // linha da flexibilidade -> grau
        for (std::size_t k = 0; k < 3; ++k) kept[i + k] = use[order[k]], of[i + k] = dofs[order[k]];
    }
    const auto k = foundations::bedStiffness(bed, kept);
    if (k.empty()) return;
    std::vector<std::pair<int, double>> own;  // grau e sinal
    for (std::size_t i = 0; i < kept.size(); ++i)
        if (kept[i]) own.push_back({of[i], i % 3 == 1 ? 1.0 : -1.0});
    std::vector<int> floors;
    for (const auto& [dof, sign] : own) floors.push_back(next), hold(dof, next++);
    for (std::size_t i = 0; i < own.size(); ++i)
        for (std::size_t j = 0; j < own.size(); ++j) {
            const double v = own[i].second * own[j].second * k[i * own.size() + j];
            out.push_back({own[i].first, own[j].first, v}), out.push_back({floors[i], floors[j], v});
            out.push_back({own[i].first, floors[j], -v}), out.push_back({floors[i], own[j].first, -v});
        }
}

void applyGeometry(Mesh& mesh) {
    for (auto& bar : mesh.bars) {
        const Point a = mesh.points[bar.node[0]], b = mesh.points[bar.node[1]];
        bar.length = std::hypot(b.x - a.x, b.y - a.y);
        bar.c = (b.x - a.x) / bar.length;
        bar.s = (b.y - a.y) / bar.length;
    }
}

Rows rows(const Bar& bar) {
    Rows out;
    for (int i = 0; i < 6; ++i) {
        if (bar.own[i] >= 0) {
            out[i] = {{bar.own[i], 1}};
            continue;
        }
        const int base = 3 * bar.node[i / 3];
        if (i % 3 == 0) out[i] = {{base, bar.c}, {base + 1, bar.s}};
        else if (i % 3 == 1) out[i] = {{base, -bar.s}, {base + 1, bar.c}};
        else out[i] = {{base + 2, 1}};
        // Ponta fora do prumo do nó: o giro dele também a desloca, e a força faz momento nele.
        if (const double away = bar.jump[static_cast<std::size_t>(i / 3)]; away != 0 && i % 3 < 2)
            out[i].push_back({base + 2, away * (i % 3 == 0 ? bar.s : bar.c)});
    }
    return out;
}

Matrix6 geometric(double axial, double L) {
    Matrix6 k = Matrix6::Zero();
    const double a = 36, b = 3 * L, c = 4 * L * L, d = -L * L;
    const double v[4][4] = {{a, b, -a, b}, {b, c, -b, d}, {-a, -b, a, -b}, {b, d, -b, c}};
    const int map[] = {1, 2, 4, 5};
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) k(map[i], map[j]) = v[i][j] * axial / (30 * L);
    return k;
}

Vector6 localDisplacement(const Rows& r, const Eigen::VectorXd& d) {
    Vector6 out = Vector6::Zero();
    for (int i = 0; i < 6; ++i)
        for (const auto& t : r[i]) out(i) += t.weight * d(t.dof);
    return out;
}

namespace {
void add(std::vector<Eigen::Triplet<double>>& out, const Rows& r, const Matrix6& k) {
    for (int i = 0; i < 6; ++i)
        for (int j = 0; j < 6; ++j) {
            if (k(i, j) == 0) continue;
            for (const auto& a : r[i])
                for (const auto& b : r[j]) out.emplace_back(a.dof, b.dof, a.weight * k(i, j) * b.weight);
        }
}
}

Sparse assembleStiffness(const Mesh& mesh, const std::vector<double>* axial) {
    std::vector<Eigen::Triplet<double>> entries;
    entries.reserve(mesh.bars.size() * 64);
    for (std::size_t i = 0; i < mesh.bars.size(); ++i) {
        const Bar& bar = mesh.bars[i];
        Matrix6 k = stiffness(bar.ea, bar.ei, bar.length);
        if (axial) k += geometric((*axial)[i], bar.length);
        add(entries, rows(bar), k);
    }
    for (const auto& s : mesh.springs) {
        entries.emplace_back(s.a, s.a, s.k);
        entries.emplace_back(s.b, s.b, s.k);
        entries.emplace_back(s.a, s.b, -s.k);
        entries.emplace_back(s.b, s.a, -s.k);
    }
    for (const auto& t : mesh.beds) entries.emplace_back(t.a, t.b, t.k);
    Sparse k(mesh.dofs, mesh.dofs);
    k.setFromTriplets(entries.begin(), entries.end());
    return k;
}

Sparse assembleGeometric(const Mesh& mesh, const std::vector<double>& axial) {
    std::vector<Eigen::Triplet<double>> entries;
    for (std::size_t i = 0; i < mesh.bars.size(); ++i)
        add(entries, rows(mesh.bars[i]), geometric(axial[i], mesh.bars[i].length));
    Sparse k(mesh.dofs, mesh.dofs);
    k.setFromTriplets(entries.begin(), entries.end());
    return k;
}

Eigen::VectorXd assembleLoads(const Mesh& mesh, const std::map<NodeId, NodeLoad>& nodal) {
    Eigen::VectorXd f = Eigen::VectorXd::Zero(mesh.dofs);
    for (const auto& [node, load] : nodal) {
        const int i = 3 * mesh.index.at(node);
        f(i) += load.x;
        f(i + 1) += load.y;
        f(i + 2) += load.m;
    }
    for (const auto& bar : mesh.bars) {
        const Vector6 local = equivalent(bar);
        const Rows r = rows(bar);
        for (int i = 0; i < 6; ++i)
            for (const auto& t : r[i]) f(t.dof) += t.weight * local(i);
    }
    return f;
}

bool freeDofs(const Mesh& mesh, const Sparse& k, const Eigen::VectorXd& f, double total, std::vector<int>& free) {
    free.clear();
    for (int i = 0; i < mesh.dofs; ++i) {
        if (mesh.fixed[i]) continue;
        if (k.coeff(i, i) != 0) free.push_back(i);
        else if (std::abs(f(i)) > 1e-9 * std::max(total, 1.0)) return false;
    }
    return true;
}

Factor::Factor(const Sparse& k, std::vector<int> free) : free_(std::move(free)) {
    const int n = static_cast<int>(free_.size());
    if (!n) return;
    std::vector<int> position(static_cast<std::size_t>(k.rows()), -1);
    for (int i = 0; i < n; ++i) position[static_cast<std::size_t>(free_[static_cast<std::size_t>(i)])] = i;
    // Escala pela diagonal, para que graus diferentes tenham o mesmo peso numérico.
    scale_.resize(n);
    for (int i = 0; i < n; ++i) {
        const int dof = free_[static_cast<std::size_t>(i)];
        const double diagonal = std::abs(k.coeff(dof, dof));
        scale_(i) = diagonal > 0 ? 1 / std::sqrt(diagonal) : 1;
    }
    std::vector<Eigen::Triplet<double>> entries;
    entries.reserve(static_cast<std::size_t>(k.nonZeros()));
    for (int column = 0; column < k.outerSize(); ++column)
        for (Sparse::InnerIterator it(k, column); it; ++it) {
            const int i = position[static_cast<std::size_t>(it.row())], j = position[static_cast<std::size_t>(it.col())];
            if (i >= 0 && j >= 0) entries.emplace_back(i, j, scale_(i) * it.value() * scale_(j));
        }
    reduced_.resize(n, n);
    reduced_.setFromTriplets(entries.begin(), entries.end());
    ldlt_.compute(reduced_);
    factored_ = ldlt_.info() == Eigen::Success;
    positive_ = factored_ && ldlt_.vectorD().minCoeff() > 0;
}

Solution Factor::solve(const Eigen::VectorXd& f) const {
    Solution out;
    const int n = static_cast<int>(free_.size());
    Eigen::VectorXd d = Eigen::VectorXd::Zero(f.size());
    if (!n) {
        out.d = d;
        return out;
    }
    out.positive = positive_;
    if (!factored_) return out;
    Eigen::VectorXd rhs(n);
    for (int i = 0; i < n; ++i) rhs(i) = scale_(i) * f(free_[static_cast<std::size_t>(i)]);
    const Eigen::VectorXd y = ldlt_.solve(rhs);
    if (!y.allFinite() || (reduced_ * y - rhs).norm() > 1e-6 * std::max(rhs.norm(), 1e-30)) return out;
    for (int i = 0; i < n; ++i) d(free_[static_cast<std::size_t>(i)]) = scale_(i) * y(i);
    out.d = d;
    return out;
}

Solution solveSystem(const Sparse& k, const Eigen::VectorXd& f, const std::vector<int>& free) {
    return Factor(k, free).solve(f);
}
}
