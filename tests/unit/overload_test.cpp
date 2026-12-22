// Aviso de carga acima da crítica de flambagem, em qualquer tipo de análise.
#include "core/solver/Solver.h"

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>

using namespace viga::model;
using viga::solver::Analysis;
using viga::solver::AnalysisType;
using viga::solver::Options;

namespace {
// Aço, seção 20x40 cm (eixo forte); balanço vertical de 8 m: Pcr = π²EI/(4L²).
constexpr double kEI = 200e9 * 0.2 * 0.4 * 0.4 * 0.4 / 12, kL = 8;
const double kPcr = std::numbers::pi * std::numbers::pi * kEI / (4 * kL * kL);

StructuralModel build(std::vector<Point> points, std::vector<std::pair<int, int>> bars) {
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
void press(StructuralModel& m, Point at, double value) {
    EXPECT_FALSE(m.addLoad(Load{0, LoadType::PointForce, -value}, at, at));
}
Analysis run(const StructuralModel& m, AnalysisType type = AnalysisType::Linear) {
    Options options;
    options.type = type;
    return viga::solver::analyze(m, options);
}
StructuralModel column(double load) {
    auto m = build({{0, 0}, {0, kL}}, {{1, 2}});
    EXPECT_FALSE(m.setSupport(1, kFixed));
    press(m, {0, kL}, load);
    return m;
}
}

TEST(Overload, WarnsOnlyAboveCriticalLoad) {
    const auto below = run(column(0.95 * kPcr));
    ASSERT_TRUE(below.results);
    EXPECT_FALSE(below.overload);
    const auto above = run(column(1.25 * kPcr));
    ASSERT_TRUE(above.results);  // a análise linear continua mostrando os resultados
    ASSERT_TRUE(above.overload);
    EXPECT_NEAR(above.overload->factor, 0.8, 0.001);
    ASSERT_EQ(above.overload->bars.size(), 1u);
    EXPECT_NEAR(above.overload->bars[0].axial, 1.25 * kPcr, 1);
    EXPECT_NEAR(above.overload->bars[0].critical, kPcr, 0.001 * kPcr);
}

TEST(Overload, AppearsInEveryAnalysisType) {
    auto m = column(1.25 * kPcr);
    Load side{0, LoadType::PointForce, 1e3};
    side.direction = LoadDirection::X;
    EXPECT_FALSE(m.addLoad(side, {0, kL}, {0, kL}));
    for (const auto type : {AnalysisType::Linear, AnalysisType::PDelta, AnalysisType::LargeDisplacement,
                            AnalysisType::Buckling}) {
        const auto a = run(m, type);
        ASSERT_TRUE(a.overload) << static_cast<int>(type);
        EXPECT_NEAR(a.overload->factor, 0.8, 0.001);
    }
    // A segunda ordem não tem equilíbrio aqui, mas o aviso vale.
    EXPECT_FALSE(run(m, AnalysisType::PDelta).results);
}

TEST(Overload, NamesOnlyTheBarsThatBuckle) {
    // Dois balanços independentes: só o segundo passa da crítica.
    auto two = build({{0, 0}, {0, kL}, {5, 0}, {5, kL}}, {{1, 2}, {3, 4}});
    EXPECT_FALSE(two.setSupport(1, kFixed));
    EXPECT_FALSE(two.setSupport(3, kFixed));
    press(two, {0, kL}, 0.5 * kPcr);
    press(two, {5, kL}, 1.5 * kPcr);
    const auto a = run(two);
    ASSERT_TRUE(a.overload);
    ASSERT_EQ(a.overload->bars.size(), 1u);
    EXPECT_EQ(a.overload->bars[0].element, 2);

    // Pórtico: os pilares flambam; a viga, não.
    auto portal = build({{0, 0}, {0, kL}, {6, kL}, {6, 0}}, {{1, 2}, {2, 3}, {4, 3}});
    EXPECT_FALSE(portal.setSupport(1, kFixed));
    EXPECT_FALSE(portal.setSupport(4, kFixed));
    press(portal, {0, kL}, 5 * kPcr);
    press(portal, {6, kL}, 5 * kPcr);
    const auto b = run(portal);
    ASSERT_TRUE(b.overload);
    ASSERT_EQ(b.overload->bars.size(), 2u);
    for (const auto& bar : b.overload->bars) EXPECT_NE(bar.element, 2);
}

TEST(Overload, ColumnSplitInPiecesIsMarkedWhole) {
    std::vector<Point> points;
    std::vector<std::pair<int, int>> bars;
    for (int i = 0; i <= 10; ++i) points.push_back({0, kL * i / 10});
    for (int i = 1; i <= 10; ++i) bars.push_back({i, i + 1});
    auto m = build(points, bars);
    EXPECT_FALSE(m.setSupport(1, kFixed));
    press(m, {0, kL}, 1.25 * kPcr);
    const auto a = run(m);
    ASSERT_TRUE(a.overload);
    EXPECT_EQ(a.overload->bars.size(), 10u);
    EXPECT_NEAR(a.overload->factor, 0.8, 0.001);
}
