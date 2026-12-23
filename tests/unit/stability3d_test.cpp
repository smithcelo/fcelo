#include "core/solver/Solver.h"
#include "core/solver/Spatial.h"

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>

// Flambagem, segunda ordem, γz, não linearidade física e vibração em 3D,
// conferidos com soluções fechadas.
namespace {
using namespace viga;
using model::Load;
using model::LoadDirection;
using model::LoadType;
using model::StructuralModel;
using solver::AnalysisType;
using solver::Effort;

constexpr double E = 25e9, b = 0.2, h = 0.4, L = 4.0, gravity = 9.80665;
constexpr double strong = b * h * h * h / 12, weak = h * b * b * b / 12, area = b * h;
constexpr double pi = std::numbers::pi;

// Pilar engastado na base (nó 1) e livre no topo (nó 2).
StructuralModel column(double unitWeight = 25e3) {
    StructuralModel m;
    model::Material concrete{0, "C30", E, "GPa", 2e6, 30e6, unitWeight, 0.2};
    EXPECT_FALSE(m.putMaterial(concrete));
    model::Section section{0, "20x40", area, strong};
    section.shape = "rectangle";
    section.dimensions = {b, h};
    const auto refused = m.putSection(section);
    EXPECT_FALSE(refused) << *refused;
    EXPECT_FALSE(m.addNodeAt(0, 0, false));
    EXPECT_FALSE(m.addNodeAt(0, L, false));
    EXPECT_FALSE(m.addElement(1, 2));
    EXPECT_FALSE(m.assign({1}, 1, 1));
    EXPECT_FALSE(m.setSupport(1, model::kFixed3d));
    return m;
}

void top(StructuralModel& m, double value, LoadDirection direction) {
    Load load{0, LoadType::PointForce, value};
    load.direction = direction;
    const auto error = m.addLoadOnNode(load, 2);
    EXPECT_FALSE(error) << *error;
}

void near(double value, double expected, double tolerance = 1e-3) {
    EXPECT_NEAR(value, expected, std::abs(expected) * tolerance + 1e-12);
}

solver::SpatialSettings settings(AnalysisType type) {
    solver::SpatialSettings s;
    s.type = type;
    return s;
}

double largest(const solver::Results3d& r, Effort effort) {
    double out = 0;
    for (const auto& p : r.pieces)
        for (int i = 0; i <= 8; ++i) out = std::max(out, std::abs(p.at(effort, p.s0 + (p.s1 - p.s0) * i / 8)));
    return out;
}
}

TEST(Stability3d, CantileverColumnBucklesAtEulerLoadInBothDirections) {
    auto m = column();
    const double P = 100e3;
    top(m, -P, LoadDirection::Y);
    const auto analysis = solver::analyzeSpatial(m, settings(AnalysisType::Buckling));
    ASSERT_TRUE(analysis.results) << (analysis.errors.empty() ? "" : analysis.errors.front());
    const auto& r = *analysis.results;
    ASSERT_GE(r.modes.size(), 2u);
    near(r.modes[0].factor, pi * pi * E * weak / (4 * L * L) / P);
    near(r.modes[1].factor, pi * pi * E * strong / (4 * L * L) / P);
    ASSERT_EQ(r.compressed.size(), 1u);
    near(r.compressed.front().axial, P);
    near(r.compressed.front().critical, pi * pi * E * weak / (4 * L * L));
    near(r.compressed.front().effectiveLength, 2 * L);
    EXPECT_FALSE(analysis.overload);
}

TEST(Stability3d, LoadAboveCriticalIsFlaggedEvenInLinearAnalysis) {
    auto m = column();
    const double critical = pi * pi * E * weak / (4 * L * L);
    top(m, -1.2 * critical, LoadDirection::Y);
    const auto analysis = solver::analyzeSpatial(m, settings(AnalysisType::Linear));
    ASSERT_TRUE(analysis.results);
    ASSERT_TRUE(analysis.overload);
    near(analysis.overload->factor, 1 / 1.2);
    ASSERT_EQ(analysis.overload->bars.size(), 1u);
    near(analysis.overload->bars.front().critical, critical);
    // E a segunda ordem não tem equilíbrio estável.
    const auto second = solver::analyzeSpatial(m, settings(AnalysisType::PDelta));
    EXPECT_FALSE(second.results);
    ASSERT_FALSE(second.errors.empty());
    EXPECT_NE(second.errors.front().find("segunda ordem"), std::string::npos);
}

TEST(Stability3d, BucklingNeedsSomeCompression) {
    auto m = column(0);
    top(m, 10e3, LoadDirection::X);
    const auto analysis = solver::analyzeSpatial(m, settings(AnalysisType::Buckling));
    EXPECT_FALSE(analysis.results);
    ASSERT_FALSE(analysis.errors.empty());
    EXPECT_NE(analysis.errors.front().find("comprimida"), std::string::npos);
}

TEST(Stability3d, BeamColumnSecondOrderMatchesClosedForm) {
    const double P = 200e3, H = 10e3;
    for (const auto direction : {LoadDirection::X, LoadDirection::Depth}) {
        const double inertia = direction == LoadDirection::X ? strong : weak;
        auto m = column();
        top(m, -P, LoadDirection::Y);
        top(m, H, direction);
        const auto analysis = solver::analyzeSpatial(m, settings(AnalysisType::PDelta));
        ASSERT_TRUE(analysis.results) << (analysis.errors.empty() ? "" : analysis.errors.front());
        const auto& r = *analysis.results;
        const double k = std::sqrt(P / (E * inertia));
        const double moment = H * std::tan(k * L) / k;
        const double sway = H * (std::tan(k * L) - k * L) / (P * k);
        near(std::max(largest(r, Effort::MomentZ), largest(r, Effort::MomentY)), moment);
        const int axis = direction == LoadDirection::X ? 0 : 1;
        ASSERT_EQ(r.displacements.size(), 2u);
        near(std::abs(r.displacements.back().value[axis]), sway);
        ASSERT_TRUE(r.firstOrder);
        near(r.firstOrder->moment, H * L);
        near(r.firstOrder->sway, H * L * L * L / (3 * E * inertia));
        // Reação de momento igual ao momento de segunda ordem.
        double reaction = 0;
        for (int i = 3; i < 6; ++i) reaction = std::max(reaction, std::abs(r.reactions.front().value[i]));
        near(reaction, moment);
    }
}

TEST(Stability3d, OutOfPlumbActsLikeAHorizontalForce) {
    auto m = column(0);
    const double P = 300e3, theta = 1.0 / 200;
    top(m, -P, LoadDirection::Y);
    auto s = settings(AnalysisType::PDelta);
    s.plumb = theta;
    for (int axis : {0, 1}) {
        s.plumbAxis = axis;
        const auto analysis = solver::analyzeSpatial(m, s);
        ASSERT_TRUE(analysis.results) << (analysis.errors.empty() ? "" : analysis.errors.front());
        const double k = std::sqrt(P / (E * (axis == 0 ? strong : weak)));
        const auto& r = *analysis.results;
        near(std::max(largest(r, Effort::MomentZ), largest(r, Effort::MomentY)), P * theta * std::tan(k * L) / k,
             5e-3);
    }
}

TEST(Stability3d, GammaZUsesTheReducedStiffnessOfTheColumn) {
    auto m = column(0);
    const double P = 200e3, H = 10e3, gammaF = 1.4;
    top(m, -P, LoadDirection::Y);
    top(m, H, LoadDirection::X);
    const auto analysis = solver::analyzeSpatial(m);
    ASSERT_TRUE(analysis.results);
    const auto& gamma = analysis.results->gammaZ;
    ASSERT_TRUE(gamma[0]);
    EXPECT_FALSE(gamma[1]);
    const double ei = 0.8 * E * strong;
    near(gamma[0]->moment, gammaF * H * L);
    near(gamma[0]->value, 1 / (1 - gammaF * P * L * L / (3 * ei)));

    // O cálculo 2D informa o mesmo valor.
    const auto plane = solver::analyze(m);
    ASSERT_TRUE(plane.results);
    ASSERT_TRUE(plane.results->gammaZ[0]);
    near(plane.results->gammaZ[0]->value, gamma[0]->value);
}

TEST(Stability3d, PhysicalNonlinearityReducesColumnStiffness) {
    auto m = column(0);
    const double H = 10e3;
    top(m, H, LoadDirection::X);
    auto s = settings(AnalysisType::Linear);
    s.physicalNonlinearity = true;
    const auto analysis = solver::analyzeSpatial(m, s);
    ASSERT_TRUE(analysis.results);
    near(analysis.results->displacements.back().value[0], H * L * L * L / (3 * 0.8 * E * strong));
    solver::Options options;
    options.physicalNonlinearity = true;
    const auto plane = solver::analyze(m, options);
    ASSERT_TRUE(plane.results);
    near(std::abs(plane.results->displacements.back().u), H * L * L * L / (3 * 0.8 * E * strong));
}

TEST(Vibration, CantileverFrequenciesMatchBeamTheory) {
    const auto m = column();
    solver::VibrationSettings s;
    s.modes = 3;
    const auto v = solver::vibrate(m, s);
    ASSERT_TRUE(v.errors.empty()) << v.errors.front();
    ASSERT_EQ(v.modes.size(), 3u);
    const double perMetre = 25e3 * area / gravity;
    const auto frequency = [&](double beta, double inertia) {
        return beta * beta / (2 * pi * L * L) * std::sqrt(E * inertia / perMetre);
    };
    near(v.totalMass, perMetre * L);
    near(v.modes[0].frequency, frequency(1.875104, weak));
    near(v.modes[1].frequency, frequency(1.875104, strong));
    // Primeiro modo em Y (menor inércia) com cerca de 61% da massa.
    near(v.modes[0].massShare[1], 0.613, 0.02);
    near(v.modes[1].massShare[0], 0.613, 0.02);
}

TEST(Vibration, TipMassFromVerticalLoadLowersTheFrequency) {
    auto m = column();
    const double P = 100e3;
    top(m, -P, LoadDirection::Y);
    const auto v = solver::vibrate(m, {});
    ASSERT_TRUE(v.errors.empty());
    const double mass = P / gravity, own = 25e3 * area / gravity * L;
    const double expected = std::sqrt(3 * E * weak / (L * L * L * (mass + 33.0 / 140 * own))) / (2 * pi);
    near(v.modes.front().frequency, expected, 5e-3);
    near(v.totalMass, mass + own);
}
