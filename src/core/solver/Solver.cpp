#include "core/solver/Solver.h"

#include "core/sections/Shapes.h"

#include <Eigen/Dense>

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <set>

namespace viga::solver {
namespace {
using model::ElementId;
using model::LoadDirection;
using model::LoadType;
using model::NodeId;
using model::Point;
using model::StructuralModel;
using Vector6 = Eigen::Matrix<double, 6, 1>;
using Matrix6 = Eigen::Matrix<double, 6, 6>;

// Cargas no interior de uma barra, já nos eixos locais; a e b desde o início.
struct ElementLoads {
    struct Force { double a, t, n; };                  // axial e transversal
    struct Couple { double a, m; };                    // anti-horário
    struct Spread { double a, b, pa, pb, qa, qb; };    // linear de a até b
    std::vector<Force> forces;
    std::vector<Couple> moments;
    std::vector<Spread> spread;
};

struct NodeLoad { double x = 0, y = 0, m = 0; };

struct Member {
    ElementId id = 0;
    NodeId start = 0, end = 0;
    double length = 0, c = 1, s = 0, ea = 0, ei = 0;
    ElementLoads loads;
    std::vector<int> released;  // graus locais liberados (0 a 5)
    Matrix6 k, condensed, T;
    Vector6 f, condensedF;
};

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
    }
    return {0, 0};
}

void collectLoads(const StructuralModel& m, std::map<ElementId, Member>& members,
                  std::map<NodeId, NodeLoad>& nodal) {
    for (const auto& [id, load] : m.loads()) {
        if (load.node) {
            NodeLoad& n = nodal[load.node];
            if (load.type == LoadType::PointMoment) n.m += load.value;
            else if (load.direction == LoadDirection::X) n.x += load.value;
            else n.y += load.value;
            continue;
        }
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
}

// Forças nodais equivalentes: linear para o axial, Hermite para a flexão.
Vector6 equivalent(const ElementLoads& loads, double L) {
    Vector6 f = Vector6::Zero();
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

// Elimina os graus liberados: neles a força na extremidade é nula.
bool condense(Member& e) {
    e.condensed = e.k;
    e.condensedF = e.f;
    const int r = static_cast<int>(e.released.size());
    if (!r) return true;
    Eigen::MatrixXd krr(r, r), krc(r, 6);
    Eigen::VectorXd fr(r);
    for (int i = 0; i < r; ++i) {
        fr(i) = e.f(e.released[i]);
        krc.row(i) = e.k.row(e.released[i]);
        for (int j = 0; j < r; ++j) krr(i, j) = e.k(e.released[i], e.released[j]);
    }
    Eigen::FullPivLU<Eigen::MatrixXd> lu(krr);
    lu.setThreshold(1e-10);
    if (!lu.isInvertible()) return false;
    e.condensed -= krc.transpose() * lu.solve(krc);
    e.condensedF -= krc.transpose() * lu.solve(fr);
    for (int i : e.released) {
        e.condensed.row(i).setZero();
        e.condensed.col(i).setZero();
        e.condensedF(i) = 0;
    }
    return true;
}

// Deslocamentos locais completos, recuperando os graus liberados.
Vector6 expand(const Member& e, Vector6 d) {
    const int r = static_cast<int>(e.released.size());
    if (!r) return d;
    for (int i : e.released) d(i) = 0;
    Eigen::MatrixXd krr(r, r);
    Eigen::VectorXd rhs(r);
    for (int i = 0; i < r; ++i) {
        rhs(i) = e.f(e.released[i]) - e.k.row(e.released[i]).dot(d);
        for (int j = 0; j < r; ++j) krr(i, j) = e.k(e.released[i], e.released[j]);
    }
    const Eigen::VectorXd x = krr.fullPivLu().solve(rhs);
    for (int i = 0; i < r; ++i) d(e.released[i]) = x(i);
    return d;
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
                      const std::vector<NodeId>& nodes, const std::set<NodeId>& anchors) {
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
            const auto released = [&](int k) {
                return std::find(e.released.begin(), e.released.end(), 3 * side + k) != e.released.end();
            };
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
    if (!moving.empty()) return list(moving, "E");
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
    if (!noMaterial.empty()) errors.push_back("Defina o material de: " + list(noMaterial, "E") + ".");
    if (!noSection.empty()) errors.push_back("Defina a seção de: " + list(noSection, "E") + ".");
    for (NodeId node : m.hinges())
        if (m.supports().count(node) && m.supports().at(node).rz)
            errors.push_back("O nó N" + std::to_string(node) + " tem rótula e um apoio que impede o giro.");
    return errors;
}

// Percorre a barra a partir das forças e deslocamentos na extremidade inicial.
void recover(std::vector<Piece>& out, const Member& e, Point start, const Vector6& d, const Vector6& end) {
    std::set<double> cuts = {0, e.length};
    for (const auto& p : e.loads.forces) cuts.insert(p.a);
    for (const auto& p : e.loads.moments) cuts.insert(p.a);
    for (const auto& u : e.loads.spread) cuts.insert({u.a, u.b});
    double n = -end(0), v = end(1), m = -end(2), u = d(0), w = d(1), th = d(2);
    for (auto at = cuts.begin(); std::next(at) != cuts.end(); ++at) {
        const double a = *at, b = *std::next(at), h = b - a;
        for (const auto& p : e.loads.forces)
            if (p.a == a) v += p.n, n -= p.t;
        for (const auto& p : e.loads.moments)
            if (p.a == a) m -= p.m;  // momento anti-horário: salto para baixo
        if (h <= model::kCoincidence / 10) continue;
        Piece piece{e.id, start.x + e.c * a, start.x + e.c * b, a, b, start.x, start.y, e.c, e.s};
        for (const auto& s : e.loads.spread) {
            if (s.a > a + h / 2 || a + h / 2 > s.b) continue;
            const double span = s.b - s.a;
            const double dp = (s.pb - s.pa) / span, dq = (s.qb - s.qa) / span;
            piece.p += s.pa + dp * (a - s.a);
            piece.dp += dp;
            piece.q += s.qa + dq * (a - s.a);
            piece.dq += dq;
        }
        piece.n0 = n, piece.v0 = v, piece.m0 = m, piece.u0 = u, piece.w0 = w, piece.th0 = th;
        piece.ea = e.ea, piece.ei = e.ei;
        out.push_back(piece);
        n = piece.axial(b), v = piece.shear(b), m = piece.moment(b);
        u = piece.axialDisplacement(b), w = piece.deflection(b), th = piece.rotation(b);
    }
}

// Maior e menor valor de um polinômio ao longo dos trechos.
class Range {
public:
    Range(Extreme& max, Extreme& min, double zero) : max_(max), min_(min), zero_(zero) {}
    void add(const Piece& p, const std::array<double, 6>& c) {
        std::array<double, 6> d{};
        for (int i = 1; i < 6; ++i) d[i - 1] = i * c[i];
        const double h = p.s1 - p.s0;
        std::vector<double> at = {0, h};
        for (double r : roots(d, h)) at.push_back(r);
        for (double r : at) {
            double value = evaluate(c, r);
            if (std::abs(value) < zero_) value = 0;
            const double s = p.s0 + r;
            const Extreme found{value, p.ox + p.cx * s, p.element, s, p.oy + p.cy * s};
            if (first_ || value > max_.value + zero_) max_ = found;
            if (first_ || value < min_.value - zero_) min_ = found;
            first_ = false;
        }
    }
    bool empty() const { return first_; }

private:
    Extreme& max_;
    Extreme& min_;
    double zero_;
    bool first_ = true;
};

void extremes(Results& r, const StructuralModel& m, double forceScale) {
    // Resíduos de arredondamento não contam como esforço.
    const double zero = 1e-9 * forceScale;
    double deflection = 0, rotation = 0;
    for (auto& p : r.pieces) {
        for (double* v : {&p.n0, &p.v0, &p.m0})
            if (std::abs(*v) < zero) *v = 0;
        deflection = std::max({deflection, std::abs(p.deflection(p.s0)), std::abs(p.deflection(p.s1))});
        rotation = std::max({rotation, std::abs(p.rotation(p.s0)), std::abs(p.rotation(p.s1))});
    }
    Range axial(r.maxAxial, r.minAxial, zero), shear(r.maxShear, r.minShear, zero),
        moment(r.maxMoment, r.minMoment, zero), turn(r.maxRotation, r.minRotation, 1e-9 * rotation),
        sag(r.maxDeflection, r.minDeflection, 1e-9 * deflection);
    Extreme maxStress, minStress;
    std::vector<int> skipped;
    bool first = true;
    for (const auto& p : r.pieces) {
        axial.add(p, p.polynomial(Quantity::Axial));
        shear.add(p, p.polynomial(Quantity::Shear));
        moment.add(p, p.polynomial(Quantity::Moment));
        turn.add(p, p.polynomial(Quantity::Rotation));
        sag.add(p, p.polynomial(Quantity::Deflection));

        // Tensão normal nas duas fibras: N/A -+ M·y/I.
        const auto& section = m.sections().at(m.elements().at(p.element).section);
        const auto shape = section.shape == "custom" || section.shape == "l"
                               ? std::nullopt
                               : sections::compute(section.shape, section.dimensions);
        if (!shape) {
            skipped.push_back(p.element);
            continue;
        }
        const auto n = p.polynomial(Quantity::Axial), bending = p.polynomial(Quantity::Moment);
        for (double arm : {-shape->top, shape->bottom}) {
            std::array<double, 6> stress{};
            for (int i = 0; i < 6; ++i) stress[i] = n[i] / section.area + bending[i] * arm / section.inertia;
            Extreme high, low;
            Range range(high, low, 1e-9 * forceScale / section.area);
            range.add(p, stress);
            if (first || high.value > maxStress.value) maxStress = high;
            if (first || low.value < minStress.value) minStress = low;
            first = false;
        }
    }
    if (!first) r.maxStress = maxStress, r.minStress = minStress;
    if (!skipped.empty()) {
        std::sort(skipped.begin(), skipped.end());
        skipped.erase(std::unique(skipped.begin(), skipped.end()), skipped.end());
        r.notes.push_back("Tensões normais não calculadas em " + list(skipped, "E") +
                          ": seção personalizada ou cantoneira.");
    }
}
}

std::array<double, 16> elementStiffness(double ei, double L) {
    const double a = 12 * ei / (L * L * L), b = 6 * ei / (L * L), c = 4 * ei / L, d = 2 * ei / L;
    return {a,  b,  -a, b,
            b,  c,  -b, d,
            -a, -b, a,  -b,
            b,  d,  -b, c};
}

Analysis analyze(const StructuralModel& m) {
    Analysis out;
    out.errors = preconditions(m);
    if (!out.errors.empty()) return out;

    // Numeração dos graus de liberdade, da esquerda para a direita.
    const auto ids = ordered(m);
    std::map<NodeId, int> dof;  // u em dof, v em dof+1, rotação em dof+2
    std::vector<NodeId> nodes;  // somente nós ligados a barras
    std::map<ElementId, Member> members;
    for (ElementId id : ids) {
        const auto& e = m.elements().at(id);
        for (NodeId node : {e.start, e.end})
            if (dof.emplace(node, 3 * static_cast<int>(nodes.size())).second) nodes.push_back(node);
        Member& member = members[id];
        const Point t = m.direction(id);
        const double modulus = m.materials().at(e.material).e;
        member.id = id, member.start = e.start, member.end = e.end;
        member.length = m.length(id), member.c = t.x, member.s = t.y;
        member.ea = modulus * m.sections().at(e.section).area;
        member.ei = modulus * m.sections().at(e.section).inertia;
        for (int side = 0; side < 2; ++side) {
            unsigned release = side ? e.releaseEnd : e.releaseStart;
            if (m.hinges().count(side ? e.end : e.start)) release |= model::kReleaseMoment;
            for (int k = 0; k < 3; ++k)
                if (release & (1u << k)) member.released.push_back(3 * side + k);
        }
    }
    const int count = 3 * static_cast<int>(nodes.size());

    std::map<NodeId, NodeLoad> nodal;
    collectLoads(m, members, nodal);
    double total = 0;  // ordem de grandeza das cargas, para tratar arredondamentos
    for (const auto& [node, load] : nodal) total += std::abs(load.x) + std::abs(load.y) + std::abs(load.m);
    for (const auto& [id, e] : members) {
        for (const auto& p : e.loads.forces) total += std::abs(p.t) + std::abs(p.n);
        for (const auto& p : e.loads.moments) total += std::abs(p.m);
        for (const auto& u : e.loads.spread)
            total += (std::abs(u.pa) + std::abs(u.pb) + std::abs(u.qa) + std::abs(u.qb)) / 2 * (u.b - u.a);
    }

    const auto anchors = horizontalAnchors(m, members, nodal, total);
    const auto unstable = [&](const std::string& who) {
        out.errors.push_back("Estrutura instável (mecanismo): " + who +
                             " pode(m) se mover sem deformar. Acrescente apoios ou retire rótulas e liberações.");
    };
    if (const auto loose = mechanism(m, members, nodes, anchors); !loose.empty()) {
        unstable(loose);
        return out;
    }

    Eigen::MatrixXd K = Eigen::MatrixXd::Zero(count, count);
    Eigen::VectorXd F = Eigen::VectorXd::Zero(count);
    for (const auto& [node, load] : nodal) {
        F(dof.at(node)) += load.x;
        F(dof.at(node) + 1) += load.y;
        F(dof.at(node) + 2) += load.m;
    }
    const auto degrees = [&](const Member& e) {
        const int a = dof.at(e.start), b = dof.at(e.end);
        return std::array<int, 6>{a, a + 1, a + 2, b, b + 1, b + 2};
    };
    for (auto& [id, e] : members) {
        e.k = stiffness(e.ea, e.ei, e.length);
        e.f = equivalent(e.loads, e.length);
        e.T = Matrix6::Zero();
        for (int i = 0; i < 6; i += 3) {
            e.T(i, i) = e.T(i + 1, i + 1) = e.c;
            e.T(i, i + 1) = e.s;
            e.T(i + 1, i) = -e.s;
            e.T(i + 2, i + 2) = 1;
        }
        if (!condense(e)) {
            unstable("E" + std::to_string(id));
            return out;
        }
        const Matrix6 k = e.T.transpose() * e.condensed * e.T;
        const Vector6 f = e.T.transpose() * e.condensedF;
        const auto d = degrees(e);
        for (int i = 0; i < 6; ++i) {
            F(d[i]) += f(i);
            for (int j = 0; j < 6; ++j) K(d[i], d[j]) += k(i, j);
        }
    }

    // Condições de contorno: graus restringidos ficam com deslocamento zero.
    std::vector<bool> fixed(count, false);
    for (NodeId node : nodes) {
        const model::Support s = m.supports().count(node) ? m.supports().at(node) : model::Support{};
        const int i = dof.at(node);
        if (s.ux || anchors.count(node)) fixed[i] = true;
        if (s.uy) fixed[i + 1] = true;
        if (s.rz) fixed[i + 2] = true;
    }
    std::vector<int> free;
    for (int i = 0; i < count; ++i) {
        if (fixed[i]) continue;
        if (K(i, i) != 0) {
            free.push_back(i);
        } else if (std::abs(F(i)) > 1e-9 * std::max(total, 1.0)) {
            out.errors.push_back("Há uma carga aplicada em uma ligação liberada, sem barra que a receba.");
            return out;
        }
    }

    Eigen::VectorXd d = Eigen::VectorXd::Zero(count);
    if (!free.empty()) {
        const int n = static_cast<int>(free.size());
        Eigen::MatrixXd k(n, n);
        Eigen::VectorXd f(n);
        for (int i = 0; i < n; ++i) {
            f(i) = F(free[i]);
            for (int j = 0; j < n; ++j) k(i, j) = K(free[i], free[j]);
        }
        // Escala pela diagonal, para que graus diferentes tenham o mesmo peso numérico.
        const Eigen::VectorXd scale = k.diagonal().cwiseSqrt().cwiseInverse();
        const Eigen::MatrixXd scaled = scale.asDiagonal() * k * scale.asDiagonal();
        const Eigen::VectorXd rhs = scale.asDiagonal() * f;
        const Eigen::LDLT<Eigen::MatrixXd> ldlt(scaled);
        const Eigen::VectorXd y = ldlt.solve(rhs);
        const double residual = (scaled * y - rhs).norm();
        if (ldlt.info() != Eigen::Success || !ldlt.isPositive() || !y.allFinite() ||
            residual > 1e-6 * std::max(rhs.norm(), 1e-30)) {
            out.errors.push_back("O sistema está mal condicionado para um resultado confiável. "
                                 "Verifique elementos muito curtos ou rigidezes muito diferentes.");
            return out;
        }
        const Eigen::VectorXd x = scale.asDiagonal() * y;
        for (int i = 0; i < n; ++i) d(free[i]) = x(i);
    }

    Results r;
    r.horizontal = m.horizontal();
    const Eigen::VectorXd residual = K * d - F;
    const double zero = 1e-9 * std::max(total, 1.0);
    const auto clean = [zero](double v) { return std::abs(v) < zero ? 0.0 : v; };

    std::map<NodeId, std::vector<double>> before, after;  // giros nas pontas das barras
    for (ElementId id : ids) {
        const Member& e = members.at(id);
        const auto g = degrees(e);
        Vector6 global;
        for (int i = 0; i < 6; ++i) global(i) = d(g[i]);
        const Vector6 local = expand(e, e.T * global);
        // Forças nas extremidades: k·d menos as equivalentes das cargas no vão.
        const Vector6 end = e.k * local - e.f;
        recover(r.pieces, e, m.position(e.start), local, end);
        after[e.start].push_back(local(2));
        before[e.end].push_back(local(5));
    }

    std::vector<NodeId> sorted = nodes;
    std::stable_sort(sorted.begin(), sorted.end(), [&m](NodeId a, NodeId b) {
        const Point p = m.position(a), q = m.position(b);
        return p.x != q.x ? p.x < q.x : p.y < q.y;
    });
    for (NodeId node : sorted) {
        const int i = dof.at(node);
        std::vector<double> turns = before[node];
        turns.insert(turns.end(), after[node].begin(), after[node].end());
        r.displacements.push_back({node, d(i + 1), turns.front(), turns.back(), d(i)});
        if (!m.supports().count(node)) continue;
        const auto s = m.supports().at(node);
        Reaction reaction{node, s.uy, s.rz, 0, 0, s.ux, 0};
        if (s.ux) reaction.forceX = clean(residual(i));
        if (s.uy) reaction.force = clean(residual(i + 1));
        if (s.rz) reaction.moment = clean(residual(i + 2));
        if (s.ux || s.uy || s.rz) r.reactions.push_back(reaction);
    }
    extremes(r, m, std::max(total, 1.0));

    if (m.loads().empty()) r.notes.push_back("Não há cargas: todos os resultados são zero.");
    if (!anchors.empty())
        r.notes.push_back("Nenhum apoio impede o deslocamento horizontal. Como as cargas não têm resultante "
                          "horizontal, o cálculo foi feito mesmo assim.");
    for (const auto& [id, n] : m.nodes())
        if (!dof.count(id))
            r.notes.push_back("O nó N" + std::to_string(id) + " não pertence a nenhum elemento e foi ignorado.");
    out.results = std::move(r);
    return out;
}
}
