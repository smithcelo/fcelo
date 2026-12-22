// Avisos de tensão acima da resistência e de flecha acima de vão/limite.
#include "core/materials/Presets.h"
#include "core/solver/Solver.h"
#include "persistence/ProjectSerializer.h"

#include <gtest/gtest.h>

using namespace viga::model;
using viga::solver::Options;
using viga::solver::Results;

namespace {
// Seção 20x40 cm: A = 0,08 m², W = 0,005333 m³. Aço do exemplo: E = 200 GPa, 250 MPa.
constexpr double kEI = 200e9 * 0.2 * 0.064 / 12, kW = 0.2 * 0.16 / 6;

StructuralModel build(std::vector<Point> points, std::vector<std::pair<int, int>> bars, int material = 1) {
    StructuralModel m;
    m.addExampleLibrary();
    for (const auto& p : points) EXPECT_FALSE(m.addNodeAt(p.x, p.y, false));
    for (const auto& [a, b] : bars) {
        ElementId id = 0;
        EXPECT_FALSE(m.addElement(a, b, &id));
        m.assign({id}, material, 1);
    }
    return m;
}
void force(StructuralModel& m, Point at, double value) {
    EXPECT_FALSE(m.addLoad(Load{0, LoadType::PointForce, value}, at, at));
}
void uniform(StructuralModel& m, Point a, Point b, double value) {
    EXPECT_FALSE(m.addLoad(Load{0, LoadType::Distributed, value}, a, b));
}
Results solve(const StructuralModel& m, Options options = {}) {
    const auto a = viga::solver::analyze(m, options);
    EXPECT_TRUE(a.results) << (a.errors.empty() ? "" : a.errors.front());
    return a.results.value_or(Results{});
}
StructuralModel cantilever(double length, double load, int material = 1) {
    auto m = build({{0, 0}, {length, 0}}, {{1, 2}}, material);
    EXPECT_FALSE(m.setSupport(1, kFixed));
    force(m, {length, 0}, -load);
    return m;
}
}

TEST(StressCheck, WarnsAboveStrengthInTensionAndCompression) {
    const auto below = solve(cantilever(2, 200e6 * kW / 2));
    EXPECT_TRUE(below.stressWarnings.empty());
    EXPECT_EQ(below.stressChecked, 1);
    const auto above = solve(cantilever(2, 300e6 * kW / 2));
    ASSERT_EQ(above.stressWarnings.size(), 2u);
    for (const auto& w : above.stressWarnings) {
        EXPECT_NEAR(w.stress, 300e6, 1);
        EXPECT_NEAR(w.limit, 250e6, 1);
    }
    EXPECT_NE(above.stressWarnings[0].tension, above.stressWarnings[1].tension);
}

TEST(StressCheck, UsesEachStrengthAndReportsMissingOnes) {
    // Concreto do exemplo: 2,6 MPa à tração e 25 MPa à compressão.
    const auto concrete = solve(cantilever(2, 5e6 * kW / 2, 2));
    ASSERT_EQ(concrete.stressWarnings.size(), 1u);
    EXPECT_TRUE(concrete.stressWarnings[0].tension);
    // Madeira do exemplo não tem resistência: avisa que não verificou.
    const auto wood = solve(cantilever(2, 100e6 * kW / 2, 3));
    EXPECT_TRUE(wood.stressWarnings.empty());
    EXPECT_EQ(wood.stressChecked, 0);
    bool told = false;
    for (const auto& note : wood.notes) told = told || note.find("resistência") != std::string::npos;
    EXPECT_TRUE(told);
}

TEST(StressCheck, PresetsCarryCharacteristicStrengths) {
    for (const auto& m : presetMaterials()) {
        if (m.name.find("C25") != std::string::npos) {
            EXPECT_DOUBLE_EQ(m.strengthCompression, 25e6);
            EXPECT_NEAR(m.strengthTension, 2.565e6, 0.001e6);  // NBR 6118, fct,m
        }
        if (m.name.find("A36") != std::string::npos) EXPECT_DOUBLE_EQ(m.strengthTension, 250e6);
    }
    viga::persistence::Project p;
    p.model = build({{0, 0}, {1, 0}}, {{1, 2}});
    p.analysis.deflectionRatio = 360;
    p.analysis.cantileverDouble = true;
    const auto text = viga::persistence::toJson(p);
    const auto back = viga::persistence::fromJson(text);
    EXPECT_EQ(back.model, p.model);
    EXPECT_EQ(back.analysis, p.analysis);
}

TEST(DeflectionCheck, SpanIsBetweenSupportsNotPerElement) {
    // Biapoiada de 6 m em três elementos, δ = 5qL⁴/384EI = 30 mm > L/250 = 24 mm.
    auto m = build({{0, 0}, {2, 0}, {4, 0}, {6, 0}}, {{1, 2}, {2, 3}, {3, 4}});
    EXPECT_FALSE(m.setSupport(1, kPinned));
    EXPECT_FALSE(m.setSupport(4, kRoller));
    uniform(m, {0, 0}, {6, 0}, -0.03 * 384 * kEI / (5 * 1296));
    const auto r = solve(m);
    EXPECT_EQ(r.spansChecked, 1);
    ASSERT_EQ(r.deflectionWarnings.size(), 1u);
    const auto& w = r.deflectionWarnings[0];
    EXPECT_NEAR(w.deflection, 0.030, 1e-7);
    EXPECT_NEAR(w.limit, 0.024, 1e-12);
    EXPECT_NEAR(w.length, 6, 1e-12);
    EXPECT_EQ(w.elements, (std::vector<ElementId>{1, 2, 3}));
    Options looser;
    looser.deflectionRatio = 150;
    EXPECT_TRUE(solve(m, looser).deflectionWarnings.empty());
    looser.deflectionRatio = 0;
    EXPECT_EQ(solve(m, looser).spansChecked, 0);
    // Com um apoio no meio passam a ser dois vãos.
    EXPECT_FALSE(m.setSupport(2, kRoller));
    EXPECT_EQ(solve(m).spansChecked, 2);
}

TEST(DeflectionCheck, CantileverLengthAndOption) {
    // Balanço de 3 m, δ = PL³/3EI = 18 mm > 3 m/250 = 12 mm.
    const auto m = cantilever(3, 0.018 * 3 * kEI / 27);
    const auto r = solve(m);
    ASSERT_EQ(r.deflectionWarnings.size(), 1u);
    EXPECT_TRUE(r.deflectionWarnings[0].cantilever);
    EXPECT_NEAR(r.deflectionWarnings[0].limit, 0.012, 1e-12);
    Options code;
    code.cantileverDouble = true;  // vão = 2 × 3 m: limite 24 mm
    EXPECT_TRUE(solve(m, code).deflectionWarnings.empty());
}

TEST(DeflectionCheck, FrameBeamIsMeasuredBetweenColumns) {
    // Pórtico com um pilar apoiado no meio da viga: ele não divide o vão.
    auto m = build({{0, 0}, {0, 3}, {3, 3}, {6, 3}, {6, 0}, {3, 5}}, {{1, 2}, {2, 3}, {3, 4}, {5, 4}, {3, 6}});
    EXPECT_FALSE(m.setSupport(1, kFixed));
    EXPECT_FALSE(m.setSupport(5, kFixed));
    force(m, {3, 5}, -100e3);
    const auto r = solve(m);
    EXPECT_EQ(r.spansChecked, 1);  // pilares não entram
    EXPECT_TRUE(r.deflectionWarnings.empty());
    Options strict;
    strict.deflectionRatio = 1e5;
    const auto tight = solve(m, strict);
    ASSERT_EQ(tight.deflectionWarnings.size(), 1u);
    EXPECT_EQ(tight.deflectionWarnings[0].elements, (std::vector<ElementId>{2, 3}));
    EXPECT_NEAR(tight.deflectionWarnings[0].length, 6, 1e-12);
}
