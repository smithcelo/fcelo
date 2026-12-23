// Etapas A e B: cargas variáveis, flechas, pórticos, axial e liberações,
// sempre comparados a soluções fechadas.
#include "core/solver/Solver.h"
#include "persistence/ProjectSerializer.h"

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>

using namespace viga::model;
using viga::solver::analyze;
using viga::solver::Results;

namespace {
// Aço e seção 20x40 cm.
constexpr double kE = 200e9, kA = 0.2 * 0.4, kI = 0.2 * 0.4 * 0.4 * 0.4 / 12;
constexpr double kEI = kE * kI, kEA = kE * kA;

StructuralModel frame(std::vector<Point> points, std::vector<std::pair<int, int>> bars) {
    StructuralModel m;
    m.addExampleLibrary();
    for (const auto& p : points) EXPECT_FALSE(m.addNodeAt(p.x, p.y, false));
    for (const auto& [a, b] : bars) {
        ElementId id = 0;
        EXPECT_FALSE(m.addElement(a, b, &id));
        m.assign({id}, 1, 1);
    }
    return m;
}
StructuralModel beam(double L) { return frame({{0, 0}, {L, 0}}, {{1, 2}}); }

void load(StructuralModel& m, LoadType type, Point a, Point b, double value,
          LoadDirection direction = LoadDirection::Y, std::optional<double> end = {}, double offset = 0) {
    Load spec{0, type, value};
    spec.direction = direction;
    spec.valueEnd = end;
    spec.offset = offset;
    const auto error = m.addLoad(spec, a, b);
    EXPECT_FALSE(error) << error.value_or("");
}

Results solve(const StructuralModel& m) {
    const auto a = analyze(m);
    EXPECT_TRUE(a.errors.empty()) << (a.errors.empty() ? "" : a.errors.front());
    return a.results.value_or(Results{});
}
viga::solver::Reaction reaction(const Results& r, NodeId node) {
    for (const auto& x : r.reactions)
        if (x.node == node) return x;
    ADD_FAILURE() << "sem reação em N" << node;
    return {};
}
viga::solver::Displacement displacement(const Results& r, NodeId node) {
    for (const auto& d : r.displacements)
        if (d.node == node) return d;
    ADD_FAILURE() << "sem deslocamento em N" << node;
    return {};
}
const viga::solver::Piece& pieceOf(const Results& r, ElementId id, double s) {
    for (const auto& p : r.pieces)
        if (p.element == id && s >= p.s0 - 1e-9 && s <= p.s1 + 1e-9) return p;
    ADD_FAILURE() << "sem trecho em E" << id;
    return r.pieces.front();
}

#define EXPECT_REL(a, b) EXPECT_NEAR(a, b, 1e-7 * std::abs(double(b)))

// Cada barra reproduz os deslocamentos dos nós na outra ponta (sem liberações).
void expectCompatible(const StructuralModel& m, const Results& r) {
    double scale = 1e-12;
    for (const auto& d : r.displacements) scale = std::max({scale, std::abs(d.u), std::abs(d.v), std::abs(d.rotationLeft)});
    for (const auto& p : r.pieces) {
        if (std::abs(p.s1 - m.length(p.element)) > 1e-9) continue;
        const auto d = displacement(r, m.elements().at(p.element).end);
        const double u = p.axialDisplacement(p.s1), w = p.deflection(p.s1);
        EXPECT_NEAR(u * p.cx - w * p.cy, d.u, 1e-6 * scale) << "E" << p.element;
        EXPECT_NEAR(u * p.cy + w * p.cx, d.v, 1e-6 * scale) << "E" << p.element;
    }
}
}

TEST(StageA, TriangularLoadOnSimpleBeam) {
    auto m = beam(6);
    m.setSupport(1, kPinned);
    m.setSupport(2, kRoller);
    load(m, LoadType::Distributed, {0, 0}, {6, 0}, 0, LoadDirection::Y, -12000);  // 0 a 12 kN/m
    const auto r = solve(m);
    EXPECT_REL(reaction(r, 1).force, 12000 * 6 / 6.0);
    EXPECT_REL(reaction(r, 2).force, 12000 * 6 / 3.0);
    EXPECT_REL(r.maxMoment.value, 12000 * 36 / (9 * std::sqrt(3.0)));
    EXPECT_REL(r.maxMoment.x, 6 / std::sqrt(3.0));
    // Flecha máxima: w = 0,006522·qL⁴/EI em x = 0,5193 L.
    const double x = std::sqrt(1 - std::sqrt(8.0 / 15)) * 6;
    const double w = 12000 * x / (360 * kEI * 6) * (7 * std::pow(6, 4) - 10 * 36 * x * x + 3 * std::pow(x, 4));
    EXPECT_REL(r.minDeflection.value, -w);
    EXPECT_NEAR(r.minDeflection.x, x, 1e-6);
    expectCompatible(m, r);
}

TEST(StageA, TrapezoidalAndCantileverTriangular) {
    auto m = beam(4);
    m.setSupport(1, kFixed);
    load(m, LoadType::Distributed, {0, 0}, {4, 0}, -9000, LoadDirection::Y, 0);  // máxima no engaste
    const auto r = solve(m);
    EXPECT_REL(reaction(r, 1).force, 18000);
    EXPECT_REL(reaction(r, 1).moment, 9000 * 16 / 6.0);
    EXPECT_REL(displacement(r, 2).v, -9000 * std::pow(4, 4) / (30 * kEI));

    auto t = beam(6);
    t.setSupport(1, kPinned);
    t.setSupport(2, kRoller);
    load(t, LoadType::Distributed, {0, 0}, {6, 0}, -4000, LoadDirection::Y, -10000);
    const auto rt = solve(t);
    EXPECT_REL(reaction(rt, 1).force, (2 * 4000 + 10000) * 6 / 6.0);
    EXPECT_REL(reaction(rt, 2).force, (4000 + 2 * 10000) * 6 / 6.0);
    // Dividir a viga não muda nada: a variação segue a carga inteira.
    auto fine = t;
    for (double x : {1.0, 2.5, 4.0}) fine.addNode(x, true);
    const auto rf = solve(fine);
    EXPECT_REL(reaction(rf, 1).force, reaction(rt, 1).force);
    EXPECT_REL(rf.maxMoment.value, rt.maxMoment.value);
    EXPECT_NEAR(rf.maxMoment.x, rt.maxMoment.x, 1e-6);
    EXPECT_REL(rf.minDeflection.value, rt.minDeflection.value);
}

TEST(StageA, DeflectionBetweenNodes) {
    auto m = beam(8);
    m.setSupport(1, kPinned);
    m.setSupport(2, kRoller);
    load(m, LoadType::Distributed, {0, 0}, {8, 0}, -10000);
    const auto r = solve(m);  // um só elemento: a flecha está no meio dele
    EXPECT_REL(r.minDeflection.value, -5 * 10000 * std::pow(8, 4) / (384 * kEI));
    EXPECT_NEAR(r.minDeflection.x, 4, 1e-6);
    EXPECT_REL(r.maxRotation.value, 10000 * std::pow(8, 3) / (24 * kEI));
    EXPECT_REL(r.minRotation.value, -10000 * std::pow(8, 3) / (24 * kEI));

    auto p = beam(10);
    p.setSupport(1, kPinned);
    p.setSupport(2, kRoller);
    load(p, LoadType::PointForce, {7, 0}, {7, 0}, -15000);  // b = 3
    const auto rp = solve(p);
    EXPECT_REL(rp.minDeflection.value, -15000 * 3 * std::pow(100 - 9, 1.5) / (9 * std::sqrt(3.0) * 10 * kEI));
    EXPECT_NEAR(rp.minDeflection.x, std::sqrt((100 - 9) / 3.0), 1e-6);
}

TEST(StageA, InternalShearRelease) {
    // Engaste, ligação sem cortante no meio e engaste: a carga à direita não passa.
    auto m = frame({{0, 0}, {3, 0}, {6, 0}}, {{1, 2}, {2, 3}});
    m.setSupport(1, kFixed);
    m.setSupport(3, kFixed);
    ASSERT_FALSE(m.setReleases(2, kReleaseShear, 0));
    load(m, LoadType::Distributed, {3, 0}, {6, 0}, -6000);
    const auto r = solve(m);
    EXPECT_REL(reaction(r, 3).force, 18000);
    EXPECT_NEAR(reaction(r, 1).force, 0, 1e-6);
    EXPECT_NEAR(pieceOf(r, 2, 0).shear(0), 0, 1e-6);
    EXPECT_REL(pieceOf(r, 1, 0).moment(0), pieceOf(r, 2, 0).moment(0));  // o momento passa
    EXPECT_GT(std::abs(displacement(r, 2).v - pieceOf(r, 2, 0).deflection(0)), 1e-6);  // há degrau
    EXPECT_TRUE(m.setReleases(1, kReleaseShear, kReleaseShear));
}

TEST(StageA, MomentReleaseAtBarEndEqualsHinge) {
    auto a = frame({{0, 0}, {2, 0}, {6, 0}}, {{1, 2}, {2, 3}});
    a.setSupport(1, kFixed);
    a.setSupport(3, kRoller);
    load(a, LoadType::Distributed, {0, 0}, {6, 0}, -10000);
    auto b = a;
    a.setHinge(2, true);
    ASSERT_FALSE(b.setReleases(1, 0, kReleaseMoment));
    const auto ra = solve(a), rb = solve(b);
    EXPECT_REL(reaction(rb, 1).moment, reaction(ra, 1).moment);
    EXPECT_REL(reaction(rb, 3).force, reaction(ra, 3).force);
    EXPECT_REL(displacement(rb, 2).v, displacement(ra, 2).v);
    EXPECT_REL(displacement(rb, 2).rotationLeft, displacement(ra, 2).rotationLeft);
    EXPECT_REL(displacement(rb, 2).rotationRight, displacement(ra, 2).rotationRight);
}

TEST(StageB, AxialBar) {
    auto m = beam(5);
    m.setSupport(1, kFixed);
    load(m, LoadType::PointForce, {5, 0}, {5, 0}, 100000, LoadDirection::X);
    const auto r = solve(m);
    EXPECT_REL(reaction(r, 1).forceX, -100000);
    EXPECT_REL(r.maxAxial.value, 100000);
    EXPECT_REL(r.minAxial.value, 100000);
    EXPECT_REL(displacement(r, 2).u, 100000 * 5 / kEA);
    ASSERT_TRUE(r.maxStress);
    EXPECT_REL(r.maxStress->value, 100000 / kA);

    auto d = beam(4);  // carga axial distribuída: N varia linearmente
    d.setSupport(1, kFixed);
    load(d, LoadType::Distributed, {0, 0}, {4, 0}, 3000, LoadDirection::X);
    const auto rd = solve(d);
    EXPECT_REL(rd.maxAxial.value, 12000);
    EXPECT_REL(displacement(rd, 2).u, 3000 * 16 / (2 * kEA));
}

TEST(StageB, HorizontalForceNeedsHorizontalSupport) {
    auto m = beam(6);
    m.setSupport(1, kRoller);
    m.setSupport(2, kRoller);
    load(m, LoadType::PointForce, {3, 0}, {3, 0}, -10000);
    EXPECT_TRUE(analyze(m).results);  // só cargas verticais: calcula e avisa
    load(m, LoadType::PointForce, {3, 0}, {3, 0}, 5000, LoadDirection::X);
    const auto a = analyze(m);
    ASSERT_FALSE(a.results);
    EXPECT_NE(a.errors.front().find("instável"), std::string::npos);
    m.setSupport(1, kPinned);
    const auto r = solve(m);
    EXPECT_REL(reaction(r, 1).forceX, -5000);
}

TEST(StageB, CantileverFrame) {
    // Pilar de 3 m engastado e viga de 2 m com P na ponta.
    auto m = frame({{0, 0}, {0, 3}, {2, 3}}, {{1, 2}, {2, 3}});
    m.setSupport(1, kFixed);
    const double P = 10000, H = 3, L = 2;
    load(m, LoadType::PointForce, {2, 3}, {2, 3}, -P);
    const auto r = solve(m);
    EXPECT_REL(reaction(r, 1).force, P);
    EXPECT_REL(reaction(r, 1).moment, P * L);
    EXPECT_NEAR(reaction(r, 1).forceX, 0, 1e-6);
    EXPECT_REL(displacement(r, 3).v, -(P * L * L * L / (3 * kEI) + P * L * L * H / kEI + P * H / kEA));
    EXPECT_REL(displacement(r, 3).u, P * L * H * H / (2 * kEI));
    EXPECT_REL(pieceOf(r, 1, 0).axial(0), -P);       // pilar comprimido
    EXPECT_REL(std::abs(pieceOf(r, 1, 1).moment(1)), P * L);
    EXPECT_FALSE(r.horizontal);
    // Flexocompressão no pilar: N/A e M·y/I.
    ASSERT_TRUE(r.minStress);
    EXPECT_REL(r.minStress->value, -P / kA - P * L * 0.2 / kI);
    expectCompatible(m, r);
}

TEST(StageB, PortalFrameEquilibriumAndSubdivision) {
    auto m = frame({{0, 0}, {0, 4}, {6, 4}, {6, 0}}, {{1, 2}, {2, 3}, {4, 3}});
    m.setSupport(1, kFixed);
    m.setSupport(4, kPinned);
    load(m, LoadType::PointForce, {0, 4}, {0, 4}, 20000, LoadDirection::X);
    load(m, LoadType::Distributed, {0, 4}, {6, 4}, -15000);
    load(m, LoadType::Distributed, {0, 0}, {0, 4}, 5000, LoadDirection::X);
    const auto r = solve(m);
    double fx = 20000 + 5000 * 4, fy = -15000 * 6, mz = -20000 * 4 - 5000 * 4 * 2 - 15000 * 6 * 3;
    for (const auto& x : r.reactions) {
        const Point p = m.position(x.node);
        fx += x.forceX, fy += x.force;
        mz += x.moment + p.x * x.force - p.y * x.forceX;
    }
    EXPECT_NEAR(fx, 0, 1e-4);
    EXPECT_NEAR(fy, 0, 1e-4);
    EXPECT_NEAR(mz, 0, 1e-3);
    expectCompatible(m, r);
    auto fine = m;
    fine.addNodeAt(2.5, 4, true);
    fine.addNodeAt(0, 1.5, true);
    const auto rf = solve(fine);
    EXPECT_NEAR(reaction(rf, 1).moment, reaction(r, 1).moment, 1e-3);
    EXPECT_NEAR(reaction(rf, 4).force, reaction(r, 4).force, 1e-3);
    EXPECT_REL(displacement(rf, 2).u, displacement(r, 2).u);
    EXPECT_NEAR(rf.maxMoment.value, r.maxMoment.value, 1e-2);
}

TEST(StageB, InclinedBeamDirections) {
    // Barra de 3 m na horizontal por 4 m na vertical (L = 5).
    const auto base = [] {
        auto m = frame({{0, 0}, {3, 4}}, {{1, 2}});
        m.setSupport(1, kPinned);
        m.setSupport(2, kRoller);
        return m;
    };
    auto global = base();  // vertical por metro de barra
    load(global, LoadType::Distributed, {0, 0}, {3, 4}, -2000);
    auto r = solve(global);
    EXPECT_REL(reaction(r, 1).force + reaction(r, 2).force, 10000);
    EXPECT_REL(reaction(r, 2).force, 5000);

    auto projected = base();  // vertical por metro de projeção horizontal
    load(projected, LoadType::Distributed, {0, 0}, {3, 4}, -2000, LoadDirection::ProjectedY);
    r = solve(projected);
    EXPECT_REL(reaction(r, 1).force + reaction(r, 2).force, 6000);
    EXPECT_REL(r.maxMoment.value, 2000 * 9 / 8.0);

    auto normal = base();  // perpendicular à barra (vento)
    load(normal, LoadType::Distributed, {0, 0}, {3, 4}, -2000, LoadDirection::Local);
    r = solve(normal);
    EXPECT_REL(reaction(r, 1).forceX, -2000 * 5 * 0.8);
    EXPECT_REL(reaction(r, 1).force + reaction(r, 2).force, 2000 * 5 * 0.6);
    expectCompatible(normal, r);
}

TEST(StageB, EccentricForce) {
    auto m = beam(4);
    m.setSupport(1, kFixed);
    // Força de compressão 0,1 m acima do eixo, na ponta.
    load(m, LoadType::PointForce, {4, 0}, {4, 0}, -50000, LoadDirection::X, {}, 0.1);
    const auto r = solve(m);
    EXPECT_REL(r.minAxial.value, -50000);
    // Traciona a fibra de baixo (M positivo).
    EXPECT_REL(r.maxMoment.value, 50000 * 0.1);
    EXPECT_REL(r.minMoment.value, 50000 * 0.1);
    EXPECT_REL(displacement(r, 2).v, 50000 * 0.1 * 16 / (2 * kEI));
}

TEST(StageB, AxialReleaseAndTruss) {
    auto m = frame({{0, 0}, {3, 0}, {6, 0}}, {{1, 2}, {2, 3}});
    m.setSupport(1, kFixed);
    m.setSupport(3, kFixed);
    ASSERT_FALSE(m.setReleases(2, kReleaseAxial, 0));
    load(m, LoadType::PointForce, {3, 0}, {3, 0}, 9000, LoadDirection::X);
    const auto r = solve(m);
    EXPECT_REL(reaction(r, 1).forceX, -9000);
    EXPECT_NEAR(reaction(r, 3).forceX, 0, 1e-6);

    // Treliça de duas barras com rótulas: N = P/(2 sen θ).
    auto truss = frame({{0, 0}, {4, 3}, {8, 0}}, {{1, 2}, {2, 3}});
    truss.setSupport(1, kPinned);
    truss.setSupport(3, kPinned);
    truss.setHinge(2, true);
    ASSERT_FALSE(truss.setReleases(1, kReleaseMoment, 0));
    ASSERT_FALSE(truss.setReleases(2, 0, kReleaseMoment));
    load(truss, LoadType::PointForce, {4, 3}, {4, 3}, -12000);
    const auto rt = solve(truss);
    EXPECT_REL(rt.minAxial.value, -12000 / (2 * 0.6));
    EXPECT_NEAR(rt.maxMoment.value, 0, 1e-6);
    EXPECT_REL(reaction(rt, 1).forceX, 8000);
}

TEST(StageB, ModelGeometryInThePlane) {
    auto m = frame({{0, 0}, {0, 3}, {4, 3}}, {{2, 1}, {3, 2}});
    EXPECT_EQ(m.elements().at(1).start, 1);  // vertical: começa embaixo
    EXPECT_DOUBLE_EQ(m.length(1), 3);
    EXPECT_TRUE(m.addNodeAt(0, 3, false));
    EXPECT_TRUE(m.addNodeAt(0, 1, false));   // sobre a barra
    ASSERT_FALSE(m.addNodeAt(0, 1, true));
    EXPECT_EQ(m.elements().size(), 3u);
    EXPECT_TRUE(m.moveNodeTo(3, 0, 2));      // sobre o pilar
    ASSERT_FALSE(m.moveNodeTo(3, 4, 5));
    EXPECT_DOUBLE_EQ(m.length(2), std::hypot(4, 2));
    EXPECT_TRUE(m.validate().empty());
    EXPECT_FALSE(m.horizontal());
}

TEST(StageB, FileFormatKeepsNewData) {
    viga::persistence::Project p;
    p.model = frame({{0, 0}, {0, 3}, {4, 3}}, {{1, 2}, {2, 3}});
    p.model.setSupport(1, kFixed);
    p.model.setReleases(2, 0, kReleaseMoment);
    load(p.model, LoadType::Distributed, {0, 3}, {4, 3}, -1000, LoadDirection::ProjectedY, -3000);
    load(p.model, LoadType::PointForce, {0, 2}, {0, 2}, 500, LoadDirection::X, {}, 0.2);
    load(p.model, LoadType::PointForce, {4, 3}, {4, 3}, 700, LoadDirection::Local);
    const auto text = viga::persistence::toJson(p);
    EXPECT_NE(text.find("\"formatVersion\": \"3.2\""), std::string::npos);
    EXPECT_EQ(viga::persistence::fromJson(text).model, p.model);
}
