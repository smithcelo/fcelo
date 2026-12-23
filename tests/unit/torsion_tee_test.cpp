// Seções T, torção e detalhamento de vigas no espaço (NBR 6118:2023).
// Os valores de referência foram calculados à mão, com as fórmulas da norma.
#include "core/concrete/Design.h"
#include "core/concrete/Formulas.h"
#include "core/concrete/Takeoff.h"
#include "core/results/Intensity.h"
#include "core/sections/Shapes.h"
#include "core/solver/Solver.h"
#include "persistence/ProjectSerializer.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>

using namespace viga::model;
namespace rc = viga::concrete;
using viga::solver::Options;

namespace {
int section(StructuralModel& m, const char* shape, std::vector<double> dims) {
    int id = 0;
    EXPECT_FALSE(m.putSection({0, "Seção", 0, 0, "cm2", "cm4", shape, dims, "cm"}, &id));
    return id;
}
// Barras entre os pontos dados, em sequência, com o concreto do exemplo.
StructuralModel chain(const std::vector<Point3>& points, const char* shape, std::vector<double> dims) {
    StructuralModel m;
    m.addExampleLibrary();
    const int used = section(m, shape, std::move(dims));
    for (const auto& p : points) EXPECT_FALSE(m.addNode3d(p, false));
    for (int i = 1; i < static_cast<int>(points.size()); ++i) {
        ElementId id = 0;
        EXPECT_FALSE(m.addElement(i, i + 1, &id));
        EXPECT_FALSE(m.assign({id}, 2, used));
    }
    return m;
}
void load(StructuralModel& m, int element, double value) {
    Load q{1, LoadType::Distributed, value};
    q.segments = {{element, 0, m.length(element)}};
    ASSERT_TRUE(m.insertLoad(q));
}
// Viga em balanço com um braço na ponta: momento, cortante e torção juntos.
StructuralModel balcony(double force = 20e3) {
    auto m = chain({{0, 0, 0}, {3, 0, 0}, {3, 1, 0}}, "rectangle", {0.3, 0.6});
    EXPECT_FALSE(m.setSupport(1, kFixed3d));
    Load p{1, LoadType::PointForce, -force};
    p.node = 3;
    EXPECT_TRUE(m.insertLoad(p));
    return m;
}
}

TEST(Sections, TeePropertiesMatchHandCalculation) {
    // h = 50, bf = 60, bw = 15, hf = 10 cm.
    const auto t = viga::sections::compute("t", {0.5, 0.6, 0.15, 0.1});
    ASSERT_TRUE(t);
    EXPECT_NEAR(t->area, 0.6 * 0.1 + 0.15 * 0.4, 1e-12);
    // Centro de gravidade a partir do fundo: (0,06·0,45 + 0,06·0,2) / 0,12.
    EXPECT_NEAR(t->bottom, 0.325, 1e-12);
    EXPECT_NEAR(t->top, 0.175, 1e-12);
    EXPECT_NEAR(t->inertia, 0.6 * 1e-3 / 12 + 0.06 * 0.125 * 0.125 + 0.15 * 0.064 / 12 + 0.06 * 0.125 * 0.125,
                1e-12);
    const auto inverted = viga::sections::compute("t_inverted", {0.5, 0.6, 0.15, 0.1});
    ASSERT_TRUE(inverted);
    EXPECT_NEAR(inverted->bottom, t->top, 1e-12);
    EXPECT_FALSE(viga::sections::compute("t", {0.5, 0.15, 0.15, 0.1}));
    EXPECT_FALSE(viga::sections::compute("t", {0.1, 0.6, 0.15, 0.1}));
}

TEST(Concrete, FlangedFlexureMatchesHandCalculation) {
    const rc::Params p;
    const rc::Flange flange{0.6, 0.1};
    // Linha neutra dentro da mesa: vale a seção retangular de largura bf.
    EXPECT_NEAR(rc::requiredSteel(p, 0.15, 0.45, 100e3, flange), 5.257e-4, 1e-6);
    // Passando da mesa: abas inteiras e o resto na alma.
    const double area = rc::requiredSteel(p, 0.15, 0.45, 400e3, flange);
    EXPECT_NEAR(area, 2.3466e-3, 2e-6);
    EXPECT_NEAR(rc::resistingMoment(p, 0.15, 0.45, area, flange), 400e3, 100);
    // Sem mesa do lado comprimido a alma sozinha não dá conta.
    EXPECT_LT(rc::requiredSteel(p, 0.15, 0.45, 400e3), 0);
}

TEST(Concrete, TorsionTubeMatchesHandCalculation) {
    const rc::Params p;
    const auto thin = rc::torsionTube(0.2, 0.5, 0.045);
    EXPECT_NEAR(thin.he, 0.1 / 1.4, 1e-9);  // A/u < 2c1
    EXPECT_NEAR(thin.area, 0.11 * 0.41, 1e-9);
    EXPECT_NEAR(rc::torsionCrushing(p, thin), 25886, 5);
    const auto thick = rc::torsionTube(0.4, 0.8, 0.045);
    EXPECT_NEAR(thick.he, 0.32 / 2.4, 1e-9);
    EXPECT_NEAR(thick.area, (0.4 - thick.he) * (0.8 - thick.he), 1e-9);
}

TEST(Detailing3d, TorsionAddsStirrupsAndSideBars) {
    auto m = balcony();
    const auto a = viga::solver::analyze(m, {});
    ASSERT_TRUE(a.spatial) << (a.errors.empty() ? "" : a.errors.front());
    const auto d = rc::design(m, *a.spatial, {0, {1}, {}});
    ASSERT_TRUE(d.ok()) << (d.errors.empty() ? d.failures.front() : d.errors.front());
    ASSERT_EQ(d.supports.size(), 1u);
    // T = 20 kN × 1 m; Td = 28 kN·m; Ae = 0,2 × 0,5 m²; ue = 1,4 m.
    EXPECT_NEAR(std::abs(d.stations.front().td), 28e3, 50);
    EXPECT_NEAR(d.torsionSteel, 28e3 / (2 * 0.1 * 500e6 / 1.15) * 1.4, 2e-6);
    EXPECT_GT(d.torsionRatio, 0.1);
    EXPECT_LE(d.torsionRatio, 1);
    double sides = 0;
    for (const auto& bar : d.bars)
        if (bar.face == rc::Face::Skin) sides += rc::barArea(bar.diameter);
    EXPECT_GE(sides, 2 * d.torsionSteel * 0.5 / 1.4 - 1e-9);
    for (const auto& s : d.stations) {
        EXPECT_GE(s.steelBottom, s.requiredBottom - 1e-9);
        EXPECT_GE(s.steelTop, s.requiredTop - 1e-9);
        EXPECT_LE(s.momentRatio(), 1 + 1e-6);
        EXPECT_LE(s.shearRatio(), 1 + 1e-6);
    }
    // Sem o braço não há torção e os estribos ficam mais leves.
    auto straight = balcony();
    straight.remove({3}, {});
    Load p{2, LoadType::PointForce, -20e3};
    p.node = 2;
    ASSERT_TRUE(straight.insertLoad(p));
    const auto plain = viga::solver::analyze(straight, {});
    ASSERT_TRUE(plain.results);
    const auto without = rc::design(straight, *plain.results, {0, {1}, {}});
    ASSERT_TRUE(without.ok());
    EXPECT_EQ(without.torsionRatio, 0);
    EXPECT_GT(d.stirrupMass + d.steelMass, without.stirrupMass + without.steelMass);
}

TEST(Detailing3d, TooMuchTorsionIsNeverApproved) {
    auto m = balcony(90e3);
    const auto a = viga::solver::analyze(m, {});
    ASSERT_TRUE(a.spatial);
    const auto d = rc::design(m, *a.spatial, {0, {1}, {}});
    EXPECT_FALSE(d.ok());
}

TEST(Detailing3d, BeamInDepthMatchesTheSameBeamInThePlane) {
    auto deep = chain({{0, 0, 0}, {0, 6, 0}}, "rectangle", {0.2, 0.5});
    ASSERT_FALSE(deep.setSupport(1, Support{true, true, true, true}));
    ASSERT_FALSE(deep.setSupport(2, Support{true, true}));
    load(deep, 1, -20e3);
    auto flat = chain({{0, 0, 0}, {6, 0, 0}}, "rectangle", {0.2, 0.5});
    ASSERT_FALSE(flat.setSupport(1, kPinned));
    ASSERT_FALSE(flat.setSupport(2, kRoller));
    load(flat, 1, -20e3);
    const auto space = viga::solver::analyze(deep, {});
    const auto plane = viga::solver::analyze(flat, {});
    ASSERT_TRUE(space.spatial) << (space.errors.empty() ? "" : space.errors.front());
    ASSERT_TRUE(plane.results);
    const auto a = rc::design(deep, *space.spatial, {0, {1}, {}});
    const auto b = rc::design(flat, *plane.results, {0, {1}, {}});
    ASSERT_TRUE(a.ok()) << (a.errors.empty() ? a.failures.front() : a.errors.front());
    EXPECT_NEAR(a.steelMass, b.steelMass, 1e-6);
    EXPECT_NEAR(a.stirrupMass, b.stirrupMass, 1e-6);
    EXPECT_NEAR(a.momentRatio, b.momentRatio, 1e-6);
    // Os avisos de limite também coincidem.
    ASSERT_EQ(space.spatial->spans.size(), 1u);
    ASSERT_EQ(plane.results->spans.size(), 1u);
    EXPECT_NEAR(space.spatial->spans[0].deflection, plane.results->spans[0].deflection, 1e-6);
    EXPECT_NEAR(space.spatial->spans[0].limit, 6.0 / 250, 1e-12);
    ASSERT_FALSE(space.spatial->stressWarnings.empty());
    ASSERT_EQ(space.spatial->stressWarnings.size(), plane.results->stressWarnings.size());
    EXPECT_NEAR(space.spatial->stressWarnings[0].stress, plane.results->stressWarnings[0].stress, 1e3);
}

TEST(Detailing3d, LowerTorsionStiffnessIncreasesTheTwist) {
    const auto m = balcony();
    Options soft;
    soft.torsionStiffness = 0.15;
    const auto full = viga::solver::analyze(m, {});
    const auto reduced = viga::solver::analyze(m, soft);
    ASSERT_TRUE(full.spatial && reduced.spatial);
    EXPECT_GT(reduced.spatial->maxDisplacement, full.spatial->maxDisplacement);
    EXPECT_NE(reduced.spatial->notes.back().find("15%"), std::string::npos);
    viga::persistence::Project project;
    project.model = m;
    project.analysis = soft;
    EXPECT_EQ(viga::persistence::fromJson(viga::persistence::toJson(project)).analysis.torsionStiffness, 0.15);
}

TEST(Detailing, TeeBeamUsesTheFlangeAndCarriesItsConnection) {
    auto m = chain({{0, 0, 0}, {6, 0, 0}}, "t", {0.5, 0.6, 0.15, 0.1});
    ASSERT_FALSE(m.setSupport(1, kPinned));
    ASSERT_FALSE(m.setSupport(2, kRoller));
    load(m, 1, -30e3);
    const auto a = viga::solver::analyze(m, {});
    ASSERT_TRUE(a.results);
    int id = 0;
    ASSERT_FALSE(m.setDetail({0, {1}, {}}, &id));
    const auto d = rc::design(m, *a.results, m.details().at(id));
    ASSERT_TRUE(d.ok()) << (d.errors.empty() ? d.failures.front() : d.errors.front());
    EXPECT_DOUBLE_EQ(d.effectiveWidth, 0.6);  // bw + 2 × 0,1 × 6 m é mais que bf
    EXPECT_GT(d.flange.count, 0);
    EXPECT_GE(rc::barArea(d.flange.diameter) / d.flange.spacing, 1.5e-4 - 1e-12);
    EXPECT_EQ(std::count_if(d.bars.begin(), d.bars.end(), [](const auto& b) { return b.face == rc::Face::Flange; }),
              2);
    for (const auto& bar : d.bars) {
        EXPECT_GT(bar.across, 0);
        EXPECT_LT(bar.across, d.boxWidth());
    }
    for (const auto& s : d.stations) {
        EXPECT_GE(s.steelBottom, s.requiredBottom - 1e-9);
        EXPECT_LE(s.momentRatio(), 1 + 1e-6);
    }
    // O aço da mesa entra no quantitativo.
    const auto t = rc::takeoff(m, {{id, d}});
    EXPECT_NEAR(t.steelMass, d.steelMass + d.stirrupMass, 0.01);
}

TEST(Detailing, InvertedTeeContinuousBeamSpreadsTensionBarsWhenAsked) {
    auto m = chain({{0, 0, 0}, {6, 0, 0}, {12, 0, 0}}, "t_inverted", {0.5, 0.6, 0.15, 0.12});
    ASSERT_FALSE(m.setSupport(1, kPinned));
    ASSERT_FALSE(m.setSupport(2, kRoller));
    ASSERT_FALSE(m.setSupport(3, kRoller));
    load(m, 1, -25e3);
    Load q{2, LoadType::Distributed, -25e3};
    q.segments = {{2, 0, 6}};
    ASSERT_TRUE(m.insertLoad(q));
    const auto a = viga::solver::analyze(m, {});
    ASSERT_TRUE(a.results);
    rc::Params spread;
    spread.flangeBars = true;
    const auto d = rc::design(m, *a.results, {0, {1, 2}, spread});
    ASSERT_TRUE(d.ok()) << (d.errors.empty() ? d.failures.front() : d.errors.front());
    EXPECT_FALSE(d.flangeTop);
    EXPECT_LT(d.effectiveWidth, 0.6 + 1e-9);
    bool outside = false;
    for (const auto& bar : d.bars)
        if (bar.face == rc::Face::Bottom) outside = outside || bar.across < 0.225 || bar.across > 0.375;
    const auto compact = rc::design(m, *a.results, {0, {1, 2}, {}});
    ASSERT_TRUE(compact.ok());
    for (const auto& bar : compact.bars)
        if (bar.face == rc::Face::Bottom) {
            EXPECT_GT(bar.across, 0.225);
            EXPECT_LT(bar.across, 0.375);
        }
    EXPECT_TRUE(outside);
}

TEST(Detailing, CompressedAndSlenderBeamIsNeverApproved) {
    auto m = chain({{0, 0, 0}, {6, 0, 0}}, "rectangle", {0.2, 0.5});
    ASSERT_FALSE(m.setSupport(1, kPinned));
    ASSERT_FALSE(m.setSupport(2, kRoller));
    load(m, 1, -10e3);
    Load n{2, LoadType::PointForce, -400e3};
    n.node = 2;
    n.direction = LoadDirection::X;
    ASSERT_TRUE(m.insertLoad(n));
    const auto a = viga::solver::analyze(m, {});
    ASSERT_TRUE(a.results);
    const auto d = rc::design(m, *a.results, {0, {1}, {}});
    ASSERT_FALSE(d.ok());  // λ = 104 na largura
    EXPECT_NE(d.failures.back().find("força normal"), std::string::npos);
}

TEST(Detailing, BeamWithHighAxialForceIsDesignedInCombinedBending) {
    for (const double force : {300e3, -250e3}) {  // compressão e tração
        auto m = chain({{0, 0, 0}, {4, 0, 0}}, "rectangle", {0.25, 0.5});
        ASSERT_FALSE(m.setSupport(1, kPinned));
        ASSERT_FALSE(m.setSupport(2, kRoller));
        load(m, 1, -15e3);
        Load n{2, LoadType::PointForce, -force};
        n.node = 2;
        n.direction = LoadDirection::X;
        ASSERT_TRUE(m.insertLoad(n));
        const auto a = viga::solver::analyze(m, {});
        ASSERT_TRUE(a.results);
        const auto d = rc::design(m, *a.results, {0, {1}, {}});
        ASSERT_TRUE(d.ok()) << force << " " << (d.errors.empty() ? d.failures.front() : d.errors.front());
        const auto& middle = d.at(2);
        EXPECT_GE(middle.combined, 0);
        EXPECT_GT(middle.momentRatio(), 0.05);
        EXPECT_LE(d.momentRatio, 1 + 1e-6);
        if (force < 0) {
            // Tração: a armadura precisa levar também N/fyd.
            EXPECT_GE(middle.steelBottom + middle.steelTop, 250e3 * 1.4 / (500e6 / 1.15));
        }
    }
}
