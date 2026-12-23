// Cálculo linear do pórtico espacial.
#include "core/solver/Spatial.h"

#include "core/results/Results.h"
#include "core/sections/Shapes.h"
#include "core/solver/Internal.h"
#include "core/solver/Solver.h"

#include <Eigen/Dense>
#include <Eigen/SparseCholesky>

#include <algorithm>
#include <cmath>
#include <set>

namespace viga::solver {
namespace {
using detail::list;
using detail::Sparse;
using model::ElementId;
using model::LoadDirection;
using model::LoadType;
using model::MomentAxis;
using model::NodeId;
using model::Point3;
using model::StructuralModel;
using Vec = Eigen::Vector3d;
using Vector12 = Eigen::Matrix<double, 12, 1>;
using Matrix12 = Eigen::Matrix<double, 12, 12>;

Vec vec(Point3 p) { return {p.x, p.y, p.z}; }
Point3 point(const Vec& v) { return {v.x(), v.y(), v.z()}; }

struct Member {
    ElementId id = 0;
    NodeId start = 0, end = 0;
    double length = 0;
    Eigen::Matrix3d r;  // linhas: eixos locais x, y, z em coordenadas globais
    double ea = 0, gj = 0, eiy = 0, eiz = 0;  // eiz: flexão principal (no plano x-y)
    std::array<unsigned, 2> release{};
    std::array<double, 2> spring{};
    // Cargas já nos eixos locais; a e b desde o início.
    struct Force { double a; Vec f; };
    struct Couple { double a; Vec m; };
    struct Spread { double a, b; Vec qa, qb; };
    std::vector<Force> forces;
    std::vector<Couple> couples;
    std::vector<Spread> spread;
    std::array<int, 2> node{};
    std::array<int, 12> own{};  // grau próprio (ligação liberada ou mola); -1: o do nó
    bool torsion() const { return !(release[0] & release[1] & model::kReleaseMoment); }
};

struct NodeLoad {
    Vec f = Vec::Zero(), m = Vec::Zero();
};

// Graus de um nó: X, Y, Z, giro em X, Y, Z (regra da mão direita).
std::array<bool, 6> held(const model::Support& s) { return {s.ux, s.ud, s.uy, s.rx, s.rz, s.rv}; }

Vec globalDirection(const model::Load& load, const Member& e) {
    switch (load.direction) {
    case LoadDirection::X: return Vec::UnitX();
    case LoadDirection::Depth: return Vec::UnitY();
    case LoadDirection::Local: return e.r.row(1).transpose();
    case LoadDirection::Y: return Vec::UnitZ();
    case LoadDirection::ProjectedY: {
        const Vec axis = e.r.row(0).transpose();
        return Vec::UnitZ() * std::hypot(axis.x(), axis.y());
    }
    }
    return Vec::Zero();
}

// O momento "de frente" (anti-horário) é em torno de −Y.
Vec momentVector(const model::Load& load) {
    if (load.axis == MomentAxis::X) return Vec::UnitX() * load.value;
    if (load.axis == MomentAxis::Z) return Vec::UnitZ() * load.value;
    return -Vec::UnitY() * load.value;
}

struct Stiffnesses {
    std::map<ElementId, Member> members;
    std::vector<std::string> errors, notes;
};

Stiffnesses buildMembers(const StructuralModel& m, double torsionStiffness) {
    Stiffnesses out;
    std::set<int> noPoisson, angle;
    std::map<int, std::vector<int>> incomplete;  // seção -> barras
    for (const auto& [id, e] : m.elements()) {
        const auto& material = m.materials().at(e.material);
        const auto& section = m.sections().at(e.section);
        double weak = section.inertiaWeak, torsion = section.torsion;
        if (section.shape != "custom") {
            const auto shape = sections::compute(section.shape, section.dimensions);
            if (shape) weak = shape->inertiaWeak, torsion = shape->torsion;
            if (section.shape == "l") angle.insert(id);
        }
        if (!(weak > 0) || !(torsion > 0)) {
            incomplete[section.id].push_back(id);
            continue;
        }
        double poisson = material.poisson;
        if (!(poisson > 0)) poisson = 0.2, noPoisson.insert(material.id);
        Member& member = out.members[id];
        const LocalAxes axes = localAxes(m, id);
        member.id = id, member.start = e.start, member.end = e.end;
        member.length = m.length(id);
        member.r.row(0) = vec(axes.x), member.r.row(1) = vec(axes.y), member.r.row(2) = vec(axes.z);
        member.ea = material.e * section.area;
        member.gj = torsionStiffness * material.e / (2 * (1 + poisson)) * torsion;
        member.eiz = material.e * section.inertia;
        member.eiy = material.e * weak;
        member.release = {e.releaseStart, e.releaseEnd};
        member.spring = {e.springStart, e.springEnd};
        for (int side = 0; side < 2; ++side)
            if (m.hinges().count(side ? e.end : e.start)) member.release[side] |= model::kReleaseMoment;
        member.own.fill(-1);
    }
    for (const auto& [section, bars] : incomplete)
        out.errors.push_back("A seção \"" + m.sections().at(section).name + "\" (" + m.elementNames(bars) +
                             ") é personalizada: informe a inércia lateral e a constante de torção em "
                             "Propriedades > Seções.");
    for (int id : noPoisson)
        out.notes.push_back("O material \"" + m.materials().at(id).name +
                            "\" não informa o coeficiente de Poisson: foi usado 0,2 para a torção.");
    if (!angle.empty())
        out.notes.push_back("Cantoneira (" + m.elementNames({angle.begin(), angle.end()}) +
                            "): o cálculo usa os eixos das abas e ignora o produto de inércia.");
    return out;
}

void placeLoads(const StructuralModel& m, std::map<ElementId, Member>& members, std::map<NodeId, NodeLoad>& nodal) {
    for (const auto& [id, load] : m.loads()) {
        if (load.node) {
            if (load.type == LoadType::PointMoment) {
                nodal[load.node].m += momentVector(load);
            } else {
                Member none;
                none.r.setIdentity();
                nodal[load.node].f += globalDirection(load, none) * load.value;
            }
            continue;
        }
        double total = 0, at = 0;
        for (const auto& s : load.segments) total += s.b - s.a;
        for (const auto& s : load.segments) {
            Member& e = members.at(s.element);
            const double a = std::clamp(s.a, 0.0, e.length), b = std::clamp(s.b, 0.0, e.length);
            if (load.type == LoadType::PointMoment) {
                e.couples.push_back({a, e.r * momentVector(load)});
            } else if (load.type == LoadType::PointForce) {
                const Vec local = e.r * (globalDirection(load, e) * load.value);
                e.forces.push_back({a, local});
                // Excentricidade no sentido +y local: momento r × F, com torção.
                if (load.offset != 0) e.couples.push_back({a, Vec(0, load.offset, 0).cross(local)});
            } else {
                const Vec way = e.r * globalDirection(load, e);
                const auto value = [&](double along) {
                    return total > 0 ? load.value + (load.endValue() - load.value) * along / total : load.value;
                };
                const Vec qa = way * value(at);
                at += s.b - s.a;
                if (b > a) e.spread.push_back({a, b, qa, way * value(at)});
            }
        }
    }
}

Matrix12 stiffness(const Member& e) {
    Matrix12 k = Matrix12::Zero();
    const double L = e.length;
    const auto pair = [&k](int i, int j, double v) {
        k(i, i) += v, k(j, j) += v, k(i, j) -= v, k(j, i) -= v;
    };
    pair(0, 6, e.ea / L);
    if (e.torsion()) pair(3, 9, e.gj / L);
    const auto bending = [&](double ei, std::array<int, 4> at, double turn) {
        const auto values = elementStiffness(ei, L);
        const double sign[] = {1, turn, 1, turn};
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j) k(at[i], at[j]) += sign[i] * sign[j] * values[4 * i + j];
    };
    bending(e.eiz, {1, 5, 7, 11}, 1);
    bending(e.eiy, {2, 4, 8, 10}, -1);  // o giro em y é −dw/dx
    return k;
}

// Forças nodais equivalentes (eixos locais).
Vector12 equivalent(const Member& e) {
    Vector12 f = Vector12::Zero();
    const double L = e.length;
    const auto force = [&](double x, const Vec& v) {
        const double s = x / L;
        const double n1 = 1 - 3 * s * s + 2 * s * s * s, m1 = L * (s - 2 * s * s + s * s * s);
        const double n2 = 3 * s * s - 2 * s * s * s, m2 = L * (s * s * s - s * s);
        f(0) += v.x() * (1 - s), f(6) += v.x() * s;
        f(1) += v.y() * n1, f(5) += v.y() * m1, f(7) += v.y() * n2, f(11) += v.y() * m2;
        f(2) += v.z() * n1, f(4) -= v.z() * m1, f(8) += v.z() * n2, f(10) -= v.z() * m2;
    };
    for (const auto& p : e.forces) force(p.a, p.f);
    for (const auto& p : e.couples) {  // trabalho do momento: derivada das funções de forma
        const double s = p.a / L;
        const double n1 = (6 * s * s - 6 * s) / L, m1 = 1 - 4 * s + 3 * s * s;
        const double n2 = (6 * s - 6 * s * s) / L, m2 = 3 * s * s - 2 * s;
        f(3) += p.m.x() * (1 - s), f(9) += p.m.x() * s;
        f(1) += p.m.z() * n1, f(5) += p.m.z() * m1, f(7) += p.m.z() * n2, f(11) += p.m.z() * m2;
        // Em torno de y o giro é −dw/dx.
        f(2) -= p.m.y() * n1, f(4) += p.m.y() * m1, f(8) -= p.m.y() * n2, f(10) += p.m.y() * m2;
    }
    const double g = std::sqrt(0.6);
    const double points[] = {-g, 0, g}, weights[] = {5.0 / 9, 8.0 / 9, 5.0 / 9};
    for (const auto& u : e.spread) {
        const double half = (u.b - u.a) / 2;
        for (int i = 0; i < 3; ++i) {
            const double r = (points[i] + 1) / 2;
            force(u.a + (u.b - u.a) * r, (u.qa + (u.qb - u.qa) * r) * (weights[i] * half));
        }
    }
    return f;
}

struct Term { int dof; double weight; };
using Rows = std::array<std::vector<Term>, 12>;

Rows rows(const Member& e) {
    Rows out;
    for (int i = 0; i < 12; ++i) {
        if (e.own[i] >= 0) {
            out[i] = {{e.own[i], 1}};
            continue;
        }
        const int base = 6 * e.node[i / 6] + (i % 6 < 3 ? 0 : 3);
        for (int k = 0; k < 3; ++k)
            if (const double w = e.r(i % 3, k); w != 0) out[i].push_back({base + k, w});
    }
    return out;
}

// Existe movimento que não deforma nenhuma barra? Cada barra é um corpo rígido
// ligado aos nós nas direções não liberadas. Só a geometria entra na conta.
std::string mechanism(const StructuralModel& m, const std::map<ElementId, Member>& members,
                      const std::vector<NodeId>& nodes, const std::set<NodeId>& loose) {
    const int bars = static_cast<int>(members.size()), points = static_cast<int>(nodes.size());
    const int size = 6 * (bars + points);
    std::map<NodeId, int> at;
    for (int i = 0; i < points; ++i) at[nodes[i]] = 6 * bars + 6 * i;
    const Vec origin = vec(m.point3d(nodes.front()));
    double span = 0;
    for (NodeId node : nodes) span = std::max(span, (vec(m.point3d(node)) - origin).norm());

    std::vector<Eigen::Triplet<double>> entries;
    int count = 0;
    const auto add = [&](int column, double v) {
        if (v != 0) entries.emplace_back(count, column, v);
    };
    int bar = 0;
    for (const auto& [id, e] : members) {
        const Vec reference = vec(m.point3d(e.start));
        for (int side = 0; side < 2; ++side) {
            const NodeId node = side ? e.end : e.start;
            const Vec r = (vec(m.point3d(node)) - reference) / span;
            for (int k = 0; k < 3; ++k) {  // deslocamentos: e·(t + ω×r − u) = 0
                if (e.release[side] & (k == 0 ? model::kReleaseAxial : model::kReleaseShear)) continue;
                const Vec axis = e.r.row(k).transpose(), lever = r.cross(axis);
                for (int i = 0; i < 3; ++i) {
                    add(6 * bar + i, axis(i));
                    add(6 * bar + 3 + i, lever(i));
                    add(at[node] + i, -axis(i));
                }
                ++count;
            }
            for (int k = 0; k < 3; ++k) {  // giros: e·(ω − θ) = 0
                if (k == 0 ? !e.torsion() : (e.release[side] & model::kReleaseMoment) != 0) continue;
                const Vec axis = e.r.row(k).transpose();
                for (int i = 0; i < 3; ++i) {
                    add(6 * bar + 3 + i, axis(i));
                    add(at[node] + 3 + i, -axis(i));
                }
                ++count;
            }
        }
        if (!e.torsion()) {  // o giro próprio de uma barra biarticulada não importa
            for (int i = 0; i < 3; ++i) add(6 * bar + 3 + i, e.r(0, i));
            ++count;
        }
        ++bar;
    }
    for (NodeId node : nodes) {
        const auto s = m.supports().count(node) ? held(m.supports().at(node)) : std::array<bool, 6>{};
        for (int k = 0; k < 6; ++k)
            if (s[k] || (k >= 3 && loose.count(node))) add(at[node] + k, 1), ++count;
    }
    Sparse c(std::max(count, 1), size);
    c.setFromTriplets(entries.begin(), entries.end());
    const Sparse normal = c.transpose() * c;
    Sparse identity(size, size);
    identity.setIdentity();
    // Iteração inversa: se há movimento livre, ela converge para ele; a partida
    // irregular garante que todos os movimentos livres apareçam no vetor.
    const Eigen::SimplicialLDLT<Sparse> shifted(Sparse(normal + 1e-11 * identity));
    if (shifted.info() != Eigen::Success) return "";
    Eigen::VectorXd x(size);
    for (int i = 0; i < size; ++i) x(i) = std::sin(1.0 + 12.9898 * i) + 0.5 * std::cos(78.233 * i);
    for (int step = 0; step < 4; ++step) {
        x = shifted.solve(x);
        x /= x.norm();
    }
    if ((c * x).norm() > 1e-6) return "";
    x /= x.cwiseAbs().maxCoeff();
    std::vector<int> moving, spinning, floating;
    bar = 0;
    for (const auto& [id, e] : members) {
        const Vec t = x.segment<3>(6 * bar), w = x.segment<3>(6 * bar + 3);
        const Vec lever = (vec(m.point3d(e.end)) - vec(m.point3d(e.start))) / span;
        if (t.norm() > 1e-6 || (t + w.cross(lever)).norm() > 1e-6) moving.push_back(id);
        else if (e.torsion() && w.norm() > 1e-6) spinning.push_back(id);
        ++bar;
    }
    for (NodeId node : nodes)
        if (x.segment<3>(at[node]).norm() > 1e-6) floating.push_back(node);
    if (!moving.empty()) return m.elementNames(moving) + " pode(m) se mover sem deformar";
    if (!spinning.empty())
        return m.elementNames(spinning) + " pode(m) girar em torno do próprio eixo (trave um giro em um apoio)";
    if (!floating.empty()) return list(floating, "N") + " pode(m) se mover sem deformar";
    return "";
}

using Poly = std::array<double, 6>;

// Trechos entre cargas, por equilíbrio a partir do início e integração.
void recover(const Member& e, const Vector12& d, const Vector12& end, std::vector<Piece3d>& out) {
    std::set<double> cuts = {0, e.length};
    for (const auto& p : e.forces) cuts.insert(p.a);
    for (const auto& p : e.couples) cuts.insert(p.a);
    for (const auto& u : e.spread) cuts.insert({u.a, u.b});
    double n = -end(0), vy = end(1), vz = end(2), t = -end(3), my = end(4), mz = -end(5);
    double u = d(0), v = d(1), w = d(2), slopeV = d(5), slopeW = -d(4);
    for (auto at = cuts.begin(); std::next(at) != cuts.end(); ++at) {
        const double a = *at, b = *std::next(at), h = b - a;
        for (const auto& p : e.forces)
            if (p.a == a) n -= p.f.x(), vy += p.f.y(), vz += p.f.z();
        for (const auto& p : e.couples)
            if (p.a == a) t -= p.m.x(), my += p.m.y(), mz -= p.m.z();
        if (h <= model::kCoincidence / 10) continue;
        Vec q = Vec::Zero(), dq = Vec::Zero();
        for (const auto& s : e.spread) {
            if (s.a > a + h / 2 || a + h / 2 > s.b) continue;
            const Vec rate = (s.qb - s.qa) / (s.b - s.a);
            q += s.qa + rate * (a - s.a);
            dq += rate;
        }
        Piece3d piece;
        piece.element = e.id, piece.s0 = a, piece.s1 = b;
        const Poly axial{n, -q.x(), -dq.x() / 2};
        const Poly shearY{vy, q.y(), dq.y() / 2}, shearZ{vz, q.z(), dq.z() / 2};
        const Poly momentZ{mz, vy, q.y() / 2, dq.y() / 6}, momentY{my, vz, q.z() / 2, dq.z() / 6};
        piece.effort = {axial, shearY, shearZ, Poly{t}, momentY, momentZ};
        piece.displacement = {
            Poly{u, n / e.ea, -q.x() / (2 * e.ea), -dq.x() / (6 * e.ea)},
            Poly{v, slopeV, mz / (2 * e.eiz), vy / (6 * e.eiz), q.y() / (24 * e.eiz), dq.y() / (120 * e.eiz)},
            Poly{w, slopeW, my / (2 * e.eiy), vz / (6 * e.eiy), q.z() / (24 * e.eiy), dq.z() / (120 * e.eiy)}};
        out.push_back(piece);
        n = evaluate(axial, h), vy = evaluate(shearY, h), vz = evaluate(shearZ, h);
        mz = evaluate(momentZ, h), my = evaluate(momentY, h);
        const auto slope = [h](const Poly& c) {
            Poly derivative{};
            for (int i = 1; i < 6; ++i) derivative[i - 1] = i * c[i];
            return evaluate(derivative, h);
        };
        u = evaluate(piece.displacement[0], h);
        slopeV = slope(piece.displacement[1]), slopeW = slope(piece.displacement[2]);
        v = evaluate(piece.displacement[1], h), w = evaluate(piece.displacement[2], h);
    }
}

// Extremos de cada elemento; resíduos de arredondamento viram zero.
void summarize(Results3d& r, double forceScale) {
    const double zero = 1e-9 * forceScale;
    for (auto& piece : r.pieces) {
        for (auto& polynomial : piece.effort)
            for (double& c : polynomial)
                if (std::abs(c) < zero) c = 0;
        if (r.members.empty() || r.members.back().element != piece.element) {
            Member3d member;
            member.element = piece.element;
            for (auto& span : member.effort) span = {-HUGE_VAL, HUGE_VAL};
            r.members.push_back(member);
        }
        Member3d& member = r.members.back();
        const double h = piece.s1 - piece.s0;
        for (int i = 0; i < kEfforts; ++i) {
            const Poly& c = piece.effort[i];
            Poly derivative{};
            for (int k = 1; k < 6; ++k) derivative[k - 1] = k * c[k];
            std::vector<double> at = {0, h};
            for (double x : roots(derivative, h)) at.push_back(x);
            for (double x : at) {
                double value = evaluate(c, x);
                if (std::abs(value) < zero) value = 0;
                Span& span = member.effort[i];
                if (value > span.max) span.max = value, span.atMax = piece.s0 + x;
                if (value < span.min) span.min = value, span.atMin = piece.s0 + x;
            }
        }
        for (int i = 0; i <= 20; ++i) {
            const auto moved = piece.moved(piece.s0 + h * i / 20);
            const double size = std::hypot(moved[0], moved[1], moved[2]);
            member.deflection = std::max(member.deflection, size);
            if (size > r.maxDisplacement) r.maxDisplacement = size, r.maxDisplacementElement = piece.element;
        }
    }
}
}

double Piece3d::at(Effort quantity, double s) const { return evaluate(effort[static_cast<int>(quantity)], s - s0); }

std::array<double, 3> Piece3d::moved(double s) const {
    return {evaluate(displacement[0], s - s0), evaluate(displacement[1], s - s0), evaluate(displacement[2], s - s0)};
}

LocalAxes localAxes(const StructuralModel& m, ElementId id) {
    const auto& e = m.elements().at(id);
    const Vec x = (vec(m.point3d(e.end)) - vec(m.point3d(e.start))).normalized();
    // Barra não vertical: y sobe. Pilar: y aponta para −X, como no desenho 2D.
    Vec y = m.vertical(id) ? Vec(x.z() > 0 ? -1 : 1, 0, 0) : Vec(Vec::UnitZ() - x.z() * x);
    y.normalize();
    Vec z = x.cross(y);
    const double c = std::cos(e.roll), s = std::sin(e.roll);
    const Vec turnedY = y * c + z * s, turnedZ = z * c - y * s;
    return {point(x), point(turnedY), point(turnedZ)};
}

SpatialAnalysis analyzeSpatial(const StructuralModel& m, double torsionStiffness) {
    SpatialAnalysis out;
    out.errors = detail::preconditions(m);
    if (!out.errors.empty()) return out;
    Stiffnesses built = buildMembers(m, torsionStiffness);
    if (!built.errors.empty()) {
        out.errors = built.errors;
        return out;
    }
    auto& members = built.members;
    std::map<NodeId, NodeLoad> nodal;
    placeLoads(m, members, nodal);

    std::vector<NodeId> nodes;
    std::map<NodeId, int> index;
    for (const auto& [id, e] : members)
        for (NodeId node : {e.start, e.end})
            if (index.emplace(node, static_cast<int>(nodes.size())).second) nodes.push_back(node);
    int dofs = 6 * static_cast<int>(nodes.size());
    std::set<NodeId> loose(nodes.begin(), nodes.end());  // nós em que nenhuma barra segura o giro
    struct Spring { int own; int base; Vec axis; double k; };
    std::vector<Spring> springs;
    for (auto& [id, e] : members) {
        e.node = {index.at(e.start), index.at(e.end)};
        for (int side = 0; side < 2; ++side) {
            const unsigned release = e.release[side];
            if (!(release & model::kReleaseMoment)) loose.erase(side ? e.end : e.start);
            const bool sprung = !(release & model::kReleaseMoment) && e.spring[side] > 0;
            for (int k = 0; k < 6; ++k) {
                if (k == 3) continue;  // a torção não se libera
                const unsigned bit = k == 0 ? model::kReleaseAxial : k < 3 ? model::kReleaseShear
                                                                           : model::kReleaseMoment;
                if (!(release & bit) && !(sprung && k >= 4)) continue;
                e.own[6 * side + k] = dofs++;
                if (sprung && k >= 4)
                    springs.push_back({e.own[6 * side + k], 6 * e.node[side] + 3, e.r.row(k - 3).transpose(),
                                       e.spring[side]});
            }
        }
    }

    double total = 0;
    for (const auto& [node, load] : nodal) total += load.f.lpNorm<1>() + load.m.lpNorm<1>();
    for (const auto& [id, e] : members) {
        for (const auto& p : e.forces) total += p.f.lpNorm<1>();
        for (const auto& p : e.couples) total += p.m.lpNorm<1>();
        for (const auto& u : e.spread) total += (u.qa.lpNorm<1>() + u.qb.lpNorm<1>()) / 2 * (u.b - u.a);
    }
    const double scale = std::max(total, 1.0);

    for (NodeId node : loose) {
        const auto s = m.supports().count(node) ? m.supports().at(node) : model::Support{};
        if (nodal.count(node) && nodal.at(node).m.norm() > 1e-9 * scale && !(s.rx && s.rz && s.rv)) {
            out.errors.push_back("Há um momento aplicado em uma ligação liberada, sem barra que o receba (N" +
                                 std::to_string(node) + ").");
            return out;
        }
    }
    if (const auto moving = mechanism(m, members, nodes, loose); !moving.empty()) {
        out.errors.push_back("Estrutura instável (mecanismo): " + moving +
                             ". Em 3D os apoios precisam travar também Y e os giros fora do plano: "
                             "um engaste (trava tudo) resolve na maioria dos casos.");
        return out;
    }

    std::vector<Eigen::Triplet<double>> entries;
    Eigen::VectorXd f = Eigen::VectorXd::Zero(dofs);
    for (const auto& [id, e] : members) {
        const Matrix12 k = stiffness(e);
        const Vector12 local = equivalent(e);
        const Rows row = rows(e);
        for (int i = 0; i < 12; ++i) {
            for (const auto& a : row[i]) f(a.dof) += a.weight * local(i);
            for (int j = 0; j < 12; ++j) {
                if (k(i, j) == 0) continue;
                for (const auto& a : row[i])
                    for (const auto& b : row[j]) entries.emplace_back(a.dof, b.dof, a.weight * k(i, j) * b.weight);
            }
        }
    }
    for (const auto& s : springs) {
        // Mola entre o giro do nó, projetado no eixo local, e o giro da ponta.
        std::vector<Term> difference = {{s.own, 1}};
        for (int i = 0; i < 3; ++i) difference.push_back({s.base + i, -s.axis(i)});
        for (const auto& a : difference)
            for (const auto& b : difference) entries.emplace_back(a.dof, b.dof, s.k * a.weight * b.weight);
    }
    for (const auto& [node, load] : nodal) {
        const int base = 6 * index.at(node);
        f.segment<3>(base) += load.f;
        f.segment<3>(base + 3) += load.m;
    }
    Sparse k(dofs, dofs);
    k.setFromTriplets(entries.begin(), entries.end());

    std::vector<bool> fixed(dofs, false);
    for (NodeId node : nodes) {
        if (!m.supports().count(node)) continue;
        const auto s = held(m.supports().at(node));
        for (int i = 0; i < 6; ++i) fixed[6 * index.at(node) + i] = s[i];
    }
    // O giro de um nó que nenhuma barra segura é arbitrário: uma rigidez ínfima
    // só impede que o sistema fique singular.
    std::vector<Eigen::Triplet<double>> tiny;
    for (NodeId node : loose)
        for (int i = 3; i < 6; ++i) {
            const int dof = 6 * index.at(node) + i;
            tiny.emplace_back(dof, dof, 1e-7 * std::max(k.coeff(dof, dof), 1.0));
        }
    Sparse regular(dofs, dofs);
    regular.setFromTriplets(tiny.begin(), tiny.end());
    const Sparse solved = k + regular;

    const char* const illConditioned =
        "O sistema está mal condicionado para um resultado confiável. "
        "Verifique elementos muito curtos ou rigidezes muito diferentes.";
    std::vector<int> free;
    for (int i = 0; i < dofs; ++i) {
        if (fixed[i]) continue;
        if (solved.coeff(i, i) != 0) free.push_back(i);
        else if (std::abs(f(i)) > 1e-9 * scale) {
            out.errors.push_back("Há uma carga aplicada em uma ligação liberada, sem barra que a receba.");
            return out;
        }
    }
    const auto solution = detail::solveSystem(solved, f, free);
    if (!solution.d || !solution.positive) {
        out.errors.push_back(illConditioned);
        return out;
    }
    const Eigen::VectorXd& d = *solution.d;

    Results3d r;
    r.notes = built.notes;
    for (const auto& [id, e] : members) {
        const Rows row = rows(e);
        Vector12 local = Vector12::Zero();
        for (int i = 0; i < 12; ++i)
            for (const auto& t : row[i]) local(i) += t.weight * d(t.dof);
        const Vector12 end = stiffness(e) * local - equivalent(e);
        recover(e, local, end, r.pieces);
    }
    const Eigen::VectorXd residual = k * d - f;
    // O Y dos giros e momentos é mostrado anti-horário visto de frente.
    const auto shown = [](int i, double v) { return i == 4 ? -v : v; };
    const double zero = 1e-9 * scale;
    std::vector<NodeId> sorted = nodes;
    std::sort(sorted.begin(), sorted.end());
    for (NodeId node : sorted) {
        const int base = 6 * index.at(node);
        Displacement3d moved{node, {}};
        for (int i = 0; i < 6; ++i)
            moved.value[i] = loose.count(node) && i >= 3 ? 0 : shown(i, d(base + i));
        r.displacements.push_back(moved);
        if (!m.supports().count(node)) continue;
        Reaction3d reaction{node, held(m.supports().at(node)), {}};
        for (int i = 0; i < 6; ++i)
            if (reaction.restrained[i] && std::abs(residual(base + i)) >= zero)
                reaction.value[i] = shown(i, residual(base + i));
        r.reactions.push_back(reaction);
    }
    summarize(r, scale);
    if (m.loads().empty()) r.notes.push_back("Não há cargas: todos os resultados são zero.");
    for (const auto& [id, n] : m.nodes())
        if (!index.count(id))
            r.notes.push_back("O nó N" + std::to_string(id) + " não pertence a nenhum elemento e foi ignorado.");
    r.notes.push_back("Cálculo 3D linear. Flambagem ainda não é verificada em 3D.");
    out.results = std::move(r);
    return out;
}
}
