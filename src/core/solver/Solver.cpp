#include "core/solver/Solver.h"

#include <Eigen/Dense>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace viga::solver {
namespace {
using model::ElementId;
using model::LoadType;
using model::NodeId;
using model::StructuralModel;

struct Degrees {
    int v = -1, left = -1, right = -1;  // left == right fora de rótulas
};

// Cargas aplicadas no interior de um elemento, em distâncias desde o nó inicial.
struct ElementLoads {
    struct Point { double a, value; };
    struct Uniform { double a, b, q; };
    std::vector<Point> forces, moments;
    std::vector<Uniform> uniform;
};

// Elementos em ordem de X.
std::vector<ElementId> ordered(const StructuralModel& m) {
    std::vector<ElementId> ids;
    for (const auto& [id, e] : m.elements()) ids.push_back(id);
    std::sort(ids.begin(), ids.end(), [&m](ElementId a, ElementId b) {
        return m.nodes().at(m.elements().at(a).start).x < m.nodes().at(m.elements().at(b).start).x;
    });
    return ids;
}

std::string list(const std::vector<ElementId>& ids) {
    std::string out;
    for (ElementId id : ids) out += (out.empty() ? "E" : ", E") + std::to_string(id);
    return out;
}

// Mecanismo: existe movimento sem deformar nenhum elemento. Cada grupo de
// elementos ligados sem rótula move-se como corpo rígido v = c0 + c1·x. A
// verificação só usa geometria, portanto não depende de E, I nem de arredondamentos
// da matriz de rigidez. Devolve os elementos que podem se mover.
std::vector<ElementId> movable(const StructuralModel& m) {
    const auto ids = ordered(m);
    std::map<ElementId, int> body;
    std::map<NodeId, std::vector<int>> touching;
    int bodies = 0;
    for (ElementId id : ids) {
        const auto& e = m.elements().at(id);
        const auto& previous = touching[e.start];
        const bool joined = !previous.empty() && !m.hinges().count(e.start);
        body[id] = joined ? previous.front() : bodies++;
        touching[e.start].push_back(body[id]);
        touching[e.end].push_back(body[id]);
    }
    const double origin = m.nodes().at(m.elements().at(ids.front()).start).x;
    double span = 0;
    for (const auto& [node, list_] : touching) span = std::max(span, m.nodes().at(node).x - origin);

    std::vector<Eigen::RowVectorXd> rows;
    const auto row = [&] { return Eigen::RowVectorXd::Zero(2 * bodies).eval(); };
    for (const auto& [node, around] : touching) {
        const double x = (m.nodes().at(node).x - origin) / span;
        if (around.size() == 2 && around[0] != around[1]) {  // continuidade na rótula
            auto r = row();
            r(2 * around[0]) = 1, r(2 * around[0] + 1) = x;
            r(2 * around[1]) = -1, r(2 * around[1] + 1) = -x;
            rows.push_back(r);
        }
        if (!m.supports().count(node)) continue;
        const auto support = m.supports().at(node);
        if (support.uy) {
            auto r = row();
            r(2 * around[0]) = 1, r(2 * around[0] + 1) = x;
            rows.push_back(r);
        }
        if (support.rz) {
            auto r = row();
            r(2 * around[0] + 1) = 1;
            rows.push_back(r);
        }
    }
    Eigen::MatrixXd c = Eigen::MatrixXd::Zero(std::max<std::size_t>(rows.size(), 1), 2 * bodies);
    for (std::size_t i = 0; i < rows.size(); ++i) c.row(i) = rows[i];
    Eigen::FullPivLU<Eigen::MatrixXd> lu(c);
    lu.setThreshold(1e-10);
    if (lu.dimensionOfKernel() == 0) return {};
    const Eigen::MatrixXd modes = lu.kernel();
    std::vector<ElementId> out;
    for (ElementId id : ids)
        if (modes.row(2 * body[id]).norm() + modes.row(2 * body[id] + 1).norm() > 1e-8) out.push_back(id);
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<std::string> preconditions(const StructuralModel& m) {
    std::vector<std::string> errors = m.diagnose();
    if (m.elements().empty()) {
        errors.push_back("Não há elementos para calcular.");
        return errors;
    }
    std::vector<ElementId> noMaterial, noSection;
    for (const auto& [id, e] : m.elements()) {
        if (!m.materials().count(e.material)) noMaterial.push_back(id);
        if (!m.sections().count(e.section)) noSection.push_back(id);
    }
    if (!noMaterial.empty()) errors.push_back("Defina o material de: " + list(noMaterial) + ".");
    if (!noSection.empty()) errors.push_back("Defina a seção de: " + list(noSection) + ".");
    for (NodeId node : m.hinges())
        if (m.supports().count(node) && m.supports().at(node).rz)
            errors.push_back("O nó N" + std::to_string(node) + " tem rótula e um apoio que impede o giro.");
    return errors;
}

// Forças nodais equivalentes (funções de forma cúbicas de Hermite).
Eigen::Vector4d equivalent(const ElementLoads& loads, double length) {
    Eigen::Vector4d f = Eigen::Vector4d::Zero();
    const double L = length;
    for (const auto& p : loads.forces) {
        const double s = p.a / L;
        f += p.value * Eigen::Vector4d(1 - 3 * s * s + 2 * s * s * s, L * (s - 2 * s * s + s * s * s),
                                       3 * s * s - 2 * s * s * s, L * (s * s * s - s * s));
    }
    for (const auto& p : loads.moments) {  // trabalho do momento: derivada das funções de forma
        const double s = p.a / L;
        f += p.value * Eigen::Vector4d((6 * s * s - 6 * s) / L, 1 - 4 * s + 3 * s * s,
                                       (6 * s - 6 * s * s) / L, 3 * s * s - 2 * s);
    }
    const auto integral = [L](double s) {  // primitiva das funções de forma
        const double s2 = s * s, s3 = s2 * s, s4 = s3 * s;
        return Eigen::Vector4d(L * (s - s3 + s4 / 2), L * L * (s2 / 2 - 2 * s3 / 3 + s4 / 4),
                               L * (s3 - s4 / 2), L * L * (s4 / 4 - s3 / 3));
    };
    for (const auto& u : loads.uniform) f += u.q * (integral(u.b / L) - integral(u.a / L));
    return f;
}

// Percorre o elemento a partir das forças na extremidade esquerda (equilíbrio).
void recover(std::vector<Piece>& out, ElementId id, double x, double length, const ElementLoads& loads,
             const Eigen::Vector4d& end) {
    std::set<double> cuts = {0, length};
    for (const auto& p : loads.forces) cuts.insert(p.a);
    for (const auto& p : loads.moments) cuts.insert(p.a);
    for (const auto& u : loads.uniform) cuts.insert({u.a, u.b});
    double shear = end(0), moment = -end(1);
    for (auto at = cuts.begin(); std::next(at) != cuts.end(); ++at) {
        const double a = *at, b = *std::next(at), h = b - a;
        for (const auto& p : loads.forces)
            if (p.a == a) shear += p.value;
        for (const auto& p : loads.moments)
            if (p.a == a) moment -= p.value;  // momento anti-horário: salto para baixo
        if (h <= model::kCoincidence / 10) continue;
        double q = 0;
        for (const auto& u : loads.uniform)
            if (u.a <= a + h / 2 && a + h / 2 <= u.b) q += u.q;
        out.push_back({id, x + a, x + b, shear, q, moment});
        moment += shear * h + q * h * h / 2;
        shear += q * h;
    }
}

void extremes(Results& r, double forceScale) {
    // Resíduos de arredondamento não contam como esforço.
    const double zero = 1e-9 * forceScale;
    for (auto& p : r.pieces) {
        for (double* v : {&p.v0, &p.m0})
            if (std::abs(*v) < zero) *v = 0;
    }
    bool first = true;
    const auto consider = [&](double x, double v, double m) {
        if (std::abs(v) < zero) v = 0;
        if (std::abs(m) < zero) m = 0;
        const double tie = zero;
        if (first || v > r.maxShear.value + tie) r.maxShear = {v, x};
        if (first || v < r.minShear.value - tie) r.minShear = {v, x};
        if (first || m > r.maxMoment.value + tie) r.maxMoment = {m, x};
        if (first || m < r.minMoment.value - tie) r.minMoment = {m, x};
        first = false;
    };
    for (const auto& p : r.pieces) {
        consider(p.x0, p.shear(p.x0), p.moment(p.x0));
        consider(p.x1, p.shear(p.x1), p.moment(p.x1));
        if (p.q != 0) {  // momento extremo onde o cortante se anula
            const double x = p.x0 - p.v0 / p.q;
            if (x > p.x0 && x < p.x1) consider(x, 0, p.moment(x));
        }
    }
}
}

std::vector<KeyPoint> keyPoints(const Results& r, bool moment) {
    std::vector<KeyPoint> out;
    if (r.pieces.empty()) return out;
    const auto value = [moment](const Piece& p, double x) { return moment ? p.moment(x) : p.shear(x); };
    double largest = 1, largestShear = 1, largestLoad = 1;
    for (const auto& p : r.pieces) {
        for (double x : {p.x0, p.x1}) {
            largest = std::max(largest, std::abs(value(p, x)));
            largestShear = std::max(largestShear, std::abs(p.shear(x)));
        }
        largestLoad = std::max(largestLoad, std::abs(p.q));
    }
    const double zero = 1e-6 * largest, zeroShear = 1e-6 * largestShear, zeroLoad = 1e-9 * largestLoad;
    const auto add = [&](double x, double v, int side) {
        if (std::abs(v) > zero) out.push_back({x, v, side});
    };

    add(r.pieces.front().x0, value(r.pieces.front(), r.pieces.front().x0), 1);
    for (std::size_t i = 0; i < r.pieces.size(); ++i) {
        const Piece& p = r.pieces[i];
        if (moment && p.q != 0) {  // extremo local onde o cortante se anula
            const double x = p.x0 - p.v0 / p.q;
            if (x > p.x0 + 1e-9 && x < p.x1 - 1e-9) add(x, p.moment(x), 0);
        }
        const double left = value(p, p.x1);
        if (i + 1 == r.pieces.size()) {
            add(p.x1, left, -1);
            break;
        }
        const Piece& next = r.pieces[i + 1];
        const double right = value(next, next.x0);
        if (next.x0 - p.x1 > 1e-9 || std::abs(left - right) > zero) {  // vão solto ou salto
            add(p.x1, left, -1);
            add(next.x0, right, 1);
            continue;
        }
        bool relevant = std::abs(p.q - next.q) > zeroLoad;
        if (moment) {
            const double vl = p.shear(p.x1), vr = next.v0;
            relevant = relevant || std::abs(vl - vr) > zeroShear ||
                       (std::abs(vr) <= zeroShear && (p.q != 0 || next.q != 0));
        }
        if (relevant) add(p.x1, left, 0);
    }
    return out;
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
    if (const auto loose = movable(m); !loose.empty()) {
        out.errors.push_back("Estrutura instável (mecanismo): " + list(loose) +
                             " pode(m) se mover sem deformar. Acrescente apoios ou retire rótulas.");
        return out;
    }

    // Numeração dos graus de liberdade, da esquerda para a direita.
    const auto ids = ordered(m);
    std::map<NodeId, Degrees> dof;
    std::vector<NodeId> nodes;  // somente nós ligados a elementos, em ordem de X
    int count = 0;
    for (ElementId id : ids) {
        const auto& e = m.elements().at(id);
        for (NodeId node : {e.start, e.end}) {
            if (dof.count(node)) continue;
            Degrees d;
            d.v = count++;
            d.left = count++;
            d.right = m.hinges().count(node) ? count++ : d.left;
            dof[node] = d;
            nodes.push_back(node);
        }
    }

    Eigen::MatrixXd K = Eigen::MatrixXd::Zero(count, count);
    Eigen::VectorXd F = Eigen::VectorXd::Zero(count);
    std::map<ElementId, ElementLoads> spans;
    double total = 0;  // ordem de grandeza das cargas, para tratar arredondamentos

    for (const auto& [id, load] : m.loads()) {
        if (load.node) {
            const Degrees& d = dof.at(load.node);
            F(load.type == LoadType::PointMoment ? d.left : d.v) += load.value;
            total += std::abs(load.value);
            continue;
        }
        for (const auto& s : load.segments) {
            const double L = m.length(s.element);
            const double a = std::clamp(s.a, 0.0, L), b = std::clamp(s.b, 0.0, L);
            if (load.type == LoadType::PointForce) spans[s.element].forces.push_back({a, load.value});
            else if (load.type == LoadType::PointMoment) spans[s.element].moments.push_back({a, load.value});
            else spans[s.element].uniform.push_back({a, b, load.value});
            total += std::abs(load.value) * (load.type == LoadType::Distributed ? b - a : 1);
        }
    }

    const auto degrees = [&](ElementId id) {
        const auto& e = m.elements().at(id);
        return std::array<int, 4>{dof.at(e.start).v, dof.at(e.start).right, dof.at(e.end).v, dof.at(e.end).left};
    };
    const auto stiffness = [&](ElementId id) {
        const auto& e = m.elements().at(id);
        const double ei = m.materials().at(e.material).e * m.sections().at(e.section).inertia;
        const auto k = elementStiffness(ei, m.length(id));
        return Eigen::Matrix4d(Eigen::Map<const Eigen::Matrix<double, 4, 4, Eigen::RowMajor>>(k.data()));
    };
    for (ElementId id : ids) {
        const auto d = degrees(id);
        const Eigen::Matrix4d k = stiffness(id);
        const Eigen::Vector4d f = equivalent(spans[id], m.length(id));
        for (int i = 0; i < 4; ++i) {
            F(d[i]) += f(i);
            for (int j = 0; j < 4; ++j) K(d[i], d[j]) += k(i, j);
        }
    }

    // Condições de contorno: graus restringidos ficam com deslocamento zero.
    std::vector<bool> fixed(count, false);
    for (const auto& [node, support] : m.supports()) {
        if (!dof.count(node)) continue;
        if (support.uy) fixed[dof.at(node).v] = true;
        if (support.rz) fixed[dof.at(node).left] = true;
    }
    std::vector<int> free;
    for (int i = 0; i < count; ++i)
        if (!fixed[i]) free.push_back(i);

    Eigen::VectorXd d = Eigen::VectorXd::Zero(count);
    if (!free.empty()) {
        const int n = static_cast<int>(free.size());
        Eigen::MatrixXd k(n, n);
        Eigen::VectorXd f(n);
        for (int i = 0; i < n; ++i) {
            f(i) = F(free[i]);
            for (int j = 0; j < n; ++j) k(i, j) = K(free[i], free[j]);
        }
        // Escala pela diagonal, para que v e rotação tenham o mesmo peso numérico.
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
    const Eigen::VectorXd residual = K * d - F;
    const double zero = 1e-9 * std::max(total, 1.0);
    const auto clean = [zero](double v) { return std::abs(v) < zero ? 0.0 : v; };
    bool horizontal = false;
    for (NodeId node : nodes) {
        const Degrees& g = dof.at(node);
        r.displacements.push_back({node, d(g.v), d(g.left), d(g.right)});
        if (!m.supports().count(node)) continue;
        const auto s = m.supports().at(node);
        horizontal = horizontal || s.ux;
        Reaction reaction{node, s.uy, s.rz, 0, 0};
        if (s.uy) reaction.force = clean(residual(g.v));
        if (s.rz) reaction.moment = clean(residual(g.left));
        if (s.uy || s.rz) r.reactions.push_back(reaction);
    }

    for (ElementId id : ids) {
        const auto g = degrees(id);
        const Eigen::Vector4d local(d(g[0]), d(g[1]), d(g[2]), d(g[3]));
        // Forças nas extremidades: k·d menos as equivalentes das cargas no vão.
        const Eigen::Vector4d end = stiffness(id) * local - equivalent(spans[id], m.length(id));
        recover(r.pieces, id, m.nodes().at(m.elements().at(id).start).x, m.length(id), spans[id], end);
    }
    extremes(r, std::max(total, 1.0));

    if (m.loads().empty()) r.notes.push_back("Não há cargas: todos os resultados são zero.");
    if (!horizontal)
        r.notes.push_back("Nenhum apoio impede o deslocamento horizontal. Nesta versão não há cargas "
                          "horizontais, então isso não altera o resultado.");
    for (const auto& [id, n] : m.nodes())
        if (!dof.count(id))
            r.notes.push_back("O nó N" + std::to_string(id) + " não pertence a nenhum elemento e foi ignorado.");
    out.results = std::move(r);
    return out;
}
}
