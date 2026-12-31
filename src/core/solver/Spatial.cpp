// Pórtico espacial: análise linear, segunda ordem (P-Delta), flambagem,
// vibração livre e γz. Barras divididas em trechos onde a análise pede.
#include "core/solver/Spatial.h"
#include "core/slabs/Slabs.h"
#include "core/stairs/Stairs.h"
#include "core/works/Building.h"

#include "core/results/Results.h"
#include "core/sections/Folded.h"
#include "core/sections/Shapes.h"
#include "core/solver/Internal.h"
#include "core/solver/Joints.h"
#include "core/solver/Modes.h"
#include "core/solver/Solver.h"

#include <Eigen/Dense>
#include <Eigen/SparseCholesky>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <mutex>
#include <numbers>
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
constexpr double kGravity = 9.80665;
using Vec = Eigen::Vector3d;
using Vector12 = Eigen::Matrix<double, 12, 1>;
using Matrix12 = Eigen::Matrix<double, 12, 12>;

Vec vec(Point3 p) { return {p.x, p.y, p.z}; }
Point3 point(const Vec& v) { return {v.x(), v.y(), v.z()}; }

struct Member {
    ElementId id = 0;
    NodeId start = 0, end = 0;
    double length = 0, offset = 0;  // offset: início do trecho na barra
    Eigen::Matrix3d r;  // linhas: eixos locais x, y, z em coordenadas globais
    double ea = 0, gj = 0, eiy = 0, eiz = 0;  // eiz: flexão principal (no plano x-y)
    double mass = 0;    // kg por metro, só o peso das barras
    double strain = 0;  // alongamento livre
    double polar = 0;   // (Iy + Iz) / A, m²
    bool warps = false; // chapa dobrada aberta: quem a segura contra girar é o empenamento, que esta rigidez não tem
    bool torsional = true;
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
    std::array<double, 2> rigid{};  // trechos rígidos, no começo e no fim
    std::array<Vec, 2> jump{Vec::Zero(), Vec::Zero()};  // do nó à ponta, se o eixo sai do prumo dele
    std::array<int, 12> own{};  // grau próprio (ligação liberada ou mola); -1: o do nó
    bool torsion() const { return torsional; }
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

Stiffnesses buildMembers(const StructuralModel& m, const SpatialSettings& settings) {
    Stiffnesses out;
    std::set<int> noPoisson, angle;
    std::map<int, std::vector<int>> incomplete;  // seção -> barras
    const auto ends = barEnds(m, settings.rigidJoints);
    for (const auto& [id, e] : m.elements()) {
        const auto& material = m.materials().at(e.material);
        const auto& section = m.sections().at(e.section);
        double weak = section.inertiaWeak, torsion = section.torsion;
        if (section.shape != "custom") {
            const auto shape = sections::compute(section.shape, section.dimensions);
            if (shape) weak = shape->inertiaWeak, torsion = shape->torsion;
            if (section.shape == "l" && !settings.planar) angle.insert(id);
        }
        // No plano, a flexão lateral e a torção ficam travadas.
        if (settings.planar) {
            if (!(weak > 0)) weak = section.inertia;
            if (!(torsion > 0)) torsion = section.inertia;
        }
        if (!(weak > 0) || !(torsion > 0)) {
            incomplete[section.id].push_back(id);
            continue;
        }
        double poisson = material.poisson;
        if (!(poisson > 0)) {
            poisson = 0.2;
            if (!settings.planar) noPoisson.insert(material.id);
        }
        Member& member = out.members[id];
        const LocalAxes axes = localAxes(m, id);
        member.id = id, member.start = e.start, member.end = e.end;
        member.length = m.length(id);
        member.r.row(0) = vec(axes.x), member.r.row(1) = vec(axes.y), member.r.row(2) = vec(axes.z);
        const double cracked = detail::stiffnessFactor(m, id, settings.physicalNonlinearity);
        member.ea = material.e * section.area;
        member.gj = settings.torsionStiffness * material.e / (2 * (1 + poisson)) * torsion;
        member.eiz = cracked * material.e * section.inertia;
        member.eiy = cracked * material.e * weak;
        member.mass = material.unitWeight * section.area / kGravity;
        member.strain = model::looksConcrete(material) ? settings.strain.concrete : settings.strain.other;
        member.polar = (section.inertia + weak) / section.area;
        member.warps = sections::isFolded(section.shape) && section.shape != "tf";
        member.release = {e.releaseStart, e.releaseEnd};
        member.spring = {e.springStart, e.springEnd};
        for (int side = 0; side < 2; ++side)
            if (m.hinges().count(side ? e.end : e.start)) member.release[side] |= model::kReleaseMoment;
        member.torsional = !(member.release[0] & member.release[1] & model::kReleaseMoment);
        member.own.fill(-1);
        if (const auto found = ends.find(id); found != ends.end()) {
            member.rigid = found->second.rigid;
            const auto& jump = found->second.jump;
            member.jump[found->second.jumpAtStart ? 0 : 1] = Vec(jump[0], settings.planar ? 0 : jump[1], 0);
        }
    }
    for (const auto& [section, bars] : incomplete)
        out.errors.push_back("A seção \"" + m.sections().at(section).name + "\" (" + m.elementNames(bars) +
                             ") é personalizada: informe a inércia lateral e a constante de torção em "
                             "Propriedades > Seções.");
    for (int id : noPoisson)
        out.notes.push_back("O material \"" + m.materials().at(id).name +
                            "\" não informa o coeficiente de Poisson: foi usado 0,2 para a torção.");
    if (!angle.empty())
        out.notes.push_back("Seção em L (" + m.elementNames({angle.begin(), angle.end()}) +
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

// Forças nodais equivalentes (eixos locais).
Vector12 equivalent(const Member& e) {
    Vector12 f = Vector12::Zero();
    f(6) = e.ea * e.strain, f(0) = -f(6);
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
        // Ponta fora do prumo do nó: d = d(nó) + θ × desvio.
        const Vec& away = e.jump[static_cast<std::size_t>(i / 6)];
        if (i % 6 < 3 && !away.isZero()) {
            const Vec turn = away.cross(Vec(e.r.row(i % 3).transpose()));
            for (int k = 0; k < 3; ++k)
                if (turn(k) != 0) out[i].push_back({6 * e.node[i / 6] + 3 + k, turn(k)});
        }
    }
    return out;
}

// Acrescenta um bloco de flexão nos planos x-y (turn = +1) e x-z (turn = −1:
// o giro em y é −dw/dx).
void bendingBlock(Matrix12& k, const std::array<double, 16>& values, std::array<int, 4> at, double turn) {
    const double sign[] = {1, turn, 1, turn};
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) k(at[i], at[j]) += sign[i] * sign[j] * values[4 * i + j];
}
constexpr std::array<int, 4> kPlaneY{1, 5, 7, 11}, kPlaneZ{2, 4, 8, 10};

void pairTerm(Matrix12& k, int i, int j, double diagonal, double off) {
    k(i, i) += diagonal, k(j, j) += diagonal, k(i, j) += off, k(j, i) += off;
}

Matrix12 stiffness(const Member& e) {
    Matrix12 k = Matrix12::Zero();
    const double L = e.length;
    pairTerm(k, 0, 6, e.ea / L, -e.ea / L);
    if (e.torsion()) pairTerm(k, 3, 9, e.gj / L, -e.gj / L);
    bendingBlock(k, elementStiffness(e.eiz, L), kPlaneY, 1);
    bendingBlock(k, elementStiffness(e.eiy, L), kPlaneZ, -1);
    return k;
}

// Rigidez geométrica de um trecho com força normal n (tração positiva).
Matrix12 geometric(const Member& e, double n) {
    Matrix12 k = Matrix12::Zero();
    const double L = e.length, c = n / (30 * L);
    const std::array<double, 16> values{36 * c,  3 * L * c,     -36 * c,     3 * L * c,
                                        3 * L * c, 4 * L * L * c, -3 * L * c,  -L * L * c,
                                        -36 * c, -3 * L * c,    36 * c,      -3 * L * c,
                                        3 * L * c, -L * L * c,    -3 * L * c,  4 * L * L * c};
    bendingBlock(k, values, kPlaneY, 1);
    bendingBlock(k, values, kPlaneZ, -1);
    // A flambagem por torção dessas barras é da verificação de cada uma (cold::compression), com o empenamento.
    if (e.torsion() && !e.warps) pairTerm(k, 3, 9, n * e.polar / L, -n * e.polar / L);
    return k;
}

// Massa consistente, com "mass" kg por metro.
Matrix12 massMatrix(const Member& e, double mass) {
    Matrix12 k = Matrix12::Zero();
    const double L = e.length, c = mass * L / 420;
    const std::array<double, 16> values{156 * c,     22 * L * c,    54 * c,      -13 * L * c,
                                        22 * L * c,  4 * L * L * c, 13 * L * c,  -3 * L * L * c,
                                        54 * c,      13 * L * c,    156 * c,     -22 * L * c,
                                        -13 * L * c, -3 * L * L * c, -22 * L * c, 4 * L * L * c};
    bendingBlock(k, values, kPlaneY, 1);
    bendingBlock(k, values, kPlaneZ, -1);
    pairTerm(k, 0, 6, mass * L / 3, mass * L / 6);
    if (e.torsion()) pairTerm(k, 3, 9, mass * e.polar * L / 3, mass * e.polar * L / 6);
    return k;
}

struct Spring { int own; int base; Vec axis; double k; };

struct Mesh {
    std::vector<Vec> points;
    std::vector<NodeId> ids;       // nó do modelo; 0 em nó só do cálculo
    std::map<NodeId, int> index;
    std::vector<Member> parts;     // na ordem das barras e de s
    std::vector<Spring> springs;
    std::set<NodeId> loose;        // nós do modelo em que nenhuma barra segura o giro
    std::set<int> spinning;        // nós só do cálculo de barras sem torção
    // Sapatas sobre solo elástico: grau do nó -> grau do chão (fixo) e rigidez.
    std::map<int, std::pair<int, double>> ground;
    std::vector<detail::Coupling> beds;  // radier e sapata corrida; em ground, com rigidez zero
    int dofs = 0;
};

// (w para baixo, dw/dX, dw/dY) de uma placa: grau do nó e sinal, pela mão direita.
constexpr std::pair<int, double> kPlateDofs[] = {{2, -1}, {4, 1}, {3, -1}};

int divisionsFor(std::size_t members) { return members <= 12 ? 8 : members <= 40 ? 6 : members <= 150 ? 4 : 2; }

// Corta cada barra em "divisions" trechos; cargas, liberações e molas seguem.
Mesh buildMesh(const StructuralModel& m, const std::map<ElementId, Member>& members, int divisions, const Beds& beds,
               const slabs::FlatFrames& frames = {}) {
    Mesh mesh;
    const auto nodeAt = [&](NodeId id) {
        const auto [found, added] = mesh.index.emplace(id, static_cast<int>(mesh.points.size()));
        if (added) {
            mesh.points.push_back(vec(m.point3d(id)));
            mesh.ids.push_back(id);
            mesh.loose.insert(id);
        }
        return found->second;
    };
    for (const auto& [id, whole] : members) {
        const int first = nodeAt(whole.start), last = nodeAt(whole.end);
        const Vec a = mesh.points[first], b = mesh.points[last];
        std::vector<double> cuts;
        for (int i = 0; i <= divisions; ++i) cuts.push_back(whole.length * i / divisions);
        // Os trechos rígidos têm divisa própria; a divisão que cair perto dela sai.
        for (double at : {whole.rigid[0], whole.length - whole.rigid[1]}) {
            if (at < model::kCoincidence || at > whole.length - model::kCoincidence) continue;
            std::erase_if(cuts, [&](double c) { return c > 0 && c < whole.length && std::abs(c - at) < 0.2 * whole.length / divisions; });
            cuts.push_back(at);
        }
        std::sort(cuts.begin(), cuts.end());
        const int parts = static_cast<int>(cuts.size()) - 1;
        int previous = first;
        for (int i = 0; i < parts; ++i) {
            const double s0 = cuts[static_cast<std::size_t>(i)], s1 = cuts[static_cast<std::size_t>(i) + 1];
            int next = last;
            if (i + 1 < parts) {
                next = static_cast<int>(mesh.points.size());
                mesh.points.push_back(a + (b - a) * (s1 / whole.length));
                mesh.ids.push_back(0);
                if (!whole.torsion()) mesh.spinning.insert(next);
            }
            Member part = whole;
            part.offset = s0, part.length = s1 - s0;
            part.node = {previous, next};
            part.release = {i == 0 ? whole.release[0] : 0u, i + 1 == parts ? whole.release[1] : 0u};
            part.spring = {i == 0 ? whole.spring[0] : 0.0, i + 1 == parts ? whole.spring[1] : 0.0};
            if (i > 0) part.jump[0].setZero();
            if (i + 1 < parts) part.jump[1].setZero();
            if (s1 <= whole.rigid[0] + model::kCoincidence || s0 >= whole.length - whole.rigid[1] - model::kCoincidence)
                for (double* k : {&part.ea, &part.gj, &part.eiy, &part.eiz}) *k *= detail::kRigid;
            const auto inside = [&](double x) {
                return x >= s0 - 1e-9 && (x < s1 - 1e-9 || i + 1 == parts);
            };
            part.forces.clear(), part.couples.clear(), part.spread.clear();
            for (const auto& p : whole.forces)
                if (inside(p.a)) part.forces.push_back({std::clamp(p.a - s0, 0.0, part.length), p.f});
            for (const auto& p : whole.couples)
                if (inside(p.a)) part.couples.push_back({std::clamp(p.a - s0, 0.0, part.length), p.m});
            for (const auto& u : whole.spread) {
                const double lo = std::max(u.a, s0), hi = std::min(u.b, s1);
                if (hi - lo <= model::kCoincidence / 10) continue;
                const auto at = [&](double x) -> Vec { return u.qa + (u.qb - u.qa) * ((x - u.a) / (u.b - u.a)); };
                part.spread.push_back({lo - s0, hi - s0, at(lo), at(hi)});
            }
            mesh.parts.push_back(std::move(part));
            previous = next;
        }
    }
    mesh.dofs = 6 * static_cast<int>(mesh.points.size());
    for (auto& e : mesh.parts)
        for (int side = 0; side < 2; ++side) {
            const unsigned release = e.release[side];
            const NodeId node = mesh.ids[e.node[side]];
            if (node && !(release & model::kReleaseMoment)) mesh.loose.erase(node);
            const bool sprung = !(release & model::kReleaseMoment) && e.spring[side] > 0;
            for (int k = 0; k < 6; ++k) {
                if (k == 3) continue;  // a torção não se libera
                const unsigned bit = k == 0 ? model::kReleaseAxial : k < 3 ? model::kReleaseShear
                                                                           : model::kReleaseMoment;
                if (!(release & bit) && !(sprung && k >= 4)) continue;
                e.own[6 * side + k] = mesh.dofs++;
                if (sprung && k >= 4)
                    mesh.springs.push_back({e.own[6 * side + k], 6 * e.node[side] + 3, e.r.row(k - 3).transpose(),
                                            e.spring[side]});
            }
        }
    for (const auto& [node, soil] : m.soilSprings()) {
        const auto at = mesh.index.find(node);
        if (at == mesh.index.end() || !m.supports().count(node)) continue;
        const auto s = held(m.supports().at(node));
        for (const auto& [k, stiffness] : {std::pair{2, soil.vertical}, std::pair{3, soil.aboutX}, std::pair{4, soil.aboutY}})
            if (s[static_cast<std::size_t>(k)]) mesh.ground[6 * at->second + k] = {mesh.dofs++, stiffness};
    }
    if (beds)
        for (const auto& bed : *beds) {
            std::vector<int> dofs;
            for (const NodeId node : bed.nodes) {
                const auto at = mesh.index.find(node);
                const bool there = at != mesh.index.end() && m.supports().count(node);
                const auto s = there ? held(m.supports().at(node)) : std::array<bool, 6>{};
                for (int k : {2, 3, 4}) dofs.push_back(there && s[static_cast<std::size_t>(k)] ? 6 * at->second + k : -1);
            }
            detail::couple(bed, dofs, mesh.dofs, [&](int dof, int floor) { mesh.ground[dof] = {floor, 0}; }, mesh.beds);
        }
    if (frames)
        for (const auto& frame : *frames) {
            std::vector<std::pair<int, double>> own;
            for (const NodeId node : frame.nodes) {
                const auto at = mesh.index.find(node);
                for (const auto& [k, sign] : kPlateDofs) own.push_back({at == mesh.index.end() ? -1 : 6 * at->second + k, sign});
            }
            for (std::size_t i = 0; i < own.size(); ++i)
                for (std::size_t j = 0; j < own.size(); ++j)
                    if (own[i].first >= 0 && own[j].first >= 0)
                        mesh.beds.push_back({own[i].first, own[j].first, own[i].second * own[j].second * frame.stiffness[i * own.size() + j]});
        }
    return mesh;
}

// Desloca os nós (imperfeições) e refaz a geometria dos trechos.
void reshape(Mesh& mesh, const std::vector<Vec>& moved) {
    mesh.points = moved;
    for (auto& e : mesh.parts) {
        const Vec x = mesh.points[e.node[1]] - mesh.points[e.node[0]];
        const double length = x.norm(), ratio = length / e.length;
        const Vec axis = x / length;
        Vec y = e.r.row(1).transpose();
        y -= y.dot(axis) * axis;
        y.normalize();
        e.r.row(0) = axis, e.r.row(1) = y, e.r.row(2) = axis.cross(y);
        for (auto& p : e.forces) p.a *= ratio;
        for (auto& p : e.couples) p.a *= ratio;
        for (auto& u : e.spread) u.a *= ratio, u.b *= ratio;
        e.length = length;
    }
}

template <class Matrix>
Sparse assemble(const Mesh& mesh, const Matrix& of, bool springs) {
    std::vector<Eigen::Triplet<double>> entries;
    entries.reserve(mesh.parts.size() * 200);
    for (std::size_t n = 0; n < mesh.parts.size(); ++n) {
        const Matrix12 k = of(n);
        const Rows row = rows(mesh.parts[n]);
        for (int i = 0; i < 12; ++i)
            for (int j = 0; j < 12; ++j) {
                if (k(i, j) == 0) continue;
                for (const auto& a : row[i])
                    for (const auto& b : row[j]) entries.emplace_back(a.dof, b.dof, a.weight * k(i, j) * b.weight);
            }
    }
    if (springs)
        for (const auto& [dof, soil] : mesh.ground) {
            const auto& [floor, k] = soil;
            entries.emplace_back(dof, dof, k), entries.emplace_back(floor, floor, k);
            entries.emplace_back(dof, floor, -k), entries.emplace_back(floor, dof, -k);
        }
    if (springs)
        for (const auto& t : mesh.beds) entries.emplace_back(t.a, t.b, t.k);
    if (springs)
        for (const auto& s : mesh.springs) {
            // Mola entre o giro do nó, projetado no eixo local, e o giro da ponta.
            std::vector<Term> difference = {{s.own, 1}};
            for (int i = 0; i < 3; ++i) difference.push_back({s.base + i, -s.axis(i)});
            for (const auto& a : difference)
                for (const auto& b : difference) entries.emplace_back(a.dof, b.dof, s.k * a.weight * b.weight);
        }
    Sparse k(mesh.dofs, mesh.dofs);
    k.setFromTriplets(entries.begin(), entries.end());
    return k;
}

// Diafragma rígido: os nós de um piso seguem o movimento de corpo rígido dele no
// plano. d = t·q, em que q são os graus do cálculo mais três por diafragma.
struct Tie {
    bool active = false;
    Sparse t;
    std::vector<bool> slave;  // graus de d que saem do sistema
    int size = 0;             // de q
    std::vector<std::vector<int>> floors;  // nós da malha de cada piso
    Eigen::VectorXd swell;    // d de um piso que se alonga livre, por unidade de deformação
    Sparse reduce(const Sparse& k) const { return active ? Sparse(t.transpose() * k * t) : k; }
    Eigen::VectorXd reduce(const Eigen::VectorXd& f) const { return active ? Eigen::VectorXd(t.transpose() * f) : f; }
    Eigen::VectorXd expand(const Eigen::VectorXd& q) const { return active ? Eigen::VectorXd(t * q) : q; }
};

// Rigidez e vínculos: nada aqui depende das cargas.
struct Frame {
    Sparse k;                // rigidez elástica, já com a ínfima dos giros soltos
    Sparse plain;            // sem ela, para as reações
    std::vector<bool> fixed;
    std::vector<bool> empty; // graus sem rigidez nenhuma
    Tie tie;
    std::vector<int> free;   // graus de q que entram no sistema
    std::unique_ptr<detail::Factor> factor;

    // floor: alongamento livre dos pisos rígidos, que se soma ao movimento de corpo rígido deles.
    detail::Solution solve(const Eigen::VectorXd& f, double floor = 0) const {
        const bool swells = floor != 0 && tie.active;
        auto out = factor->solve(tie.reduce(swells ? Eigen::VectorXd(f - k * tie.swell * floor) : f));
        if (out.d) out.d = tie.expand(*out.d);
        if (out.d && swells) *out.d += tie.swell * floor;
        return out;
    }
    // O mesmo sistema com outra rigidez (segunda ordem).
    detail::Solution solveWith(const Sparse& other, const Eigen::VectorXd& f, double floor = 0) const {
        const bool swells = floor != 0 && tie.active;
        auto out = detail::solveSystem(tie.reduce(other), tie.reduce(swells ? Eigen::VectorXd(f - other * tie.swell * floor) : f), free);
        if (out.d) out.d = tie.expand(*out.d);
        if (out.d && swells) *out.d += tie.swell * floor;
        return out;
    }
    // Fatorada só quando alguém pergunta pelos modos, e uma vez para todas as cargas.
    mutable std::once_flag asked;
    mutable std::unique_ptr<const detail::ModeSolver> solver;
    std::optional<std::vector<detail::Eigenmode>> modes(const Sparse& b, int count, double close = 0) const {
        std::call_once(asked, [&] { solver = std::make_unique<const detail::ModeSolver>(tie.reduce(k), free); });
        auto out = solver->largest(tie.reduce(b), count, close);
        if (out)
            for (auto& mode : *out) mode.shape = tie.expand(mode.shape);
        return out;
    }
};

Tie tieOf(const Mesh& mesh, const std::vector<bool>& fixed, const std::vector<std::vector<NodeId>>& diaphragms) {
    Tie out;
    out.slave.assign(static_cast<std::size_t>(mesh.dofs), false);
    out.size = mesh.dofs;
    out.swell = Eigen::VectorXd::Zero(mesh.dofs);
    std::vector<Eigen::Triplet<double>> entries;
    for (const auto& floor : diaphragms) {
        std::vector<int> points;
        Vec centre = Vec::Zero();
        for (NodeId node : floor) {
            const auto at = mesh.index.find(node);
            if (at == mesh.index.end()) continue;
            const auto base = static_cast<std::size_t>(6 * at->second);
            // Nó preso por um apoio, ou já em outro diafragma, fica como está.
            if (fixed[base] || fixed[base + 1] || fixed[base + 5] || out.slave[base]) continue;
            points.push_back(at->second);
            centre += mesh.points[static_cast<std::size_t>(at->second)];
        }
        if (points.size() < 2) continue;
        centre /= static_cast<double>(points.size());
        const int master = out.size;
        out.size += 3;
        out.active = true;
        out.floors.push_back(points);
        for (int point : points) {
            const Vec r = mesh.points[static_cast<std::size_t>(point)] - centre;
            const int base = 6 * point;
            entries.emplace_back(base, master, 1), entries.emplace_back(base, master + 2, -r.y());
            entries.emplace_back(base + 1, master + 1, 1), entries.emplace_back(base + 1, master + 2, r.x());
            entries.emplace_back(base + 5, master + 2, 1);
            out.swell(base) = r.x(), out.swell(base + 1) = r.y();
            for (int k : {0, 1, 5}) out.slave[static_cast<std::size_t>(base + k)] = true;
        }
    }
    if (!out.active) return out;
    for (int i = 0; i < mesh.dofs; ++i)
        if (!out.slave[static_cast<std::size_t>(i)]) entries.emplace_back(i, i, 1);
    out.t.resize(mesh.dofs, out.size);
    out.t.setFromTriplets(entries.begin(), entries.end());
    return out;
}

std::shared_ptr<const Frame> frameOf(const StructuralModel& m, const Mesh& mesh, const SpatialSettings& settings) {
    auto made = std::make_shared<Frame>();
    Frame& out = *made;
    out.plain = assemble(mesh, [&](std::size_t n) { return stiffness(mesh.parts[n]); }, true);
    out.fixed.assign(static_cast<std::size_t>(mesh.dofs), false);
    for (std::size_t i = 0; i < mesh.points.size(); ++i) {
        const NodeId node = mesh.ids[i];
        if (node && m.supports().count(node)) {
            const auto s = held(m.supports().at(node));
            for (std::size_t k = 0; k < 6; ++k)
                out.fixed[6 * i + k] = s[k] && !mesh.ground.count(static_cast<int>(6 * i + k));
        }
        if (settings.planar)
            for (std::size_t k : {1, 3, 5}) out.fixed[6 * i + k] = true;
    }
    for (const auto& [dof, soil] : mesh.ground) out.fixed[static_cast<std::size_t>(soil.first)] = true;
    // O giro que nenhuma barra segura é arbitrário: uma rigidez ínfima só impede
    // que o sistema fique singular.
    std::vector<Eigen::Triplet<double>> tiny;
    const auto settle = [&](std::size_t point) {
        for (int i = 3; i < 6; ++i) {
            const int dof = 6 * static_cast<int>(point) + i;
            tiny.emplace_back(dof, dof, 1e-7 * std::max(out.plain.coeff(dof, dof), 1.0));
        }
    };
    for (NodeId node : mesh.loose) settle(static_cast<std::size_t>(mesh.index.at(node)));
    for (int point : mesh.spinning) settle(static_cast<std::size_t>(point));
    Sparse regular(mesh.dofs, mesh.dofs);
    regular.setFromTriplets(tiny.begin(), tiny.end());
    out.k = out.plain + regular;
    if (!settings.planar) out.tie = tieOf(mesh, out.fixed, settings.diaphragms);
    out.empty.assign(static_cast<std::size_t>(mesh.dofs), false);
    for (int i = 0; i < mesh.dofs; ++i) {
        if (out.fixed[static_cast<std::size_t>(i)]) continue;
        if (out.k.coeff(i, i) == 0) out.empty[static_cast<std::size_t>(i)] = true;
        else if (!out.tie.active || !out.tie.slave[static_cast<std::size_t>(i)]) out.free.push_back(i);
    }
    for (int i = mesh.dofs; out.tie.active && i < out.tie.size; ++i) out.free.push_back(i);
    out.factor = std::make_unique<detail::Factor>(out.tie.reduce(out.k), out.free);
    return made;
}

struct System {
    std::shared_ptr<const Frame> frame;
    Eigen::VectorXd f;
    double floor = 0;  // alongamento livre dos pisos
    detail::Solution solve() const { return frame->solve(f, floor); }
};

// Falso: há carga sem barra que a receba. ready: rigidez já calculada.
bool build(const StructuralModel& m, const Mesh& mesh, const std::map<NodeId, NodeLoad>& nodal,
           const SpatialSettings& settings, double scale, System& out, std::shared_ptr<const Frame> ready = {}) {
    out.frame = ready ? std::move(ready) : frameOf(m, mesh, settings);
    out.floor = settings.strain.concrete;
    out.f = Eigen::VectorXd::Zero(mesh.dofs);
    for (const auto& e : mesh.parts) {
        const Vector12 local = equivalent(e);
        const Rows row = rows(e);
        for (int i = 0; i < 12; ++i)
            for (const auto& a : row[i]) out.f(a.dof) += a.weight * local(i);
    }
    for (const auto& [node, load] : nodal) {
        const auto found = mesh.index.find(node);
        if (found == mesh.index.end()) continue;
        const int base = 6 * found->second;
        out.f.segment<3>(base) += load.f;
        out.f.segment<3>(base + 3) += load.m;
    }
    for (int i = 0; i < mesh.dofs; ++i)
        if (out.frame->empty[static_cast<std::size_t>(i)] && std::abs(out.f(i)) > 1e-9 * scale) return false;
    return true;
}

Vector12 localDisplacement(const Member& e, const Eigen::VectorXd& d) {
    const Rows row = rows(e);
    Vector12 local = Vector12::Zero();
    for (int i = 0; i < 12; ++i)
        for (const auto& t : row[i]) local(i) += t.weight * d(t.dof);
    return local;
}

// Força normal de cada trecho (média das duas pontas; tração positiva).
std::vector<double> axialForces(const Mesh& mesh, const Eigen::VectorXd& d, double zero) {
    std::vector<double> out;
    out.reserve(mesh.parts.size());
    for (const auto& e : mesh.parts) {
        const Vector12 local = localDisplacement(e, d);
        const Vector12 end = stiffness(e) * local - equivalent(e);
        const double n = (end(6) - end(0)) / 2;
        out.push_back(std::abs(n) < zero ? 0 : n);
    }
    return out;
}

using Poly = std::array<double, 6>;

// p(a + h) como polinômio em h.
Poly shifted(const Poly& p, double a) {
    Poly out{};
    for (int i = 0; i < 6; ++i) {
        double term = p[i], power = 1;
        for (int k = i; k >= 0; --k) {  // binômio: coeficiente de h^k
            double choose = 1;
            for (int j = 0; j < i - k; ++j) choose *= static_cast<double>(i - j) / (j + 1);
            out[k] += term * choose * power;
            power *= a;
        }
    }
    return out;
}

// Deslocamento transversal pelas pontas (Hermite) mais a parcela da carga
// uniforme com as pontas engastadas.
Poly hermite(double v1, double t1, double v2, double t2, double L, double q, double ei) {
    const double c2 = (3 * (v2 - v1) / L - 2 * t1 - t2) / L;
    const double c3 = (2 * (v1 - v2) / L + t1 + t2) / (L * L);
    const double w = q / (24 * ei);
    return {v1, t1, c2 + w * L * L, c3 - 2 * w * L, w, 0};
}

// Trechos entre cargas, por equilíbrio a partir do início e integração. Na
// segunda ordem ("second"), o momento ganha a força normal vezes o deslocamento.
void recover(const Member& e, const Vector12& d, const Vector12& end, bool second, std::vector<Piece3d>& out) {
    std::set<double> cuts = {0, e.length};
    for (const auto& p : e.forces) cuts.insert(p.a);
    for (const auto& p : e.couples) cuts.insert(p.a);
    for (const auto& u : e.spread) cuts.insert({u.a, u.b});
    double n = -end(0), vy = end(1), vz = end(2), t = -end(3), my = end(4), mz = -end(5);
    double u = d(0), v = d(1), w = d(2), slopeV = d(5), slopeW = -d(4);
    const double axialForce = (end(6) - end(0)) / 2;
    Vec average = Vec::Zero();
    for (const auto& s : e.spread) average += (s.qa + s.qb) / 2 * ((s.b - s.a) / e.length);
    const Poly curveY = hermite(d(1), d(5), d(7), d(11), e.length, average.y(), e.eiz);
    const Poly curveZ = hermite(d(2), -d(4), d(8), -d(10), e.length, average.z(), e.eiy);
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
        piece.element = e.id, piece.s0 = e.offset + a, piece.s1 = e.offset + b;
        const Poly axial{n, -q.x(), -dq.x() / 2};
        Poly shearY{vy, q.y(), dq.y() / 2}, shearZ{vz, q.z(), dq.z() / 2};
        Poly momentZ{mz, vy, q.y() / 2, dq.y() / 6}, momentY{my, vz, q.z() / 2, dq.z() / 6};
        Poly movedV{v, slopeV, mz / (2 * e.eiz), vy / (6 * e.eiz), q.y() / (24 * e.eiz), dq.y() / (120 * e.eiz)};
        Poly movedW{w, slopeW, my / (2 * e.eiy), vz / (6 * e.eiy), q.z() / (24 * e.eiy), dq.z() / (120 * e.eiy)};
        const Poly linearZ = momentZ, linearY = momentY;
        if (second) {
            movedV = shifted(curveY, a), movedW = shifted(curveZ, a);
            for (int i = 0; i < 6; ++i) momentZ[i] += axialForce * movedV[i], momentY[i] += axialForce * movedW[i];
            momentZ[0] -= axialForce * d(1), momentY[0] -= axialForce * d(2);
            shearY = {}, shearZ = {};
            for (int i = 1; i < 6; ++i) shearY[i - 1] = i * momentZ[i], shearZ[i - 1] = i * momentY[i];
        }
        piece.effort = {axial, shearY, shearZ, Poly{t}, momentY, momentZ};
        piece.displacement = {Poly{u, n / e.ea + e.strain, -q.x() / (2 * e.ea), -dq.x() / (6 * e.ea)}, movedV, movedW};
        out.push_back(piece);
        n = evaluate(axial, h);
        const Poly forceY{vy, q.y(), dq.y() / 2}, forceZ{vz, q.z(), dq.z() / 2};
        vy = evaluate(forceY, h), vz = evaluate(forceZ, h);
        mz = evaluate(linearZ, h), my = evaluate(linearY, h);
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

// Forma de um modo: só deslocamentos, com o maior deles igual a 1.
std::vector<Piece3d> shapeOf(const Mesh& mesh, const Eigen::VectorXd& d) {
    std::vector<Piece3d> out;
    out.reserve(mesh.parts.size());
    double largest = 0, sign = 1;
    for (const auto& e : mesh.parts) {
        const Vector12 local = localDisplacement(e, d);
        Piece3d piece;
        piece.element = e.id, piece.s0 = e.offset, piece.s1 = e.offset + e.length;
        piece.displacement = {Poly{local(0), (local(6) - local(0)) / e.length},
                              hermite(local(1), local(5), local(7), local(11), e.length, 0, 1),
                              hermite(local(2), -local(4), local(8), -local(10), e.length, 0, 1)};
        for (int i = 0; i <= 4; ++i) {
            const auto moved = piece.moved(piece.s0 + e.length * i / 4);
            const Vec global = e.r.transpose() * Vec(moved[0], moved[1], moved[2]);
            if (global.norm() <= largest * (1 + 1e-9)) continue;
            largest = global.norm();
            int axis = 0;
            global.cwiseAbs().maxCoeff(&axis);
            sign = global(axis) < 0 ? -1 : 1;
        }
        out.push_back(piece);
    }
    if (largest > 0)
        for (auto& piece : out)
            for (auto& polynomial : piece.displacement)
                for (double& c : polynomial) c *= sign / largest;
    return out;
}

struct Buckled {
    std::vector<detail::Eigenmode> modes;  // μ = 1/λ
    std::vector<double> axial;
    System system;
};

std::optional<Buckled> buckle(const StructuralModel& m, const Mesh& mesh, const std::map<NodeId, NodeLoad>& nodal,
                              const SpatialSettings& settings, double scale, int count, const std::shared_ptr<const Frame>& frame = {}, double close = 0) {
    Buckled out;
    if (!build(m, mesh, nodal, settings, scale, out.system, frame)) return std::nullopt;
    const auto solution = out.system.solve();
    if (!solution.d || !solution.positive) return std::nullopt;
    out.axial = axialForces(mesh, *solution.d, 1e-9 * scale);
    // O contravento comprimido só afrouxa: não derruba a estrutura.
    for (std::size_t i = 0; i < mesh.parts.size(); ++i)
        if (const auto e = m.elements().find(mesh.parts[i].id); e != m.elements().end() && e->second.steel.tie) out.axial[i] = std::max(out.axial[i], 0.0);
    if (std::none_of(out.axial.begin(), out.axial.end(), [](double n) { return n < 0; })) return out;
    const Sparse g = assemble(mesh, [&](std::size_t n) { return Matrix12(-geometric(mesh.parts[n], out.axial[n])); },
                              false);
    auto modes = out.system.frame->modes(g, count, close);
    if (!modes) return std::nullopt;
    out.modes = std::move(*modes);
    return out;
}

// Maior compressão de cada barra.
std::map<ElementId, double> compressionOf(const Mesh& mesh, const std::vector<double>& axial) {
    std::map<ElementId, double> out;
    for (std::size_t i = 0; i < mesh.parts.size(); ++i) {
        double& n = out[mesh.parts[i].id];
        n = std::max(n, -axial[i]);
    }
    return out;
}

// limit: até que fator; share: que parte do trabalho da barra que mais trabalha no modo uma outra precisa ter para entrar.
std::optional<Stability> overloadOf(const Mesh& mesh, const Buckled& b, double zero, double limit = 1, double share = 0.1) {
    const double kLimit = limit + 1e-9;
    if (b.modes.empty() || 1 / b.modes.front().mu > kLimit) return std::nullopt;
    auto compression = compressionOf(mesh, b.axial);
    std::map<ElementId, double> flagged;  // barra -> menor fator em que participa
    for (const auto& mode : b.modes) {
        const double factor = 1 / mode.mu;
        if (factor > kLimit) break;
        std::map<ElementId, double> work;  // trabalho desestabilizante, −φᵀ Kg φ
        for (std::size_t i = 0; i < mesh.parts.size(); ++i) {
            const Vector12 d = localDisplacement(mesh.parts[i], mode.shape);
            work[mesh.parts[i].id] -= d.dot(geometric(mesh.parts[i], b.axial[i]) * d);
        }
        double largest = 0;
        for (const auto& [id, w] : work) largest = std::max(largest, w);
        for (const auto& [id, w] : work)
            if (w > share * largest && compression[id] > zero) flagged.emplace(id, factor);
    }
    Stability out{1 / b.modes.front().mu, {}};
    for (const auto& [id, factor] : flagged) out.bars.push_back({id, compression[id], factor * compression[id]});
    return out;
}

// Força horizontal das cargas e o acréscimo de momento pelas verticais, sobre os
// deslocamentos de primeira ordem (NBR 6118, 15.5.3).
std::array<std::optional<GammaZ>, 2> gammaZ(const StructuralModel& m, const Mesh& mesh,
                                            const std::map<NodeId, NodeLoad>& nodal, const Eigen::VectorXd& d,
                                            const std::vector<Piece3d>& pieces, double gammaF) {
    double base = 0, top = 0;
    bool first = true;
    for (const auto& [node, support] : m.supports()) {
        const double z = m.point3d(node).z;
        base = first ? z : std::min(base, z);
        first = false;
    }
    for (const auto& p : mesh.points) top = std::max(top, p.z() - base);
    double overturning[2] = {0, 0}, increment[2] = {0, 0}, horizontal[2] = {0, 0}, vertical = 0;
    const auto add = [&](const Vec& force, double z, double ux, double uy) {
        overturning[0] += force.x() * (z - base), overturning[1] += force.y() * (z - base);
        horizontal[0] += std::abs(force.x()), horizontal[1] += std::abs(force.y()), vertical += std::abs(force.z());
        increment[0] -= force.z() * ux, increment[1] -= force.z() * uy;
    };
    for (const auto& [node, load] : nodal) {
        const auto found = mesh.index.find(node);
        if (found == mesh.index.end()) continue;
        const int at = 6 * found->second;
        add(load.f, mesh.points[static_cast<std::size_t>(found->second)].z(), d(at), d(at + 1));
    }
    std::map<ElementId, std::vector<const Piece3d*>> own;
    for (const auto& piece : pieces) own[piece.element].push_back(&piece);
    for (const auto& e : mesh.parts) {
        const auto& mine = own[e.id];
        const Vec from = mesh.points[e.node[0]];
        const Vec axis = e.r.row(0).transpose();
        const auto at = [&](double x, const Vec& local) {
            Vec moved = Vec::Zero();
            for (const Piece3d* piece : mine)
                if (e.offset + x >= piece->s0 - 1e-9 && e.offset + x <= piece->s1 + 1e-9) {
                    const auto u = piece->moved(e.offset + x);
                    moved = e.r.transpose() * Vec(u[0], u[1], u[2]);
                    break;
                }
            add(e.r.transpose() * local, from.z() + axis.z() * x, moved.x(), moved.y());
        };
        for (const auto& p : e.forces) at(p.a, p.f);
        const double g = std::sqrt(0.6);
        const double points[] = {-g, 0, g}, weights[] = {5.0 / 9, 8.0 / 9, 5.0 / 9};
        for (const auto& u : e.spread)
            for (int i = 0; i < 3; ++i) {
                const double r = (points[i] + 1) / 2;
                at(u.a + (u.b - u.a) * r, (u.qa + (u.qb - u.qa) * r) * (weights[i] * (u.b - u.a) / 2));
            }
    }
    std::array<std::optional<GammaZ>, 2> out;
    for (int axis = 0; axis < 2; ++axis) {
        // Sem força horizontal resultante nesta direção, não há o que comparar. Só cargas verticais deixam um resto
        // de arredondamento, e a sucção igual em duas paredes opostas, um resto de menos de 1%: não contam.
        if (!(horizontal[axis] > 1e-9 * vertical) || !(std::abs(overturning[axis]) > 1e-2 * horizontal[axis] * top)) continue;
        GammaZ g;
        g.moment = gammaF * std::abs(overturning[axis]);
        g.increment = gammaF * gammaF * increment[axis] * (overturning[axis] < 0 ? -1 : 1);
        const double ratio = g.increment / g.moment;
        g.value = ratio < 0.99 ? 1 / (1 - ratio) : 100;
        out[static_cast<std::size_t>(axis)] = g;
    }
    return out;
}

std::vector<Storey3d> storeys(const StructuralModel& m, const Mesh& mesh, const Eigen::VectorXd& d) {
    struct Level { double z = 0, ux = 0, uy = 0; int count = 0; };
    std::vector<Level> levels;
    std::vector<std::pair<double, int>> nodes;
    for (const auto& [node, at] : mesh.index) nodes.emplace_back(m.point3d(node).z, at);
    std::sort(nodes.begin(), nodes.end());
    for (const auto& [z, at] : nodes) {
        if (levels.empty() || z - levels.back().z > 1e-4) levels.push_back({z});
        Level& level = levels.back();
        level.ux += d(6 * at), level.uy += d(6 * at + 1), ++level.count;
    }
    std::vector<Storey3d> out;
    if (levels.size() < 2) return out;
    double ux = levels[0].ux / levels[0].count, uy = levels[0].uy / levels[0].count;
    for (std::size_t i = 1; i < levels.size(); ++i) {
        const double x = levels[i].ux / levels[i].count, y = levels[i].uy / levels[i].count;
        out.push_back({levels[i].z, levels[i].z - levels[i - 1].z, x, y, x - ux, y - uy});
        ux = x, uy = y;
    }
    return out;
}

// residual: força que o piso rígido faz em cada nó dele.
std::vector<FloorPull> pullsOf(const Mesh& mesh, const Tie& tie, const Eigen::VectorXd& residual) {
    std::vector<FloorPull> out;
    for (const auto& floor : tie.floors)
        for (int axis = 0; axis < 2; ++axis) {
            std::vector<std::pair<double, double>> at;  // posição e força
            double low = 1e300, high = -1e300;
            for (int point : floor) {
                const Vec& p = mesh.points[static_cast<std::size_t>(point)];
                at.emplace_back(p(axis), residual(6 * point + axis));
                low = std::min(low, p(1 - axis)), high = std::max(high, p(1 - axis));
            }
            std::sort(at.begin(), at.end());
            FloorPull pull{mesh.points[static_cast<std::size_t>(floor.front())].z(), axis, 0, high - low, {}};
            const auto along = static_cast<std::size_t>(2 * axis), across = 2 - along;
            pull.box[along] = at.front().first, pull.box[along + 1] = at.back().first, pull.box[across] = low, pull.box[across + 1] = high;
            double left = 0;
            for (std::size_t i = 0; i + 1 < at.size(); ++i) {
                left += at[i].second;
                if (at[i + 1].first - at[i].first > 1e-3) pull.force = std::max(pull.force, left);
            }
            out.push_back(pull);
        }
    return out;
}

double scaleOf(const std::map<ElementId, Member>& members, const std::map<NodeId, NodeLoad>& nodal) {
    double total = 0;
    for (const auto& [node, load] : nodal) total += load.f.lpNorm<1>() + load.m.lpNorm<1>();
    for (const auto& [id, e] : members) {
        for (const auto& p : e.forces) total += p.f.lpNorm<1>();
        for (const auto& p : e.couples) total += p.m.lpNorm<1>();
        for (const auto& u : e.spread) total += (u.qa.lpNorm<1>() + u.qb.lpNorm<1>()) / 2 * (u.b - u.a);
    }
    return std::max(total, 1.0);
}

// Barras prontas, com cargas, e a conferência de que nada se move livremente.
struct Prepared {
    std::map<ElementId, Member> members;
    std::map<NodeId, NodeLoad> nodal;
    Mesh whole;  // um trecho por barra
    double scale = 1;
    slabs::FlatFrames frames;                 // as que entram neste cálculo
    std::vector<std::vector<double>> resting; // por piso, o movimento dos pilares só com as cargas verticais
    std::vector<std::string> errors, notes;
};

}

struct SpatialShared {
    std::mutex lock;
    std::map<int, std::shared_ptr<const Frame>> frames;  // por rigidez física e plano
    bool checked = false;
    std::string moving;  // resultado da conferência de mecanismos
};
std::shared_ptr<SpatialShared> sharedSpatial() { return std::make_shared<SpatialShared>(); }

namespace {
// A rigidez com um trecho por barra: a mesma em todas as combinações.
std::shared_ptr<const Frame> commonFrame(const StructuralModel& m, const Mesh& mesh, const SpatialSettings& settings, bool coupled) {
    if (!settings.shared) return {};
    const std::lock_guard hold(settings.shared->lock);
    auto& place = settings.shared->frames[(coupled ? 4 : 0) + (settings.planar ? 2 : 0) + (settings.physicalNonlinearity ? 1 : 0)];
    if (!place) place = frameOf(m, mesh, settings);
    return place;
}

// O mesmo com as barras divididas, para a flambagem.
std::shared_ptr<const Frame> finerFrame(const StructuralModel& m, const Mesh& mesh, const SpatialSettings& settings) {
    if (!settings.shared || !(settings.lean > 0) || settings.frames || settings.planar) return {};
    const std::lock_guard hold(settings.shared->lock);
    auto& place = settings.shared->frames[16 + (settings.physicalNonlinearity ? 1 : 0)];
    if (!place) place = frameOf(m, mesh, settings);
    return place;
}

std::vector<double> plateMotion(const slabs::FlatFrame& frame, const Mesh& mesh, const Eigen::VectorXd& d) {
    std::vector<double> out;
    for (const NodeId node : frame.nodes) {
        const auto at = mesh.index.find(node);
        for (const auto& [k, sign] : kPlateDofs) out.push_back(at == mesh.index.end() ? 0 : sign * d(6 * at->second + k));
    }
    return out;
}

// As lajes lisas entram com uma força que anula a reação delas às cargas verticais: o que sobra é só o
// efeito do vento, da temperatura e da segunda ordem.
void rest(Prepared& out, const StructuralModel& m, const SpatialSettings& settings) {
    if (!settings.frames || settings.planar) return;
    const bool windy = std::any_of(m.loads().begin(), m.loads().end(), [](const auto& item) {
        return model::isWind(item.second.action) && (item.second.value != 0 || item.second.endValue() != 0);
    });
    if (!windy && !settings.strain) return;
    StructuralModel still = m;
    std::array<double, model::kActions> vertical{};
    vertical[static_cast<std::size_t>(model::Action::Permanent)] = vertical[static_cast<std::size_t>(model::Action::Live)] = 1;
    still.scaleLoads(vertical);
    SpatialSettings plain = settings;
    plain.frames = {}, plain.strain = {};
    auto members = buildMembers(still, plain).members;
    std::map<NodeId, NodeLoad> nodal;
    placeLoads(still, members, nodal);
    const Mesh mesh = buildMesh(still, members, 1, plain.beds);
    System system;
    if (!build(still, mesh, nodal, plain, scaleOf(members, nodal), system, commonFrame(still, mesh, plain, false))) return;
    const auto solution = system.solve();
    if (!solution.d || !solution.positive) return;  // o cálculo principal dá o motivo
    out.frames = settings.frames;
    for (const auto& frame : *settings.frames) {
        const auto moved = plateMotion(frame, mesh, *solution.d);
        for (std::size_t i = 0; i < moved.size(); ++i) {
            double force = 0;
            for (std::size_t j = 0; j < moved.size(); ++j) force += frame.stiffness[i * moved.size() + j] * moved[j];
            const auto& [k, sign] = kPlateDofs[i % 3];
            auto& load = out.nodal[frame.nodes[i / 3]];
            (k < 3 ? load.f(k) : load.m(k - 3)) += sign * force;
        }
        out.resting.push_back(moved);
    }
}

std::vector<FloorSwing> swingsOf(const Prepared& p, const Mesh& mesh, const Eigen::VectorXd& d) {
    std::vector<FloorSwing> out;
    for (std::size_t f = 0; p.frames && f < p.frames->size(); ++f) {
        FloorSwing swing{(*p.frames)[f].z, plateMotion((*p.frames)[f], mesh, d)};
        for (std::size_t i = 0; i < swing.moved.size(); ++i) swing.moved[i] -= p.resting[f][i];
        out.push_back(std::move(swing));
    }
    return out;
}

Prepared prepare(const StructuralModel& m, const SpatialSettings& settings) {
    Prepared out;
    out.errors = detail::preconditions(m);
    if (!out.errors.empty()) return out;
    Stiffnesses built = buildMembers(m, settings);
    if (!built.errors.empty()) {
        out.errors = built.errors;
        return out;
    }
    out.members = std::move(built.members);
    out.notes = std::move(built.notes);
    placeLoads(m, out.members, out.nodal);
    out.scale = scaleOf(out.members, out.nodal);
    rest(out, m, settings);
    out.whole = buildMesh(m, out.members, 1, settings.beds, out.frames);
    const Mesh& mesh = out.whole;
    for (NodeId node : mesh.loose) {
        const auto s = m.supports().count(node) ? m.supports().at(node) : model::Support{};
        if (out.nodal.count(node) && out.nodal.at(node).m.norm() > 1e-9 * out.scale && !(s.rx && s.rz && s.rv)) {
            out.errors.push_back("Há um momento aplicado em uma ligação liberada, sem barra que o receba (N" +
                                 std::to_string(node) + ").");
            return out;
        }
    }
    std::vector<NodeId> nodes;
    for (NodeId node : mesh.ids)
        if (node) nodes.push_back(node);
    // No plano, as verificações do cálculo 2D já cobrem os mecanismos.
    if (!settings.planar) {
        std::string moving;
        if (settings.shared) {
            const std::lock_guard hold(settings.shared->lock);
            if (!settings.shared->checked) settings.shared->moving = mechanism(m, out.members, nodes, mesh.loose);
            settings.shared->checked = true;
            moving = settings.shared->moving;
        } else {
            moving = mechanism(m, out.members, nodes, mesh.loose);
        }
        if (!moving.empty())
            out.errors.push_back("Estrutura instável (mecanismo): " + moving +
                                 ". Em 3D os apoios precisam travar também Y e os giros fora do plano: "
                                 "um engaste (trava tudo) resolve na maioria dos casos.");
    }
    return out;
}

const char* const kIllConditioned =
    "O sistema está mal condicionado para um resultado confiável. "
    "Verifique elementos muito curtos ou rigidezes muito diferentes.";
const char* const kUnstable =
    "As cargas chegam à carga crítica de flambagem: não há equilíbrio estável em segunda ordem. "
    "Use a análise de flambagem para ver o fator crítico.";

// Trechos, extremos, deslocamentos nos nós e reações.
void complete(Results3d& r, const StructuralModel& m, const Mesh& mesh, const Sparse& k, const Eigen::VectorXd& f,
              const Eigen::VectorXd& d, const std::vector<double>* axial, double scale) {
    for (std::size_t n = 0; n < mesh.parts.size(); ++n) {
        const Member& e = mesh.parts[n];
        const Vector12 local = localDisplacement(e, d);
        Matrix12 stiff = stiffness(e);
        if (axial) stiff += geometric(e, (*axial)[n]);
        const Vector12 end = stiff * local - equivalent(e);
        recover(e, local, end, axial != nullptr, r.pieces);
    }
    const Eigen::VectorXd residual = k * d - f;
    // O Y dos giros e momentos é mostrado anti-horário visto de frente.
    const auto shown = [](int i, double v) { return i == 4 ? -v : v; };
    const double zero = 1e-9 * scale;
    for (const auto& [node, at] : mesh.index) {
        const int base = 6 * at;
        Displacement3d moved{node, {}};
        for (int i = 0; i < 6; ++i)
            moved.value[i] = mesh.loose.count(node) && i >= 3 ? 0 : shown(i, d(base + i));
        r.displacements.push_back(moved);
        if (!m.supports().count(node)) continue;
        Reaction3d reaction{node, held(m.supports().at(node)), {}};
        for (int i = 0; i < 6; ++i) {
            const auto soil = mesh.ground.find(base + i);
            const double value = residual(soil == mesh.ground.end() ? base + i : soil->second.first);
            if (reaction.restrained[i] && std::abs(value) >= zero) reaction.value[i] = shown(i, value);
        }
        r.reactions.push_back(reaction);
    }
    summarize(r, scale);
}

// γz sempre com a rigidez reduzida da NBR 6118 (15.7.3), peça como a análise
// principal estiver configurada.
std::array<std::optional<GammaZ>, 2> gammaZWithCracking(const StructuralModel& m, SpatialSettings settings) {
    settings.physicalNonlinearity = true;
    const Prepared p = prepare(m, settings);
    System system;
    if (!p.errors.empty() ||
        !build(m, p.whole, p.nodal, settings, p.scale, system, commonFrame(m, p.whole, settings, p.frames != nullptr)))
        return {};
    const auto solution = system.solve();
    if (!solution.d || !solution.positive) return {};
    Results3d r;
    complete(r, m, p.whole, system.frame->plain, system.f, *solution.d, nullptr, p.scale);
    return gammaZ(m, p.whole, p.nodal, *solution.d, r.pieces, settings.gammaF);
}

double largestMoment(const std::vector<Piece3d>& pieces) {
    double out = 0;
    for (const auto& p : pieces)
        for (int i = 0; i <= 8; ++i) {
            const double s = p.s0 + (p.s1 - p.s0) * i / 8;
            out = std::max(out, std::hypot(p.at(Effort::MomentY, s), p.at(Effort::MomentZ, s)));
        }
    return out;
}

double lateral(const Mesh& mesh, const Eigen::VectorXd& d) {
    double out = 0;
    for (const auto& [node, at] : mesh.index) out = std::max(out, std::hypot(d(6 * at), d(6 * at + 1)));
    return out;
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
    SpatialSettings settings;
    settings.torsionStiffness = torsionStiffness;
    return analyzeSpatial(m, settings);
}

SpatialAnalysis analyzeSpatial(const StructuralModel& m, const SpatialSettings& settings) {
    SpatialAnalysis out;
    if (settings.type == AnalysisType::LargeDisplacement) {
        out.errors.push_back("A análise de grandes deslocamentos só existe no plano. Em 3D, use a P-Delta.");
        return out;
    }
    Prepared p = prepare(m, settings);
    if (!p.errors.empty()) {
        out.errors = p.errors;
        return out;
    }
    const double scale = p.scale, zero = 1e-9 * scale;
    System first;
    if (!build(m, p.whole, p.nodal, settings, scale, first, commonFrame(m, p.whole, settings, p.frames != nullptr))) {
        out.errors.push_back("Há uma carga aplicada em uma ligação liberada, sem barra que a receba.");
        return out;
    }
    const auto solution = first.solve();
    if (!solution.d || !solution.positive) {
        out.errors.push_back(kIllConditioned);
        return out;
    }

    Results3d linear;
    linear.notes = p.notes;
    complete(linear, m, p.whole, first.frame->plain, first.f, *solution.d, nullptr, scale);
    if (settings.gammaZ) linear.gammaZ = gammaZWithCracking(m, settings);
    linear.storeys = storeys(m, p.whole, *solution.d);
    linear.swings = swingsOf(p, p.whole, *solution.d);
    if (settings.strain) linear.pulls = pullsOf(p.whole, first.frame->tie, first.frame->plain * *solution.d - first.f);

    const int divisions = divisionsFor(p.members.size());
    // Antes de qualquer tipo de análise: as cargas passam da crítica?
    std::optional<Buckled> check;
    Mesh fine;
    const bool wanted = settings.type != AnalysisType::Linear || settings.checkStability;
    if (wanted) fine = buildMesh(m, p.members, divisions, settings.beds, p.frames);
    if (settings.checkStability || settings.type == AnalysisType::Buckling || settings.bow != 0 || settings.lean > 0) {
        if (!wanted) fine = buildMesh(m, p.members, divisions, settings.beds, p.frames);
        // Nas combinações basta o fator com 0,3%: o motivo é achar quem está perto.
        const bool quick = settings.lean > 0 && !settings.checkStability && settings.type != AnalysisType::Buckling && settings.bow == 0;
        check = buckle(m, fine, p.nodal, settings, scale, quick ? 2 : 4, finerFrame(m, fine, settings), quick ? 0.003 : 0);
        if (check && (settings.checkStability || settings.type == AnalysisType::Buckling || settings.bow != 0)) out.overload = overloadOf(fine, *check, zero);
        if (check && settings.lean > 0) linear.lean = overloadOf(fine, *check, zero, settings.lean, 0.5);
        if (!check) linear.notes.push_back("Não foi possível verificar se as cargas passam da crítica de flambagem.");
    }

    Results3d r;
    if (settings.type == AnalysisType::Linear) {
        r = std::move(linear);
    } else if (settings.type == AnalysisType::Buckling) {
        if (!check) {
            out.errors.push_back("Não foi possível obter os modos de flambagem desta estrutura.");
            return out;
        }
        if (check->modes.empty()) {
            out.errors.push_back("Nenhuma barra está comprimida: com estas cargas não há flambagem.");
            return out;
        }
        r = std::move(linear);
        for (const auto& mode : check->modes) r.modes.push_back({1 / mode.mu, shapeOf(fine, mode.shape)});
        for (const auto& [id, n] : compressionOf(fine, check->axial)) {
            if (n <= zero) continue;
            const Member& e = p.members.at(id);
            const double critical = r.modes.front().factor * n;
            const double length = std::numbers::pi * std::sqrt(std::min(e.eiy, e.eiz) / critical);
            r.compressed.push_back({id, n, critical, length, length / e.length});
        }
    } else {  // P-Delta
        std::vector<std::string> notes = linear.notes;
        Mesh mesh = std::move(fine);
        if (settings.plumb != 0 || settings.bow != 0) {
            std::vector<Vec> moved = mesh.points;
            if (settings.bow != 0) {
                if (!check || check->modes.empty()) {
                    notes.push_back("Não há barras comprimidas: a imperfeição com a forma do 1º modo foi ignorada.");
                } else {
                    const auto& shape = check->modes.front().shape;
                    double largest = 0;
                    for (std::size_t i = 0; i < mesh.points.size(); ++i)
                        largest = std::max(largest, shape.segment<3>(6 * static_cast<int>(i)).norm());
                    for (std::size_t i = 0; i < mesh.points.size() && largest > 0; ++i)
                        moved[i] += settings.bow / largest * shape.segment<3>(6 * static_cast<int>(i));
                }
            }
            double base = mesh.points.front().z();
            for (const auto& point : mesh.points) base = std::min(base, point.z());
            const Vec way = settings.plumbAxis == 1 ? Vec::UnitY() : Vec::UnitX();
            for (std::size_t i = 0; i < moved.size(); ++i)
                moved[i] += way * (settings.plumb * (mesh.points[i].z() - base));
            reshape(mesh, moved);
            notes.push_back("Há imperfeições iniciais: os deslocamentos são medidos a partir da posição imperfeita.");
        }
        System system;
        if (!build(m, mesh, p.nodal, settings, scale, system)) {
            out.errors.push_back(kIllConditioned);
            return out;
        }
        const auto start = system.solve();
        if (!start.d || !start.positive) {
            out.errors.push_back(kIllConditioned);
            return out;
        }
        std::vector<double> axial = axialForces(mesh, *start.d, zero), used;
        Eigen::VectorXd d;
        bool converged = false;
        for (int iteration = 0; iteration < 100 && !converged; ++iteration) {
            const Sparse g = assemble(mesh, [&](std::size_t n) { return geometric(mesh.parts[n], axial[n]); }, false);
            const auto next = system.frame->solveWith(system.frame->k + g, system.f, system.floor);
            if (!next.d || !next.positive) {
                out.errors.push_back(kUnstable);
                return out;
            }
            d = *next.d;
            used = axial;
            // Forças normais com o termo geométrico no equilíbrio: a axial não muda nele.
            axial = axialForces(mesh, d, zero);
            double change = 0, size = scale;
            for (std::size_t i = 0; i < axial.size(); ++i) {
                change = std::max(change, std::abs(axial[i] - used[i]));
                size = std::max(size, std::abs(axial[i]));
            }
            converged = change <= 1e-7 * size;
        }
        if (!converged) {
            out.errors.push_back(kUnstable);
            return out;
        }
        r.notes = notes;
        const Sparse g = assemble(mesh, [&](std::size_t n) { return geometric(mesh.parts[n], used[n]); }, false);
        const Sparse total = system.frame->plain + g;
        complete(r, m, mesh, total, system.f, d, &used, scale);
        r.gammaZ = linear.gammaZ, r.pulls = linear.pulls, r.lean = linear.lean;
        r.swings = swingsOf(p, mesh, d);
        r.storeys = storeys(m, mesh, d);
        r.firstOrder = Results::FirstOrder{largestMoment(linear.pieces), lateral(p.whole, *solution.d)};
        r.notes.push_back("Análise de segunda ordem (P-Delta): momentos e deslocamentos já incluem o efeito das "
                          "forças normais na estrutura deslocada.");
    }
    r.type = settings.type;
    r.rigidJoints = settings.rigidJoints;
    if (m.loads().empty()) r.notes.push_back("Não há cargas: todos os resultados são zero.");
    for (const auto& [id, n] : m.nodes())
        if (!p.whole.index.count(id))
            r.notes.push_back("O nó N" + std::to_string(id) + " não pertence a nenhum elemento e foi ignorado.");
    if (settings.physicalNonlinearity)
        r.notes.push_back("Não linearidade física aproximada (NBR 6118, 15.7.3): EI das barras de concreto "
                          "reduzido a 0,8 nos pilares e 0,4 nas demais, sobre o módulo informado.");
    out.results = std::move(r);
    return out;
}

namespace {
Vibration vibrateLoaded(const StructuralModel& m, const VibrationSettings& settings,
                        const std::vector<std::vector<NodeId>>& diaphragms);
}

Vibration vibrate(const StructuralModel& m, const VibrationSettings& settings) {
    Vibration out;
    // Lajes, escadas e elevadores entram como cargas (e, portanto, massa) nas vigas; reservatórios e consolos, nos pilares.
    if (works::loadsBuilding(m)) {
        StructuralModel with = m;
        const auto poured = works::pour(with, m, true);
        out.errors = poured.errors;
        return poured.errors.empty() ? vibrate(with, settings) : out;
    }
    if (stairs::any(m)) {
        const stairs::Floors floor = stairs::pour(m, true, {settings.slabMesh, settings.torsionStiffness, false});
        if (!floor.errors.empty()) {
            out.errors = floor.errors;
            return out;
        }
        return vibrateLoaded(floor.model, settings, settings.diaphragm ? slabs::diaphragms(m)
                                                                       : std::vector<std::vector<NodeId>>{});
    }
    return vibrateLoaded(m, settings, {});
}

namespace {
Vibration vibrateLoaded(const StructuralModel& m, const VibrationSettings& settings,
                        const std::vector<std::vector<NodeId>>& diaphragms) {
    Vibration out;
    SpatialSettings spatial;
    spatial.diaphragms = diaphragms;
    spatial.planar = settings.planar;
    spatial.torsionStiffness = settings.torsionStiffness;
    spatial.physicalNonlinearity = settings.physicalNonlinearity;
    spatial.rigidJoints = settings.rigidJoints;
    spatial.beds = settings.beds;
    Prepared p = prepare(m, spatial);
    if (!p.errors.empty()) {
        out.errors = p.errors;
        return out;
    }
    const Mesh mesh = buildMesh(m, p.members, divisionsFor(p.members.size()), settings.beds, settings.frames);
    System system;
    if (!build(m, mesh, p.nodal, spatial, p.scale, system)) {
        out.errors.push_back("Há uma carga aplicada em uma ligação liberada, sem barra que a receba.");
        return out;
    }
    // Massa: o peso das barras sempre, e a parcela pedida das cargas para baixo.
    std::vector<double> perMetre(mesh.parts.size(), 0);
    std::vector<double> lumped(mesh.points.size(), 0);
    for (std::size_t n = 0; n < mesh.parts.size(); ++n) {
        const Member& e = mesh.parts[n];
        perMetre[n] = e.mass;
        for (const auto& u : e.spread) {
            const double down = -(e.r.transpose() * ((u.qa + u.qb) / 2)).z();
            if (down > 0) perMetre[n] += settings.loadsAsMass * down / kGravity * (u.b - u.a) / e.length;
        }
        for (const auto& f : e.forces) {
            const double down = -(e.r.transpose() * f.f).z();
            if (down > 0) lumped[static_cast<std::size_t>(e.node[f.a < e.length / 2 ? 0 : 1])] +=
                settings.loadsAsMass * down / kGravity;
        }
    }
    for (const auto& [node, load] : p.nodal)
        if (const auto at = mesh.index.find(node); at != mesh.index.end() && load.f.z() < 0)
            lumped[static_cast<std::size_t>(at->second)] += -settings.loadsAsMass * load.f.z() / kGravity;
    Sparse mass = assemble(mesh, [&](std::size_t n) { return massMatrix(mesh.parts[n], perMetre[n]); }, false);
    std::vector<Eigen::Triplet<double>> points;
    for (std::size_t i = 0; i < lumped.size(); ++i)
        for (int k = 0; k < 3 && lumped[i] > 0; ++k) {
            const int dof = 6 * static_cast<int>(i) + k;
            points.emplace_back(dof, dof, lumped[i]);
        }
    Sparse extra(mesh.dofs, mesh.dofs);
    extra.setFromTriplets(points.begin(), points.end());
    mass += extra;
    for (std::size_t n = 0; n < mesh.parts.size(); ++n) out.totalMass += perMetre[n] * mesh.parts[n].length;
    for (double value : lumped) out.totalMass += value;
    if (!(out.totalMass > 0)) {
        out.errors.push_back("A estrutura não tem massa: informe o peso específico dos materiais ou cargas "
                             "verticais.");
        return out;
    }
    const auto modes = system.frame->modes(mass, std::max(1, settings.modes));
    if (!modes || modes->empty()) {
        out.errors.push_back("Não foi possível obter os modos de vibração desta estrutura.");
        return out;
    }
    for (const auto& mode : *modes) {
        VibrationMode v;
        v.frequency = 1 / std::sqrt(mode.mu) / (2 * std::numbers::pi);
        v.pieces = shapeOf(mesh, mode.shape);
        // Massa efetiva em cada direção, como fração da massa total.
        const Eigen::VectorXd mphi = mass * mode.shape;
        const double modal = mode.shape.dot(mphi);
        for (int axis = 0; axis < 3; ++axis) {
            Eigen::VectorXd r = Eigen::VectorXd::Zero(mesh.dofs);
            for (std::size_t i = 0; i < mesh.points.size(); ++i) r(6 * static_cast<int>(i) + axis) = 1;
            // Ligações liberadas têm graus próprios, que acompanham a translação.
            for (const auto& e : mesh.parts)
                for (int side = 0; side < 2; ++side)
                    for (int k = 0; k < 3; ++k)
                        if (e.own[6 * side + k] >= 0) r(e.own[6 * side + k]) = e.r(k, axis);
            const double total = r.dot(mass * r);
            const double gamma = r.dot(mphi);
            v.massShare[static_cast<std::size_t>(axis)] = total > 0 && modal > 0 ? gamma * gamma / modal / total : 0;
        }
        out.modes.push_back(std::move(v));
    }
    out.notes = p.notes;
    return out;
}
}
}
