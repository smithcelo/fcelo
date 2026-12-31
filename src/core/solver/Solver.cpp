// Análises (linear, segunda ordem, flambagem), trechos dos diagramas e resultados.
#include "core/solver/Solver.h"
#include "core/slabs/Slabs.h"
#include "core/stairs/Stairs.h"
#include "core/works/Building.h"
#include <cstdio>
#include "core/results/Checks.h"

#include "core/sections/Shapes.h"
#include "core/solver/Expanded.h"
#include "core/solver/Joints.h"
#include "core/solver/Internal.h"
#include "core/solver/Spatial.h"
#include "core/foundations/FootingDesign.h"

#include <Eigen/Dense>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace viga::solver {
namespace detail {
using model::Point;
using model::StructuralModel;
using Poly = std::array<double, 6>;

Piece placed(const StructuralModel& m, const Member& e, const Bar& bar, bool first) {
    const Point start = m.position(e.start);
    Piece piece{e.id, start.x + e.c * bar.s0, start.x + e.c * bar.s1, bar.s0, bar.s1, start.x, start.y, e.c, e.s};
    piece.ea = e.ea, piece.ei = e.ei;
    // Divisão só do cálculo: nenhuma carga começa, termina ou se concentra aqui.
    const auto here = [&](double a) { return std::abs(a - bar.s0) <= model::kCoincidence; };
    bool change = first;
    for (const auto& p : e.loads.forces) change = change || here(p.a);
    for (const auto& p : e.loads.moments) change = change || here(p.a);
    for (const auto& u : e.loads.spread) change = change || here(u.a) || here(u.b);
    piece.continuation = !change;
    return piece;
}

void recoverLinear(std::vector<Piece>& out, const Member& member, const StructuralModel& m, const Bar& bar,
                   const BarState& state) {
    std::set<double> cuts = {0, bar.length};
    for (const auto& p : bar.loads.forces) cuts.insert(p.a);
    for (const auto& p : bar.loads.moments) cuts.insert(p.a);
    for (const auto& u : bar.loads.spread) cuts.insert({u.a, u.b});
    const Vector6 &d = state.d, &end = state.end;
    const Point start = m.position(member.start);
    double n = -end(0), v = end(1), mo = -end(2), u = d(0), w = d(1), th = d(2);
    for (auto at = cuts.begin(); std::next(at) != cuts.end(); ++at) {
        const double a = *at, b = *std::next(at), h = b - a;
        for (const auto& p : bar.loads.forces)
            if (p.a == a) v += p.n, n -= p.t;
        for (const auto& p : bar.loads.moments)
            if (p.a == a) mo -= p.m;  // momento anti-horário: salto para baixo
        if (h <= model::kCoincidence / 10) continue;
        const double s0 = bar.s0 + a, s1 = bar.s0 + b;
        Piece piece{member.id, start.x + member.c * s0, start.x + member.c * s1, s0, s1, start.x, start.y,
                    member.c, member.s};
        for (const auto& s : bar.loads.spread) {
            if (s.a > a + h / 2 || a + h / 2 > s.b) continue;
            const double span = s.b - s.a;
            const double dp = (s.pb - s.pa) / span, dq = (s.qb - s.qa) / span;
            piece.p += s.pa + dp * (a - s.a);
            piece.dp += dp;
            piece.q += s.qa + dq * (a - s.a);
            piece.dq += dq;
        }
        piece.n0 = n, piece.v0 = v, piece.m0 = mo, piece.u0 = u, piece.w0 = w, piece.th0 = th;
        piece.ea = member.ea, piece.ei = member.ei, piece.strain = member.strain;
        out.push_back(piece);
        n = piece.axial(s1), v = piece.shear(s1), mo = piece.moment(s1);
        u = piece.axialDisplacement(s1), w = piece.deflection(s1), th = piece.rotation(s1);
    }
}

// Cargas distribuídas de um trecho cortado nos pontos de carga: valores nas pontas.
void spreadAt(const ElementLoads& loads, double L, double& p0, double& p1, double& q0, double& q1) {
    p0 = p1 = q0 = q1 = 0;
    for (const auto& u : loads.spread) {
        if (u.a > L / 2 || u.b < L / 2) continue;
        const auto at = [&](double va, double vb, double x) { return va + (vb - va) * (x - u.a) / (u.b - u.a); };
        p0 += at(u.pa, u.pb, 0), p1 += at(u.pa, u.pb, L);
        q0 += at(u.qa, u.qb, 0), q1 += at(u.qa, u.qb, L);
    }
}

Piece fitted(const Fit& f) {
    Piece piece = f.piece;
    const double L = piece.s1 - piece.s0, ea = piece.ea, ei = piece.ei;
    const double dp = (f.p1 - f.p0) / L, dq = (f.q1 - f.q0) / L;

    // Flexão dentro do trecho, em relação à corda: inclinações nas pontas e carga.
    const double slope = f.corotational ? 0 : (f.w1 - f.w0) / L;
    const double a = f.th0 - slope, b = f.th1 - slope;
    Poly local{0, a, -(2 * a + b) / L, (a + b) / (L * L), 0, 0};
    local[2] += f.q0 * L * L / (24 * ei) + dq * L * L * L / (60 * ei);
    local[3] += -f.q0 * L / (12 * ei) - dq * L * L / (40 * ei);
    local[4] += f.q0 / (24 * ei);
    local[5] += dq / (120 * ei);

    // Corda e alongamento (com a parcela da carga axial).
    Poly chordU{f.u0, (f.u1 - f.u0) / L + f.p0 * L / (2 * ea) + dp * L * L / (6 * ea), -f.p0 / (2 * ea),
                -dp / (6 * ea), 0, 0};
    Poly chordW{f.w0, (f.w1 - f.w0) / L, 0, 0, 0, 0};

    const Poly normal{f.n0, -f.p0, -dp / 2, 0, 0, 0};
    Poly moment{f.m0, (f.m1 - f.m0) / L - (f.q0 * L / 2 + dq * L * L / 6), f.q0 / 2, dq / 6, 0, 0};
    for (int i = 0; i < 6; ++i) moment[i] += f.axialForDelta * local[i];
    Poly shear{}, rotation{}, deflection{}, along = chordU;
    for (int i = 1; i < 6; ++i) shear[i - 1] = i * moment[i];
    const double cosine = f.corotational ? std::cos(f.alpha) : 1, sine = f.corotational ? std::sin(f.alpha) : 0;
    for (int i = 0; i < 6; ++i) {
        deflection[i] = chordW[i] + cosine * local[i];
        along[i] -= sine * local[i];
    }
    for (int i = 1; i < 6; ++i) rotation[i - 1] = i * local[i];
    rotation[0] += f.corotational ? f.alpha : slope;

    piece.fitted = {{normal, shear, moment, rotation, deflection, along}};
    piece.n0 = normal[0], piece.v0 = shear[0], piece.m0 = moment[0];
    piece.u0 = along[0], piece.w0 = deflection[0], piece.th0 = rotation[0];
    piece.p = f.p0, piece.dp = dp, piece.q = f.q0, piece.dq = dq;
    return piece;
}
}

namespace {
using namespace detail;
using model::ElementId;
using model::NodeId;
using model::Point;
using model::StructuralModel;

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
        if (p.fitted)
            for (int quantity = 0; quantity < 3; ++quantity)
                for (double& c : (*p.fitted)[quantity])
                    if (std::abs(c) < zero) c = 0;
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
            auto& own = r.stresses[p.element];
            own.tension = std::max(own.tension, high.value);
            own.compression = std::max(own.compression, -low.value);
            if (first || high.value > maxStress.value) maxStress = high;
            if (first || low.value < minStress.value) minStress = low;
            first = false;
        }
    }
    if (!first) r.maxStress = maxStress, r.minStress = minStress;
    if (!skipped.empty()) {
        std::sort(skipped.begin(), skipped.end());
        skipped.erase(std::unique(skipped.begin(), skipped.end()), skipped.end());
        r.notes.push_back("Tensões normais não calculadas em " + m.elementNames(skipped) +
                          ": seção personalizada ou cantoneira.");
    }
}

using Members = std::map<ElementId, Member>;

// Forças nas pontas: k·d (com a rigidez geométrica, se houver) menos as cargas.
std::vector<BarState> states(const Mesh& mesh, const Eigen::VectorXd& d, const std::vector<double>* axial) {
    std::vector<BarState> out;
    out.reserve(mesh.bars.size());
    for (std::size_t i = 0; i < mesh.bars.size(); ++i) {
        const Bar& bar = mesh.bars[i];
        const Vector6 local = localDisplacement(rows(bar), d);
        Matrix6 k = stiffness(bar.ea, bar.ei, bar.length);
        if (axial) k += geometric((*axial)[i], bar.length);
        out.push_back({local, k * local - equivalent(bar)});
    }
    return out;
}

// Cargas concentradas exatamente nas pontas do trecho.
struct Ends { double n0, n1, m0, m1; };
Ends ends(const Bar& bar, const BarState& state) {
    double t0 = 0, t1 = 0, m0 = 0, m1 = 0;
    for (const auto& p : bar.loads.forces) (p.a < bar.length / 2 ? t0 : t1) += p.t;
    for (const auto& p : bar.loads.moments) (p.a < bar.length / 2 ? m0 : m1) += p.m;
    return {-state.end(0) - t0, state.end(3) + t1, -state.end(2) - m0, state.end(5) + m1};
}

std::vector<double> axialForces(const Mesh& mesh, const Eigen::VectorXd& d, const std::vector<double>* axial,
                                double zero) {
    const auto all = states(mesh, d, axial);
    std::vector<double> out;
    for (std::size_t i = 0; i < mesh.bars.size(); ++i) {
        const Ends e = ends(mesh.bars[i], all[i]);
        const double n = (e.n0 + e.n1) / 2;
        out.push_back(std::abs(n) < zero ? 0 : n);
    }
    return out;
}

std::vector<Piece> linearPieces(const StructuralModel& m, const Members& members, const Mesh& mesh,
                                const Eigen::VectorXd& d) {
    const auto all = states(mesh, d, nullptr);
    std::vector<Piece> out;
    for (std::size_t i = 0; i < mesh.bars.size(); ++i)
        recoverLinear(out, members.at(mesh.bars[i].element), m, mesh.bars[i], all[i]);
    return out;
}

std::vector<Piece> secondOrderPieces(const StructuralModel& m, const Members& members, const Mesh& mesh,
                                     const Eigen::VectorXd& d, const std::vector<double>& axial) {
    const auto all = states(mesh, d, &axial);
    std::vector<Piece> out;
    for (std::size_t i = 0; i < mesh.bars.size(); ++i) {
        const Bar& bar = mesh.bars[i];
        const Member& e = members.at(bar.element);
        Fit fit;
        fit.piece = placed(m, e, bar, bar.s0 == 0);
        const Vector6& local = all[i].d;
        fit.u0 = local(0), fit.w0 = local(1), fit.th0 = local(2);
        fit.u1 = local(3), fit.w1 = local(4), fit.th1 = local(5);
        const Ends end = ends(bar, all[i]);
        fit.n0 = end.n0, fit.m0 = end.m0, fit.m1 = end.m1;
        spreadAt(bar.loads, bar.length, fit.p0, fit.p1, fit.q0, fit.q1);
        fit.axialForDelta = axial[i];
        out.push_back(fitted(fit));
    }
    return out;
}

void storeys(Results& r, const StructuralModel& m, const Mesh& mesh) {
    if (m.horizontal()) return;
    std::vector<double> levels;
    for (NodeId node : mesh.nodes) levels.push_back(m.position(node).y);
    const double base = *std::min_element(levels.begin(), levels.end());
    levels = {base};
    for (const auto& [id, e] : m.elements())
        if (std::abs(m.position(e.start).y - m.position(e.end).y) <= model::kCoincidence)
            levels.push_back(m.position(e.start).y);
    std::sort(levels.begin(), levels.end());
    levels.erase(std::unique(levels.begin(), levels.end(),
                             [](double a, double b) { return b - a <= model::kCoincidence; }),
                 levels.end());
    if (levels.size() < 2) return;
    double below = 0;
    for (std::size_t i = 0; i < levels.size(); ++i) {
        double sum = 0;
        int count = 0;
        for (const auto& d : r.displacements)
            if (std::abs(m.position(d.node).y - levels[i]) <= model::kCoincidence) {
                sum += d.u, ++count;
            }
        const double mean = count ? sum / count : 0;
        if (i) r.storeys.push_back({levels[i], levels[i] - levels[i - 1], mean, mean - below});
        below = mean;
    }
}

// Reações, deslocamentos, extremos e avisos a partir da solução.
void complete(Results& r, const StructuralModel& m, const Mesh& mesh, const Eigen::VectorXd& d,
              const Eigen::VectorXd& residual, double total) {
    r.horizontal = m.horizontal();
    const double zero = 1e-9 * std::max(total, 1.0);
    const auto clean = [zero](double v) { return std::abs(v) < zero ? 0.0 : v; };

    std::map<NodeId, std::vector<double>> before, after;  // giros nas pontas das barras
    for (const auto& bar : mesh.bars) {
        const auto& e = m.elements().at(bar.element);
        const Rows row = rows(bar);
        const Vector6 local = localDisplacement(row, d);
        if (bar.s0 == 0) after[e.start].push_back(local(2));
        if (std::abs(bar.s1 - m.length(bar.element)) <= model::kCoincidence) before[e.end].push_back(local(5));
    }
    std::vector<NodeId> sorted = mesh.nodes;
    std::stable_sort(sorted.begin(), sorted.end(), [&m](NodeId a, NodeId b) {
        const Point p = m.position(a), q = m.position(b);
        return p.x != q.x ? p.x < q.x : p.y < q.y;
    });
    for (NodeId node : sorted) {
        const int i = 3 * mesh.index.at(node);
        std::vector<double> turns = before[node];
        turns.insert(turns.end(), after[node].begin(), after[node].end());
        r.displacements.push_back({node, d(i + 1), turns.front(), turns.back(), d(i)});
        if (!m.supports().count(node)) continue;
        const auto s = m.supports().at(node);
        Reaction reaction{node, s.uy, s.rz, 0, 0, s.ux, 0};
        const auto held = [&](int dof) {
            const auto soil = mesh.ground.find(dof);
            return clean(residual(soil == mesh.ground.end() ? dof : soil->second));
        };
        if (s.ux) reaction.forceX = held(i);
        if (s.uy) reaction.force = held(i + 1);
        if (s.rz) reaction.moment = held(i + 2);
        if (s.ux || s.uy || s.rz) r.reactions.push_back(reaction);
    }
    storeys(r, m, mesh);
    extremes(r, m, std::max(total, 1.0));

    if (m.loads().empty()) r.notes.push_back("Não há cargas: todos os resultados são zero.");
    for (const auto& [id, n] : m.nodes())
        if (!mesh.index.count(id))
            r.notes.push_back("O nó N" + std::to_string(id) + " não pertence a nenhum elemento e foi ignorado.");
}

struct Mode { double factor; Eigen::VectorXd shape; };

// Autovalores de (K + λ Kg) φ = 0: os menores fatores positivos, no máximo seis.
// Lanczos com reortogonalização completa, no produto interno de K, para
// estruturas grandes demais para a solução densa.
std::optional<std::vector<std::pair<double, Eigen::VectorXd>>> lanczos(const Sparse& k, const Sparse& a) {
    const int n = static_cast<int>(k.rows());
    const Eigen::SimplicialLDLT<Sparse> ldlt(k);
    if (ldlt.info() != Eigen::Success) return std::nullopt;
    const int most = std::min(n, 400);
    Eigen::MatrixXd q(n, most), kq(n, most);
    std::vector<double> diagonal, below;
    Eigen::VectorXd v(n);
    for (int i = 0; i < n; ++i) v(i) = std::sin(1.0 + 12.9898 * i) + 0.5 * std::cos(78.233 * i);  // sempre igual
    v /= std::sqrt(v.dot(k * v));
    for (int step = 0; step < most; ++step) {
        q.col(step) = v;
        kq.col(step) = k * v;
        Eigen::VectorXd w = ldlt.solve(a * v);
        diagonal.push_back(w.dot(kq.col(step)));
        for (int pass = 0; pass < 2; ++pass)
            w -= q.leftCols(step + 1) * (kq.leftCols(step + 1).transpose() * w);
        const double norm = std::sqrt(std::max(0.0, w.dot(k * w)));
        const bool exhausted = norm < 1e-12 || step + 1 == most;
        if (exhausted || (step >= 30 && step % 10 == 0)) {
            const int m = step + 1;
            Eigen::MatrixXd t = Eigen::MatrixXd::Zero(m, m);
            for (int i = 0; i < m; ++i) {
                t(i, i) = diagonal[i];
                if (i + 1 < m) t(i, i + 1) = t(i + 1, i) = below[i];
            }
            const Eigen::SelfAdjointEigenSolver<Eigen::MatrixXd> ritz(t);
            const double largest = ritz.eigenvalues().cwiseAbs().maxCoeff();
            std::vector<std::pair<double, Eigen::VectorXd>> out;
            bool converged = true;
            for (int i = m - 1; i >= 0 && out.size() < 6; --i) {
                const double mu = ritz.eigenvalues()(i);
                if (mu <= 1e-9 * largest) break;
                converged = converged && norm * std::abs(ritz.eigenvectors()(m - 1, i)) <= 1e-7 * mu;
                out.emplace_back(mu, q.leftCols(m) * ritz.eigenvectors().col(i));
            }
            if (converged && (exhausted || out.size() == 6)) return out;
            if (exhausted) return std::nullopt;
        }
        below.push_back(norm);
        v = w / norm;
    }
    return std::nullopt;
}

std::optional<std::vector<Mode>> buckling(const Mesh& mesh, const std::vector<double>& axial, const Sparse& k,
                                          const std::vector<int>& free) {
    std::vector<Mode> modes;
    if (std::none_of(axial.begin(), axial.end(), [](double n) { return n < 0; })) return modes;
    const int n = static_cast<int>(free.size());
    if (n > 40000) return std::nullopt;
    const Sparse g = assembleGeometric(mesh, axial);
    Eigen::VectorXd scale(n);
    std::vector<int> position(mesh.dofs, -1);
    for (int i = 0; i < n; ++i) {
        scale(i) = 1 / std::sqrt(k.coeff(free[i], free[i]));
        position[free[i]] = i;
    }
    const auto reduce = [&](const Sparse& full, double sign) {
        std::vector<Eigen::Triplet<double>> entries;
        for (int column = 0; column < full.outerSize(); ++column)
            for (Sparse::InnerIterator it(full, column); it; ++it) {
                const int i = position[it.row()], j = position[it.col()];
                if (i >= 0 && j >= 0) entries.emplace_back(i, j, sign * scale(i) * it.value() * scale(j));
            }
        Sparse out(n, n);
        out.setFromTriplets(entries.begin(), entries.end());
        return out;
    };
    // −Kg φ = μ K φ, com μ = 1/λ: os maiores μ são as menores cargas críticas.
    const Sparse a = reduce(g, -1), b = reduce(k, 1);
    std::vector<std::pair<double, Eigen::VectorXd>> found;
    if (n <= 900) {
        const Eigen::GeneralizedSelfAdjointEigenSolver<Eigen::MatrixXd> solver{Eigen::MatrixXd(a),
                                                                              Eigen::MatrixXd(b)};
        if (solver.info() != Eigen::Success) return std::nullopt;
        const Eigen::VectorXd& mu = solver.eigenvalues();
        const double largest = mu.cwiseAbs().maxCoeff();
        for (int i = n - 1; i >= 0 && found.size() < 6; --i) {
            if (mu(i) <= 1e-9 * largest) break;
            found.emplace_back(mu(i), solver.eigenvectors().col(i));
        }
    } else {
        auto sparse = lanczos(b, a);
        if (!sparse) return std::nullopt;
        found = std::move(*sparse);
    }
    for (const auto& [mu, vector] : found) {
        Eigen::VectorXd shape = Eigen::VectorXd::Zero(mesh.dofs);
        for (int j = 0; j < n; ++j) shape(free[j]) = scale(j) * vector(j);
        modes.push_back({1 / mu, std::move(shape)});
    }
    return modes;
}

BucklingMode modeShape(const StructuralModel& m, const Members& members, const Mesh& mesh, const Mode& mode) {
    BucklingMode out{mode.factor, {}};
    for (const auto& bar : mesh.bars) {
        const Member& e = members.at(bar.element);
        const Vector6 d = localDisplacement(rows(bar), mode.shape);
        Fit fit;
        fit.piece = placed(m, e, bar, bar.s0 == 0);
        fit.piece.continuation = bar.s0 != 0;
        fit.u0 = d(0), fit.w0 = d(1), fit.th0 = d(2), fit.u1 = d(3), fit.w1 = d(4), fit.th1 = d(5);
        out.pieces.push_back(fitted(fit));
    }
    // Normaliza: maior deslocamento igual a 1, apontando para o lado positivo.
    double largest = 0, sign = 1;
    for (const auto& p : out.pieces)
        for (int i = 0; i <= 8; ++i) {
            const double s = p.s0 + (p.s1 - p.s0) * i / 8;
            const double u = p.axialDisplacement(s), w = p.deflection(s);
            if (std::hypot(u, w) <= largest * (1 + 1e-9)) continue;
            largest = std::hypot(u, w);
            const double x = u * p.cx - w * p.cy, y = u * p.cy + w * p.cx;
            sign = (std::abs(x) >= std::abs(y) ? x : y) < 0 ? -1 : 1;
        }
    if (largest > 0)
        for (auto& p : out.pieces)
            for (auto& polynomial : *p.fitted)
                for (double& c : polynomial) c *= sign / largest;
    return out;
}

void memberBuckling(Results& r, const Members& members, const Mesh& mesh, const std::vector<double>& axial,
                    double factor, double zero) {
    std::map<ElementId, double> compression;
    for (std::size_t i = 0; i < mesh.bars.size(); ++i) {
        double& n = compression[mesh.bars[i].element];
        n = std::max(n, -axial[i]);
    }
    for (const auto& [id, n] : compression) {
        if (n <= zero) continue;
        const Member& e = members.at(id);
        const double critical = factor * n;
        const double length = std::numbers::pi * std::sqrt(e.ei / critical);
        r.compressed.push_back({id, n, critical, length, length / e.length});
    }
}

double sway(const Mesh& mesh, const Eigen::VectorXd& d) {
    double out = 0;
    for (NodeId node : mesh.nodes) out = std::max(out, std::abs(d(3 * mesh.index.at(node))));
    return out;
}

double largestMoment(const std::vector<Piece>& pieces) {
    double out = 0;
    for (const auto& p : pieces) {
        const auto c = p.polynomial(Quantity::Moment);
        std::array<double, 6> derivative{};
        for (int i = 1; i < 6; ++i) derivative[i - 1] = i * c[i];
        const double h = p.s1 - p.s0;
        out = std::max({out, std::abs(evaluate(c, 0)), std::abs(evaluate(c, h))});
        for (double x : roots(derivative, h)) out = std::max(out, std::abs(evaluate(c, x)));
    }
    return out;
}

// Cargas acima da crítica: quais barras participam dos modos ultrapassados.
std::optional<Stability> overloadOf(const StructuralModel& m, const Mesh& mesh,
                                    const std::vector<double>& axial, const std::vector<Mode>& modes, double zero) {
    constexpr double kLimit = 1 + 1e-9;
    if (modes.empty() || modes.front().factor > kLimit) return std::nullopt;

    std::map<ElementId, double> compression;
    for (std::size_t i = 0; i < mesh.bars.size(); ++i) {
        double& n = compression[mesh.bars[i].element];
        n = std::max(n, -axial[i]);
    }
    std::map<ElementId, double> flagged;  // barra -> menor fator em que participa
    for (const Mode& mode : modes) {
        if (mode.factor > kLimit) break;
        // Trabalho desestabilizante de cada elemento neste modo, −φᵀ Kg φ.
        std::map<ElementId, double> work;
        for (std::size_t i = 0; i < mesh.bars.size(); ++i) {
            const Bar& bar = mesh.bars[i];
            const Vector6 d = localDisplacement(rows(bar), mode.shape);
            work[bar.element] -= d.dot(geometric(axial[i], bar.length) * d);
        }
        double largest = 0;
        for (const auto& [id, w] : work) largest = std::max(largest, w);
        for (const auto& [id, w] : work)
            if (w > 0.1 * largest && compression[id] > zero) flagged.emplace(id, mode.factor);
    }
    // Uma barra reta partida em vários elementos flamba inteira: estende pelos
    // nós que só emendam dois trechos alinhados, sem apoio.
    for (bool grew = true; grew;) {
        grew = false;
        for (const auto& [node, n] : m.nodes()) {
            const auto touching = m.elementsOf(node);
            if (touching.size() != 2 || m.supports().count(node) || m.hinges().count(node)) continue;
            const Point a = m.direction(touching[0]), b = m.direction(touching[1]);
            if (std::abs(a.x * b.y - a.y * b.x) > 1e-6) continue;
            for (int i = 0; i < 2; ++i) {
                const ElementId from = touching[i], to = touching[1 - i];
                if (flagged.count(from) && !flagged.count(to) && compression[to] > zero) {
                    flagged.emplace(to, flagged.at(from));
                    grew = true;
                }
            }
        }
    }
    Stability out{modes.front().factor, {}};
    for (const auto& [id, factor] : flagged)
        out.bars.push_back({id, compression[id], factor * compression[id]});
    return out;
}

int divisionsFor(std::size_t members) {
    return members <= 20 ? 16 : std::clamp(static_cast<int>(360 / members), 2, 16);
}

const char* const kIllConditioned =
    "O sistema está mal condicionado para um resultado confiável. "
    "Verifique elementos muito curtos ou rigidezes muito diferentes.";
const char* const kLooseLoad = "Há uma carga aplicada em uma ligação liberada, sem barra que a receba.";
}

namespace {
Analysis run(const StructuralModel& m, const Options& options, bool checkStability, const Beds& beds, const Strain& strain) {
    Analysis out;
    out.errors = preconditions(m);
    if (!out.errors.empty()) return out;
    const auto fail = [&out](const std::string& why) {
        out.results.reset();
        out.errors.push_back(why);
        return out;
    };

    const Members members = buildMembers(m, options.physicalNonlinearity, options.rigidJoints, strain);
    const auto nodal = nodeLoads(m);
    const double total = loadScale(members, nodal);
    const auto anchors = horizontalAnchors(m, members, nodal, total);
    if (const auto loose = mechanism(m, members, anchors); !loose.empty())
        return fail("Estrutura instável (mecanismo): " + loose +
                    " pode(m) se mover sem deformar. Acrescente apoios ou retire rótulas e liberações.");

    const AnalysisType type = options.type;
    if (type == AnalysisType::LargeDisplacement) {
        std::vector<int> sliding;
        for (const auto& [id, e] : members)
            if ((e.release[0] | e.release[1]) & (model::kReleaseAxial | model::kReleaseShear)) sliding.push_back(id);
        if (!sliding.empty())
            return fail("A análise não linear geométrica não aceita liberação de cortante ou normal (" +
                        m.elementNames(sliding) + ").");
    }

    // A análise linear usa um trecho por elemento (resultados exatos); as demais dividem.
    const bool linear = type == AnalysisType::Linear;
    Mesh mesh = buildMesh(m, members, anchors, linear ? 0 : divisionsFor(members.size()), beds);
    Sparse k = assembleStiffness(mesh, nullptr);
    Eigen::VectorXd f = assembleLoads(mesh, nodal);
    std::vector<int> free;
    if (!freeDofs(mesh, k, f, total, free)) return fail(kLooseLoad);
    Solution first = solveSystem(k, f, free);
    if (!first.d || !first.positive) return fail(kIllConditioned);
    const double zero = 1e-9 * std::max(total, 1.0);

    // Antes de qualquer tipo de análise: as cargas passam da crítica? Usa a
    // malha dividida (uma barra com um só trecho não representa a flambagem).
    std::vector<std::string> notes;
    if (checkStability && type != AnalysisType::Buckling) {
        const Mesh fine = buildMesh(m, members, anchors, divisionsFor(members.size()), beds);
        const Sparse fineK = assembleStiffness(fine, nullptr);
        const Eigen::VectorXd fineF = assembleLoads(fine, nodal);
        std::vector<int> fineFree;
        std::optional<std::vector<Mode>> modes;
        std::vector<double> compression;
        if (freeDofs(fine, fineK, fineF, total, fineFree)) {
            const Solution solution = solveSystem(fineK, fineF, fineFree);
            if (solution.d && solution.positive) {
                compression = axialForces(fine, *solution.d, nullptr, zero);
                modes = buckling(fine, compression, fineK, fineFree);
            }
        }
        if (modes) out.overload = overloadOf(m, fine, compression, *modes, zero);
        else notes.push_back("Não foi possível verificar se as cargas passam da crítica de flambagem.");
    }

    if (!anchors.empty())
        notes.push_back("Nenhum apoio impede o deslocamento horizontal. Como as cargas não têm resultante "
                        "horizontal, o cálculo foi feito mesmo assim.");

    Results r;
    r.type = type;
    r.rigidJoints = options.rigidJoints;
    if (linear) {
        r.pieces = linearPieces(m, members, mesh, *first.d);
        r.notes = notes;
        complete(r, m, mesh, *first.d, k * *first.d - f, total);
        out.results = std::move(r);
        return out;
    }

    const bool imperfect = type != AnalysisType::Buckling && (options.plumb != 0 || options.bow != 0);
    std::vector<double> axial = axialForces(mesh, *first.d, nullptr, zero);
    const Results::FirstOrder reference{largestMoment(linearPieces(m, members, mesh, *first.d)),
                                        sway(mesh, *first.d)};

    if (type == AnalysisType::Buckling) {
        const auto modes = buckling(mesh, axial, k, free);
        if (!modes) return fail("Não foi possível obter os modos de flambagem desta estrutura.");
        if (modes->empty())
            return fail("Nenhuma barra está comprimida: com estas cargas não há flambagem.");
        // Os diagramas mostrados são os da análise linear.
        Options simple = options;
        simple.type = AnalysisType::Linear;
        Analysis base = run(m, simple, false, beds, strain);
        if (!base.results) return base;
        base.overload = overloadOf(m, mesh, axial, *modes, zero);
        base.results->type = type;
        for (const auto& mode : *modes) base.results->modes.push_back(modeShape(m, members, mesh, mode));
        memberBuckling(*base.results, members, mesh, axial, modes->front().factor, zero);
        return base;
    }

    if (imperfect) {
        std::vector<Point> moved = mesh.points;
        if (options.bow != 0) {
            const auto modes = buckling(mesh, axial, k, free);
            if (!modes) return fail("Não foi possível obter o 1º modo para a imperfeição.");
            if (modes->empty()) {
                notes.push_back("Não há barras comprimidas: a imperfeição com a forma do 1º modo foi ignorada.");
            } else {
                const auto& shape = modes->front().shape;
                double largest = 0;
                for (std::size_t i = 0; i < mesh.points.size(); ++i)
                    largest = std::max(largest, std::hypot(shape(3 * i), shape(3 * i + 1)));
                for (std::size_t i = 0; i < mesh.points.size() && largest > 0; ++i) {
                    moved[i].x += options.bow * shape(3 * i) / largest;
                    moved[i].y += options.bow * shape(3 * i + 1) / largest;
                }
            }
        }
        double base = mesh.points.front().y;
        for (const auto& p : mesh.points) base = std::min(base, p.y);
        for (std::size_t i = 0; i < moved.size(); ++i) moved[i].x += options.plumb * (mesh.points[i].y - base);
        mesh.points = std::move(moved);
        applyGeometry(mesh);
        k = assembleStiffness(mesh, nullptr);
        f = assembleLoads(mesh, nodal);
        first = solveSystem(k, f, free);
        if (!first.d || !first.positive) return fail(kIllConditioned);
        axial = axialForces(mesh, *first.d, nullptr, zero);
        notes.push_back("Há imperfeições iniciais: os deslocamentos são medidos a partir da posição imperfeita.");
    }

    Eigen::VectorXd d, residual;
    if (type == AnalysisType::PDelta) {
        const char* const unstable =
            "As cargas chegam à carga crítica de flambagem: não há equilíbrio estável em segunda ordem. "
            "Use a análise de flambagem para ver o fator crítico.";
        bool converged = false;
        for (int iteration = 0; iteration < 100 && !converged; ++iteration) {
            const Sparse total_ = assembleStiffness(mesh, &axial);
            const Solution solution = solveSystem(total_, f, free);
            if (!solution.positive || !solution.d) return fail(unstable);
            d = *solution.d;
            const auto next = axialForces(mesh, d, &axial, zero);
            double change = 0, size = std::max(total, 1.0);
            for (std::size_t i = 0; i < next.size(); ++i) {
                change = std::max(change, std::abs(next[i] - axial[i]));
                size = std::max(size, std::abs(next[i]));
            }
            residual = total_ * d - f;
            r.pieces = secondOrderPieces(m, members, mesh, d, axial);
            converged = change <= 1e-7 * size;
            axial = next;
        }
        if (!converged) return fail(unstable);
    } else {
        auto solution = solveNonlinear(m, members, mesh, nodal, free, options.steps, total);
        if (!solution.error.empty()) return fail(solution.error);
        d = std::move(solution.d);
        residual = solution.internal - f;
        r.pieces = std::move(solution.pieces);
        if (!solution.stable)
            notes.push_back("Atenção: a posição de equilíbrio encontrada é instável (além da carga crítica).");
    }
    r.notes = notes;
    r.firstOrder = reference;
    complete(r, m, mesh, d, residual, total);
    out.results = std::move(r);
    return out;
}
}

namespace {
// Cópia do modelo com o peso de cada barra como carga distribuída vertical.
struct Weighted {
    StructuralModel model;
    double total = 0;
    std::vector<int> unknown;  // barras cujo material não tem peso específico
};

Weighted withSelfWeight(const StructuralModel& m) {
    Weighted out{m};
    int next = m.loads().empty() ? 1 : m.loads().rbegin()->first + 1;
    for (const auto& [id, e] : m.elements()) {
        const auto material = m.materials().find(e.material);
        const auto section = m.sections().find(e.section);
        if (material == m.materials().end() || section == m.sections().end()) continue;
        const double perMetre = material->second.unitWeight * section->second.area;
        if (!(perMetre > 0)) {
            out.unknown.push_back(id);
            continue;
        }
        model::Load load{next++, model::LoadType::Distributed, -perMetre};
        load.segments = {{id, 0, m.length(id)}};
        out.model.insertLoad(load);
        out.total += perMetre * m.length(id);
    }
    return out;
}
}

namespace {
SpatialSettings spatialSettings(const Options& options) {
    SpatialSettings out;
    out.type = options.type;
    out.torsionStiffness = options.torsionStiffness;
    out.physicalNonlinearity = options.physicalNonlinearity;
    out.plumb = options.plumb, out.bow = options.bow, out.plumbAxis = options.plumbAxis;
    out.gammaF = options.gammaF;
    out.rigidJoints = options.rigidJoints;
    return out;
}

std::string kilonewtons(double force) {
    char value[32];
    std::snprintf(value, sizeof value, "%.1f", force / 1000);
    std::string out = value;
    std::replace(out.begin(), out.end(), '.', ',');
    return out;
}

// O que se soma aos resultados por causa das cargas acrescentadas pelo programa.
template <class R>
void describe(const Expanded& e, R& r) {
    r.selfWeight = e.barWeight + e.slabWeight + e.stairWeight + e.workWeight;
    if (const auto soil = e.model.soilSprings().size())
        r.notes.push_back("Solo elástico em " + std::to_string(soil) +
                          " sapata(s): o recalque e o giro delas entram nos esforços da estrutura.");
    if (e.beds && !e.beds->empty()) {
        std::string names;
        bool guessed = false;
        for (const auto& bed : *e.beds) {
            names += (names.empty() ? "" : ", ") + foundations::nameOf(e.model.footings().at(bed.footing));
            guessed = guessed || bed.guessed;
        }
        r.notes.push_back("Prédio e fundação calculados juntos em " + names +
                          ": o recalque de um pilar puxa os vizinhos pela fundação e muda os esforços da estrutura." +
                          (guessed ? " Há kv estimado pela tensão admissível: peça o valor ao geotécnico." : ""));
    }
    if (!e.withoutWeight.empty())
        r.notes.push_back("Peso próprio não incluído em " + e.withoutWeight +
                          ": o material não tem peso específico.");
    if (e.slabs)
        r.notes.push_back((e.meshed ? "Cargas das lajes levadas às vigas pela malha em " + std::to_string(e.meshed) +
                                          " laje(s) e pelas charneiras nas demais: "
                                    : std::string("Cargas das lajes levadas às vigas pelas charneiras plásticas (NBR 6118, 14.7.6.1): ")) +
                          kilonewtons(e.slabLoad) + " kN.");
    if (e.stairs)
        r.notes.push_back("Escadas: " + kilonewtons(e.stairLoad) + " kN levados às vigas" +
                          (e.stairGround > 0 ? " e " + kilonewtons(e.stairGround) + " kN direto no solo" : std::string()) +
                          ". Elas entram só como carga: a rigidez delas não trava os pisos.");
    if (e.elevatorLoad > 0)
        r.notes.push_back("Elevadores: " + kilonewtons(e.elevatorLoad) + " kN nas vigas do topo do poço, já com o impacto.");
    if (e.workLoad > 0)
        r.notes.push_back("Reservatórios e consolos: " + kilonewtons(e.workLoad) + " kN levados aos pilares, com a água como carga acidental. "
                          "Entram só como carga: a rigidez deles não trava o prédio.");
}

// Prédio comprido sem a conta da temperatura e da retração.
template <class R>
void warnLength(const Expanded& e, const Options& options, R& r) {
    if (options.strain.enabled && !options.combinations.enabled)
        r.notes.push_back("Temperatura e retração estão ligadas, mas só entram nas combinações de ações, que estão desligadas.");
    if (options.strain.enabled || e.longest.length <= building::kJointFree + 1e-6) return;
    r.notes.push_back("Prédio com " + std::to_string(static_cast<int>(std::lround(e.longest.length))) + " m sem junta em " +
                      "XY"[e.longest.axis] + ": acima de 30 m a temperatura e a retração puxam os pilares das pontas. Ligue \"Temperatura "
                      "e retração\" em Considerações, ou divida o prédio com uma junta.");
}

template <class R>
void describeJoints(const Expanded& e, const Options& options, R& r) {
    if (!(options.jointReduction >= 1)) return;
    if (!e.joints) {
        r.notes.push_back("Ligações viga-pilar flexibilizadas: nenhuma ponta de viga de concreto termina num pilar de "
                          "concreto, e nada mudou.");
        return;
    }
    char value[16];
    std::snprintf(value, sizeof value, "%g", options.jointReduction);
    std::string factor = value;
    std::replace(factor.begin(), factor.end(), '.', ',');
    r.notes.push_back("Ligações viga-pilar flexibilizadas em " + std::to_string(e.joints) +
                      " ponta(s) de viga: mola de 4EI/ℓ do pilar dividida por " + factor +
                      ". Alivia os pilares e as pontas das vigas e aumenta o momento nos vãos e o deslocamento do prédio.");
}
}

slabs::MeshOptions meshOf(const Options& options) {
    return {options.slabMesh, options.torsionStiffness, options.combinations.enabled && options.combinations.alternate};
}

Expanded expand(const StructuralModel& original, const Options& options) {
    Expanded out;
    out.model = original;
    // As lajes entram como cargas nas vigas, numa cópia: o modelo não muda.
    if (stairs::any(original)) {
        stairs::Floors floor = stairs::pour(original, options.selfWeight, meshOf(options));
        if (!floor.errors.empty()) {
            out.errors = floor.errors;
            return out;
        }
        out.model = std::move(floor.model);
        out.slabOf = std::move(floor.slabOf), out.meshed = floor.meshed;
        if (options.diaphragm) out.diaphragms = slabs::diaphragms(original);
        out.slabLoad = floor.slabs, out.slabWeight = floor.slabWeight, out.slabs = !original.slabs().empty();
        out.stairLoad = floor.stairs, out.stairWeight = floor.stairWeight, out.stairGround = floor.stairGround;
        out.stairs = !original.stairs().empty(), out.elevatorLoad = floor.elevators;
    }
    if (!original.works().empty()) {
        const auto poured = works::pour(out.model, original, options.selfWeight);
        if (!poured.errors.empty()) {
            out.errors = poured.errors;
            return out;
        }
        out.workLoad = poured.force, out.workWeight = poured.weight;
    }
    if (options.selfWeight) {
        Weighted weighted = withSelfWeight(out.model);
        out.model = std::move(weighted.model);
        out.barWeight = weighted.total, out.weighted = true;
        if (!weighted.unknown.empty()) out.withoutWeight = original.elementNames(weighted.unknown);
    }
    out.joints = softenJoints(out.model, options);
    out.longest = building::longestFloor(original);
    if (options.slabFrames)
        if (auto frames = slabs::flatFrames(original); !frames.empty()) out.frames = std::make_shared<const std::vector<slabs::FlatFrame>>(std::move(frames));
    if (!options.soil) out.model.forgetSoil();
    if (options.soilShared) out.beds = std::make_shared<const std::vector<foundations::Bed>>(foundations::bedsOf(original));
    return out;
}

Analysis solveExpanded(const Expanded& expanded, const Options& options, const SolveScope& scope) {
    const StructuralModel& m = expanded.model;
    // Fora do plano (geometria ou cargas), vale o pórtico espacial.
    if (m.spatial()) {
        Analysis out;
        SpatialSettings settings = spatialSettings(options);
        settings.checkStability = scope.stability, settings.lean = scope.lean;
        settings.gammaZ = scope.gammaZ;
        settings.diaphragms = expanded.diaphragms;
        settings.shared = scope.shared, settings.beds = expanded.beds, settings.strain = scope.strain, settings.frames = expanded.frames;
        SpatialAnalysis spatial = analyzeSpatial(m, settings);
        out.errors = std::move(spatial.errors);
        out.spatial = std::move(spatial.results);
        out.overload = std::move(spatial.overload);
        if (out.spatial) {
            describe(expanded, *out.spatial);
            describeJoints(expanded, options, *out.spatial);
            if (!expanded.diaphragms.empty())
                out.spatial->notes.push_back(
                    "Lajes como diafragma rígido em " + std::to_string(expanded.diaphragms.size()) +
                    " piso(s): os nós do piso se movem juntos no plano. Por isso as vigas sob as lajes ficam sem força "
                    "normal; ela passa pela laje.");
            else if (expanded.slabs)
                out.spatial->notes.push_back("As lajes só levam carga às vigas: o travamento do piso por elas "
                                             "(diafragma rígido) está desligado em Analisar.");
            if (expanded.frames)
                out.spatial->notes.push_back("Lajes lisas no pórtico em " + std::to_string(expanded.frames->size()) +
                                             " piso(s): a laje entre os pilares sem viga ajuda contra o vento, com 0,3 EI (NBR 6118, 14.7.8 e "
                                             "15.7.3), e é dimensionada com os momentos que ele traz.");
            else if (options.slabFrames)
                out.spatial->notes.push_back("Laje lisa contra o vento está ligada, mas nenhum piso tem dois pilares sem viga sob a laje.");
            if (options.torsionStiffness < 1)
                out.spatial->notes.push_back(
                    "Rigidez à torção reduzida a " +
                    std::to_string(static_cast<int>(std::lround(100 * options.torsionStiffness))) +
                    "% em todas as barras. Só vale para torção de compatibilidade: se o equilíbrio depende da torção "
                    "(balanço preso só por torção), use 100%.");
            if (scope.limits) warnLength(expanded, options, *out.spatial), checkLimits(m, options, *out.spatial);
        }
        return out;
    }
    Analysis out = run(m, options, scope.stability, expanded.beds, scope.strain);
    if (out.results) {
        describe(expanded, *out.results);
        describeJoints(expanded, options, *out.results);
        if (scope.limits) warnLength(expanded, options, *out.results), checkLimits(m, options, *out.results);
        // γz: o mesmo cálculo do 3D, restrito ao plano.
        SpatialSettings planar = spatialSettings(options);
        planar.type = AnalysisType::Linear;
        planar.planar = true;
        planar.checkStability = false;
        planar.shared = scope.shared, planar.beds = expanded.beds;
        if (scope.gammaZ)
            if (const auto spatial = analyzeSpatial(m, planar); spatial.results)
                out.results->gammaZ = spatial.results->gammaZ;
        if (options.physicalNonlinearity)
            out.results->notes.push_back("Não linearidade física aproximada (NBR 6118, 15.7.3): EI das barras de "
                                         "concreto reduzido a 0,8 nos pilares e 0,4 nas demais, sobre o módulo "
                                         "informado.");
    }
    return out;
}

Analysis analyze(const StructuralModel& original, const Options& options) {
    const Expanded expanded = expand(original, options);
    if (!expanded.errors.empty()) {
        Analysis refused;
        refused.errors = expanded.errors;
        return refused;
    }
    return solveExpanded(expanded, options);
}

}
