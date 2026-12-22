// Etapa C: flambagem, segunda ordem, imperfeições e grandes deslocamentos,
// comparados a soluções clássicas. Também as ligações semirrígidas (Etapa D).
#include "core/solver/Solver.h"

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>

using namespace viga::model;
using viga::solver::Analysis;
using viga::solver::AnalysisType;
using viga::solver::Options;
using viga::solver::Results;

namespace {
constexpr double kPi = std::numbers::pi;
// Aço e seção 20x40 cm; EI do eixo forte.
constexpr double kE = 200e9, kI = 0.2 * 0.4 * 0.4 * 0.4 / 12, kEI = kE * kI;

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
void force(StructuralModel& m, Point at, double value, LoadDirection direction = LoadDirection::Y) {
    Load spec{0, LoadType::PointForce, value};
    spec.direction = direction;
    const auto error = m.addLoad(spec, at, at);
    EXPECT_FALSE(error) << error.value_or("");
}
void uniform(StructuralModel& m, Point a, Point b, double value) {
    const auto error = m.addLoad(Load{0, LoadType::Distributed, value}, a, b);
    EXPECT_FALSE(error) << error.value_or("");
}
Analysis run(const StructuralModel& m, AnalysisType type, double plumb = 0, double bow = 0) {
    Options options;
    options.type = type;
    options.plumb = plumb;
    options.bow = bow;
    return viga::solver::analyze(m, options);
}
Results solve(const StructuralModel& m, AnalysisType type, double plumb = 0, double bow = 0) {
    const auto a = run(m, type, plumb, bow);
    EXPECT_TRUE(a.errors.empty()) << (a.errors.empty() ? "" : a.errors.front());
    return a.results.value_or(Results{});
}
viga::solver::Displacement at(const Results& r, NodeId node) {
    for (const auto& d : r.displacements)
        if (d.node == node) return d;
    ADD_FAILURE() << "sem deslocamento em N" << node;
    return {};
}
double peakMoment(const Results& r) { return std::max(std::abs(r.maxMoment.value), std::abs(r.minMoment.value)); }

#define EXPECT_PERCENT(value, expected, percent) \
    EXPECT_NEAR(value, expected, std::abs(expected) * (percent) / 100.0)

// Pilar de altura L com carga P para baixo no topo.
StructuralModel column(double L, double P, Support base, Support top) {
    auto m = frame({{0, 0}, {0, L}}, {{1, 2}});
    EXPECT_FALSE(m.setSupport(1, base));
    EXPECT_FALSE(m.setSupport(2, top));
    force(m, {0, L}, -P);
    return m;
}
}

TEST(Stability, EulerColumns) {
    const double L = 6, P = 1000e3, euler = kPi * kPi * kEI / (L * L);
    const struct { Support base, top; double factor; } cases[] = {
        {kPinned, {true, false, false}, 1},                // biarticulado
        {kFixed, {}, 0.25},                                // em balanço
        {kFixed, {true, false, false}, 20.1907 / (kPi * kPi)},  // engastado-articulado
        {kFixed, {true, false, true}, 4}};                 // biengastado
    for (const auto& c : cases) {
        const auto r = solve(column(L, P, c.base, c.top), AnalysisType::Buckling);
        ASSERT_FALSE(r.modes.empty());
        EXPECT_PERCENT(r.modes[0].factor, c.factor * euler / P, 0.02);
        ASSERT_EQ(r.compressed.size(), 1u);
        EXPECT_PERCENT(r.compressed[0].k, 1 / std::sqrt(c.factor), 0.02);
    }
    // O segundo modo do biarticulado tem quatro vezes a carga.
    const auto r = solve(column(L, P, kPinned, {true, false, false}), AnalysisType::Buckling);
    ASSERT_GE(r.modes.size(), 2u);
    EXPECT_PERCENT(r.modes[1].factor, 4 * euler / P, 0.1);
}

TEST(Stability, SwayPortalWithStiffBeam) {
    const double h = 4, P = 500e3, euler = kPi * kPi * kEI / (h * h);
    for (const auto& [base, expected] : {std::pair{kFixed, 1.0}, std::pair{kPinned, 0.25}}) {
        auto m = frame({{0, 0}, {0, h}, {5, h}, {5, 0}}, {{1, 2}, {2, 3}, {4, 3}});
        Section rigid = m.sections().at(1);
        rigid.shape = "custom", rigid.id = 0, rigid.name = "rígida", rigid.inertia *= 1e5, rigid.area *= 1e3;
        int id = 0;
        ASSERT_FALSE(m.putSection(rigid, &id));
        m.assign({2}, std::nullopt, id);
        // Pilares sem encurtamento, para a viga não girar (hipótese da solução clássica).
        Section stiff = m.sections().at(1);
        stiff.shape = "custom", stiff.id = 0, stiff.name = "pilar", stiff.area *= 1e3;
        int column = 0;
        ASSERT_FALSE(m.putSection(stiff, &column));
        m.assign({1, 3}, std::nullopt, column);
        EXPECT_FALSE(m.setSupport(1, base));
        EXPECT_FALSE(m.setSupport(4, base));
        force(m, {0, h}, -P);
        force(m, {5, h}, -P);
        const auto r = solve(m, AnalysisType::Buckling);
        ASSERT_FALSE(r.modes.empty());
        EXPECT_PERCENT(r.modes[0].factor, expected * euler / P, 0.1);
    }
}

TEST(Stability, PDeltaCantilever) {
    const double L = 6, H = 50e3, P = 0.5 * kPi * kPi * kEI / (4 * L * L), k = std::sqrt(P / kEI);
    auto m = frame({{0, 0}, {0, L}}, {{1, 2}});
    EXPECT_FALSE(m.setSupport(1, kFixed));
    force(m, {0, L}, -P);
    force(m, {0, L}, H, LoadDirection::X);
    const auto r = solve(m, AnalysisType::PDelta);
    const double sway = H / (P * k) * (std::tan(k * L) - k * L);
    EXPECT_PERCENT(at(r, 2).u, sway, 0.05);
    EXPECT_PERCENT(peakMoment(r), H * std::tan(k * L) / k, 0.05);
    ASSERT_EQ(r.reactions.size(), 1u);
    EXPECT_PERCENT(std::abs(r.reactions[0].moment), H * std::tan(k * L) / k, 0.05);
    EXPECT_PERCENT(r.reactions[0].force, P, 1e-6);
    ASSERT_TRUE(r.firstOrder);
    EXPECT_PERCENT(r.firstOrder->sway, H * L * L * L / (3 * kEI), 0.01);
    EXPECT_PERCENT(r.firstOrder->moment, H * L, 0.01);
}

TEST(Stability, BeamColumnInCompressionAndTension) {
    const double L = 8, q = 20e3;
    for (const double axial : {-0.4, 0.4}) {  // fração da carga de Euler
        const double N = axial * kPi * kPi * kEI / (L * L), k = std::sqrt(std::abs(N) / kEI);
        auto m = frame({{0, 0}, {L, 0}}, {{1, 2}});
        EXPECT_FALSE(m.setSupport(1, kPinned));
        EXPECT_FALSE(m.setSupport(2, kRoller));
        force(m, {L, 0}, N, LoadDirection::X);
        uniform(m, {0, 0}, {L, 0}, -q);
        const auto r = solve(m, AnalysisType::PDelta);
        const double expected = N < 0 ? q / (k * k) * (1 / std::cos(k * L / 2) - 1)
                                      : q / (k * k) * (1 - 1 / std::cosh(k * L / 2));
        EXPECT_PERCENT(peakMoment(r), expected, 0.05);
        const double deflection = std::abs((expected - q * L * L / 8) / N);
        EXPECT_PERCENT(std::abs(r.minDeflection.value), deflection, 0.05);
    }
}

TEST(Stability, PDeltaWithoutAxialForceEqualsLinear) {
    auto m = frame({{0, 0}, {5, 0}}, {{1, 2}});
    EXPECT_FALSE(m.setSupport(1, kPinned));
    EXPECT_FALSE(m.setSupport(2, kRoller));
    uniform(m, {0, 0}, {5, 0}, -10e3);
    const auto linear = solve(m, AnalysisType::Linear), second = solve(m, AnalysisType::PDelta);
    EXPECT_PERCENT(peakMoment(second), peakMoment(linear), 1e-6);
    EXPECT_PERCENT(second.minDeflection.value, linear.minDeflection.value, 1e-4);
    EXPECT_PERCENT(second.reactions[0].force, 25e3, 1e-6);
}

TEST(Stability, AboveCriticalLoadHasNoSecondOrderResult) {
    const double L = 6, P = 1.2 * kPi * kPi * kEI / (L * L);
    const auto a = run(column(L, P, kPinned, {true, false, false}), AnalysisType::PDelta);
    EXPECT_FALSE(a.results);
    ASSERT_FALSE(a.errors.empty());
    EXPECT_NE(a.errors.front().find("flambagem"), std::string::npos);
    // Sem compressão não há flambagem.
    const auto tension = run(column(L, -P, kPinned, {true, false, false}), AnalysisType::Buckling);
    EXPECT_FALSE(tension.results);
}

TEST(Stability, ImperfectionsAmplify) {
    const double L = 6, euler = kPi * kPi * kEI / (L * L);
    // Curvatura inicial e0 com a forma do 1º modo, P = metade da crítica:
    // flecha adicional e0 e momento 2·P·e0 no meio.
    const double e0 = 0.02, P = 0.5 * euler;
    const auto bowed = solve(column(L, P, kPinned, {true, false, false}), AnalysisType::PDelta, 0, e0);
    EXPECT_PERCENT(peakMoment(bowed), 2 * P * e0, 0.2);
    const double middle = std::max(std::abs(bowed.maxDeflection.value), std::abs(bowed.minDeflection.value));
    EXPECT_PERCENT(middle, e0, 0.5);

    // Desaprumo φ em um balanço: como uma força horizontal P·φ no topo.
    const double plumb = 1.0 / 200, Pc = 0.5 * euler / 4, k = std::sqrt(Pc / kEI);
    const auto tilted = solve(column(L, Pc, kFixed, {}), AnalysisType::PDelta, plumb);
    EXPECT_PERCENT(at(tilted, 2).u, plumb / k * (std::tan(k * L) - k * L), 0.3);
    EXPECT_PERCENT(peakMoment(tilted), Pc * plumb * std::tan(k * L) / k, 0.3);
}

TEST(Stability, LargeDisplacementRollUp) {
    const double L = 10, bend = kEI / L;
    for (const auto& [turn, tipX, tipY] : {std::tuple{kPi, 0.0, 2 * L / kPi}, std::tuple{2 * kPi, 0.0, 0.0}}) {
        auto m = frame({{0, 0}, {L, 0}}, {{1, 2}});
        EXPECT_FALSE(m.setSupport(1, kFixed));
        ASSERT_FALSE(m.addLoad(Load{0, LoadType::PointMoment, turn * bend}, {L, 0}, {L, 0}));
        const auto r = solve(m, AnalysisType::LargeDisplacement);
        const auto tip = at(r, 2);
        EXPECT_NEAR(L + tip.u, tipX, 0.01 * L);
        EXPECT_NEAR(tip.v, tipY, 0.01 * L);
        EXPECT_PERCENT(tip.rotationLeft, turn, 0.01);
        EXPECT_PERCENT(r.maxMoment.value, turn * bend, 0.01);
    }
}

TEST(Stability, LargeDisplacementCantileverWithEndForce) {
    // Elástica de Mattiasson (1981): PL²/EI, flecha/L e encurtamento/L.
    const double L = 10;
    for (const auto& [load, down, back] :
         {std::tuple{1.0, 0.30172, 0.05643}, std::tuple{10.0, 0.81061, 0.55500}}) {
        auto m = frame({{0, 0}, {L, 0}}, {{1, 2}});
        EXPECT_FALSE(m.setSupport(1, kFixed));
        const double P = load * kEI / (L * L);
        force(m, {L, 0}, -P);
        const auto r = solve(m, AnalysisType::LargeDisplacement);
        const auto tip = at(r, 2);
        EXPECT_PERCENT(-tip.v / L, down, 0.3);
        EXPECT_PERCENT(-tip.u / L, back, 0.6);
        // Equilíbrio na posição deformada: o braço encurta junto com a viga.
        EXPECT_PERCENT(r.reactions[0].moment, P * (L + tip.u), 0.01);
        EXPECT_PERCENT(r.reactions[0].force, P, 1e-4);
    }
}

TEST(Stability, SmallLoadsAgreeAcrossAnalyses) {
    auto m = frame({{0, 0}, {0, 3}, {4, 3}, {4, 0}}, {{1, 2}, {2, 3}, {4, 3}});
    EXPECT_FALSE(m.setSupport(1, kFixed));
    EXPECT_FALSE(m.setSupport(4, kPinned));
    uniform(m, {0, 3}, {4, 3}, -15e3);
    force(m, {0, 3}, 20e3, LoadDirection::X);
    const auto linear = solve(m, AnalysisType::Linear);
    for (const auto type : {AnalysisType::PDelta, AnalysisType::LargeDisplacement}) {
        const auto r = solve(m, type);
        EXPECT_PERCENT(at(r, 2).u, at(linear, 2).u, 1.0);
        EXPECT_PERCENT(peakMoment(r), peakMoment(linear), 1.0);
        EXPECT_PERCENT(r.reactions[0].force + r.reactions[1].force, 60e3, 1e-4);
        EXPECT_PERCENT(r.reactions[0].forceX + r.reactions[1].forceX, -20e3, 1e-4);
    }
}

TEST(Stability, LargeDisplacementRefusesSlidingReleases) {
    auto m = frame({{0, 0}, {5, 0}}, {{1, 2}});
    EXPECT_FALSE(m.setSupport(1, kFixed));
    EXPECT_FALSE(m.setSupport(2, kFixed));
    EXPECT_FALSE(m.setReleases(1, kReleaseShear, 0));
    const auto a = run(m, AnalysisType::LargeDisplacement);
    EXPECT_FALSE(a.results);
    ASSERT_FALSE(a.errors.empty());
    EXPECT_NE(a.errors.front().find("E1"), std::string::npos);
}

TEST(SemiRigid, SpringAtCantileverBaseAndBeamEnds) {
    const double L = 4, P = 30e3, k = 5e7;
    auto cantilever = frame({{0, 0}, {L, 0}}, {{1, 2}});
    EXPECT_FALSE(cantilever.setSupport(1, kFixed));
    EXPECT_FALSE(cantilever.setSpring(1, true, k));
    force(cantilever, {L, 0}, -P);
    for (const auto type : {AnalysisType::Linear, AnalysisType::PDelta}) {
        const auto r = solve(cantilever, type);
        EXPECT_PERCENT(-at(r, 2).v, P * L * L * L / (3 * kEI) + P * L * L / k, 1e-4);
    }
    const double q = 20e3;
    auto beam = frame({{0, 0}, {L, 0}}, {{1, 2}});
    EXPECT_FALSE(beam.setSupport(1, kFixed));
    EXPECT_FALSE(beam.setSupport(2, kFixed));
    EXPECT_FALSE(beam.setSpring(1, true, k));
    EXPECT_FALSE(beam.setSpring(1, false, k));
    uniform(beam, {0, 0}, {L, 0}, -q);
    const auto r = solve(beam, AnalysisType::Linear);
    const double end = q * L * L / 12 / (1 + 2 * kEI / (k * L));
    EXPECT_PERCENT(-r.minMoment.value, end, 1e-6);
    EXPECT_PERCENT(r.maxMoment.value, q * L * L / 8 - end, 1e-6);
}
