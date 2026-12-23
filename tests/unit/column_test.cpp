#include "core/concrete/Column.h"
#include "core/concrete/Formulas.h"
#include "core/concrete/Section.h"
#include "core/concrete/Takeoff.h"
#include "core/solver/Solver.h"
#include "core/solver/Spatial.h"
#include "persistence/ProjectSerializer.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>

// Flexo-compressão e detalhamento de pilares (NBR 6118), conferidos com contas
// feitas à mão.
namespace {
using namespace viga;
using model::Load;
using model::LoadDirection;
using model::LoadType;
using model::StructuralModel;
using concrete::ColumnDesign;
using concrete::Params;

constexpr double fck = 25e6, fcdValue = fck / 1.4, sigma = 0.85 * fcdValue, fydValue = 500e6 / 1.15;
constexpr double pi = std::numbers::pi;
constexpr double b = 0.2, h = 0.4;

void near(double value, double expected, double tolerance = 1e-3) {
    EXPECT_NEAR(value, expected, std::abs(expected) * tolerance + 1e-9);
}

void material(StructuralModel& m) {
    model::Material concrete{0, "C25", 25e9, "GPa", 2e6, fck, 0, 0.2};
    EXPECT_FALSE(m.putMaterial(concrete));
}

void rectangle(StructuralModel& m, double width, double height) {
    model::Section section{0, "S", width * height, width * height * height * height / 12};
    section.shape = "rectangle";
    section.dimensions = {width, height};
    const auto refused = m.putSection(section);
    EXPECT_FALSE(refused) << *refused;
}

void load(StructuralModel& m, model::NodeId node, double value, LoadDirection direction) {
    Load l{0, LoadType::PointForce, value};
    l.direction = direction;
    const auto refused = m.addLoadOnNode(l, node);
    EXPECT_FALSE(refused) << *refused;
}

// Pilar biapoiado de L metros com carga vertical no topo (estrutura plana).
StructuralModel pinned(double force, double L = 3.0, double width = b, double height = h) {
    StructuralModel m;
    material(m);
    rectangle(m, width, height);
    EXPECT_FALSE(m.addNodeAt(0, 0, false));
    EXPECT_FALSE(m.addNodeAt(0, L, false));
    EXPECT_FALSE(m.addElement(1, 2));
    EXPECT_FALSE(m.assign({1}, 1, 1));
    EXPECT_FALSE(m.setSupport(1, model::Support{true, true, true}));
    EXPECT_FALSE(m.setSupport(2, model::Support{true, false, false}));
    load(m, 2, -force, LoadDirection::Y);
    return m;
}

ColumnDesign design(const StructuralModel& m, std::vector<model::ElementId> elements = {1}, Params params = {}) {
    const auto analysis = solver::analyze(m);
    EXPECT_TRUE(analysis.results) << (analysis.errors.empty() ? "" : analysis.errors.front());
    concrete::BeamDetail detail{0, std::move(elements), params, true};
    return concrete::designColumn(m, *analysis.results, detail);
}

std::string join(const std::vector<std::string>& texts) {
    std::string out;
    for (const auto& t : texts) out += t + " | ";
    return out;
}
}

TEST(Section, AxialLimitsAndCentredCompression) {
    const Params p{.fck = fck};
    auto s = concrete::rectangleSection(b, h);
    near(concrete::axialLimits(p, s)[0], sigma * b * h);
    s.bars = concrete::columnBars(b, h, 0.03, 0.005, 0.016, 2, 2);
    ASSERT_EQ(s.bars.size(), 4u);
    const double As = 4 * pi * 0.016 * 0.016 / 4;
    // Na compressão pura a deformação é 2‰: o CA-50 chega a 420 MPa.
    near(concrete::axialLimits(p, s)[0], sigma * (b * h - As) + As * 420e6);
    near(concrete::axialLimits(p, s)[1], -As * fydValue);
    const double half = concrete::axialLimits(p, s)[0] / 2;
    near(concrete::symmetricRatio(p, s, half, 0, 0), 0.5);
}

TEST(Section, ResultantAtAGivenNeutralAxisMatchesHandCalculation) {
    const Params p{.fck = fck};
    auto s = concrete::rectangleSection(0.2, 0.5);
    const double As = 4e-4;
    s.bars = {{0, 0.21, As}, {0, -0.21, As}};
    // x = 25 cm: bloco de 20 cm, as duas armaduras escoando.
    const auto r = concrete::resultant(p, s, 0, 0.25);
    near(r.n, sigma * (0.2 * 0.2 - As));
    near(r.mz, sigma * 0.2 * 0.2 * (0.25 - 0.1) + As * (fydValue - sigma) * 0.21 + As * fydValue * 0.21);
    EXPECT_NEAR(r.my, 0, 1e-6);
}

TEST(Section, PureBendingMatchesTheRectangularBlockFormula) {
    const Params p{.fck = fck};
    auto s = concrete::rectangleSection(0.2, 0.4);
    const double As = 6e-4, d = 0.36;
    s.bars = {{-0.05, -0.16, As / 2}, {0.05, -0.16, As / 2}};
    const double x = As * fydValue / (sigma * 0.2 * 0.8);
    const double M = As * fydValue * (d - 0.4 * x);
    near(concrete::capacityRatio(p, s, 0, M, 0), 1, 2e-3);
    near(concrete::capacityRatio(p, s, 0, M / 2, 0), 0.5, 2e-3);
    // Momento no sentido contrário: não há armadura tracionada.
    EXPECT_GT(concrete::capacityRatio(p, s, 0, -M / 2, 0), 1);
}

TEST(Section, ObliqueBendingIsSymmetricAndLosesToUniaxial) {
    const Params p{.fck = fck};
    auto s = concrete::rectangleSection(0.3, 0.3);
    s.bars = concrete::columnBars(0.3, 0.3, 0.03, 0.005, 0.016, 3, 3);
    const double N = 500e3, M = 50e3;
    const double uniaxial = concrete::symmetricRatio(p, s, N, M, 0);
    near(concrete::symmetricRatio(p, s, N, 0, M), uniaxial, 1e-6);
    near(concrete::capacityRatio(p, s, N, M, 0), uniaxial, 2e-3);
    const double diagonal = concrete::symmetricRatio(p, s, N, M / std::numbers::sqrt2, M / std::numbers::sqrt2);
    EXPECT_GT(diagonal, uniaxial);
    near(concrete::capacityRatio(p, s, N, M / std::numbers::sqrt2, M / std::numbers::sqrt2), diagonal, 5e-3);
    EXPECT_GT(concrete::symmetricRatio(p, s, 1e7, 0, 0), 1);  // nem a normal cabe
}

TEST(Column, SlenderColumnGetsMinimumAndSecondOrderMoments) {
    const auto d = design(pinned(500e3));
    ASSERT_TRUE(d.errors.empty()) << join(d.errors);
    EXPECT_TRUE(d.failures.empty()) << join(d.failures);
    ASSERT_EQ(d.lances.size(), 1u);
    const auto& l = d.lances.front();
    const double Nd = 700e3, L = 3.0;
    near(l.nBase, Nd);
    near(l.nMax, Nd);
    near(l.le, L);
    const auto& H = l.direction[0];
    const auto& B = l.direction[1];
    near(H.lambda, L * std::sqrt(12.0) / h);
    near(B.lambda, L * std::sqrt(12.0) / b);
    near(B.lambda1, 35);
    near(H.minimum, Nd * (0.015 + 0.03 * h));
    near(B.minimum, Nd * (0.015 + 0.03 * b));
    EXPECT_DOUBLE_EQ(H.second, 0);
    const double nu = Nd / (b * h * fcdValue);
    const double M2 = Nd * L * L / 10 * 0.005 / (b * std::max(nu + 0.5, 1.0));
    near(B.second, M2);
    // Meio do pilar: mínimo em H sozinho; mínimo em B somado à 2ª ordem.
    ASSERT_EQ(l.cases.size(), 6u);
    near(l.cases[4].mh, H.minimum);
    EXPECT_NEAR(l.cases[4].mb, 0, 1);
    near(l.cases[5].mb, B.minimum + M2);
    EXPECT_NEAR(l.cases[5].mh, 0, 1);
    for (const auto& c : l.cases) EXPECT_LE(c.ratio, 1.0 + 1e-6) << c.name;
    EXPECT_GE(l.steelArea, l.minimumArea - 1e-9);
    near(l.minimumArea, std::max(0.15 * Nd / fydValue, 0.004 * b * h));
    EXPECT_LE(l.phiStirrup, 0.00625);
    EXPECT_LE(l.spacing, std::min(b, 12 * l.phi) + 1e-9);
    EXPECT_DOUBLE_EQ(l.lap, 0);  // um só lance: sem traspasse
    EXPECT_GT(d.steelMass, 0);
    EXPECT_GT(d.stirrupMass, 0);
}

TEST(Column, AlphaBFollowsTheEndMoments) {
    // Engaste na base, apoio no topo e momento aplicado no topo: a base recebe
    // metade, com a face tracionada trocada (αb = 0,6 − 0,4·0,5).
    auto m = pinned(200e3);
    Load moment{0, LoadType::PointMoment, 40e3};
    ASSERT_FALSE(m.addLoadOnNode(moment, 2));
    const auto d = design(m);
    ASSERT_TRUE(d.errors.empty()) << join(d.errors);
    const auto& H = d.lances.front().direction[0];
    near(H.top, 1.4 * 40e3);
    near(H.base, 1.4 * 20e3);
    near(H.alphaB, 0.4);
}

TEST(Column, CantileverUsesTwiceTheLengthAndSpatialMomentsMapToTheRightSides) {
    StructuralModel m;
    material(m);
    rectangle(m, b, h);
    ASSERT_FALSE(m.addNodeAt(0, 0, false));
    ASSERT_FALSE(m.addNodeAt(0, 3, false));
    ASSERT_FALSE(m.addElement(1, 2));
    ASSERT_FALSE(m.assign({1}, 1, 1));
    ASSERT_FALSE(m.setSupport(1, model::kFixed3d));
    load(m, 2, -100e3, LoadDirection::Y);
    load(m, 2, 10e3, LoadDirection::X);  // no plano da altura h (eixo X global)
    load(m, 2, 2e3, LoadDirection::Depth);
    const auto analysis = solver::analyzeSpatial(m);
    ASSERT_TRUE(analysis.results) << join(analysis.errors);
    const concrete::BeamDetail detail{0, {1}, Params{}, true};
    const auto d = concrete::designColumn(m, *analysis.results, detail);
    ASSERT_TRUE(d.errors.empty()) << join(d.errors);
    const auto& l = d.lances.front();
    EXPECT_TRUE(l.cantilever);
    near(l.le, 6.0);
    near(l.direction[0].base, 1.4 * 30e3);
    near(l.direction[1].base, 1.4 * 6e3);
    near(l.direction[0].lambda, 6.0 * std::sqrt(12.0) / h);
    EXPECT_GT(l.direction[1].second, 0);
}

TEST(Column, EachStoreyGetsItsOwnReinforcementAndLaps) {
    StructuralModel m;
    material(m);
    rectangle(m, 0.3, 0.3);
    for (double z : {0.0, 3.0, 6.0}) ASSERT_FALSE(m.addNodeAt(0, z, false));
    ASSERT_FALSE(m.addNodeAt(4, 3, false));
    ASSERT_FALSE(m.addElement(1, 2));
    ASSERT_FALSE(m.addElement(3, 2));  // desenhado de cima para baixo
    ASSERT_FALSE(m.addElement(2, 4));  // viga no pavimento
    ASSERT_FALSE(m.assign({1, 2, 3}, 1, 1));
    ASSERT_FALSE(m.setSupport(1, model::Support{true, true, true}));
    ASSERT_FALSE(m.setSupport(3, model::Support{true, false, false}));
    ASSERT_FALSE(m.setSupport(4, model::Support{true, true, false}));
    load(m, 3, -900e3, LoadDirection::Y);
    const auto d = design(m, {2, 1});
    ASSERT_TRUE(d.errors.empty()) << join(d.errors);
    ASSERT_EQ(d.lances.size(), 2u);
    EXPECT_EQ(d.elements, (std::vector<model::ElementId>{1, 2}));
    near(d.lances[0].z1, 3);
    near(d.lances[1].z0, 3);
    EXPECT_GT(d.lances[0].lap, 0.19);
    EXPECT_DOUBLE_EQ(d.lances[1].lap, 0);
    EXPECT_EQ(d.lanceAt(4.5), &d.lances[1]);
    EXPECT_EQ(d.lanceOf(1), &d.lances[0]);
}

TEST(Column, RefusesWhatIsNotAColumnAndReportsWhatDoesNotPass) {
    auto m = pinned(500e3);
    ASSERT_FALSE(m.addNodeAt(3, 3, false));
    ASSERT_FALSE(m.addElement(2, 3));
    std::vector<model::ElementId> beam{2};
    EXPECT_NE(concrete::checkColumn(m, beam).find("vertica"), std::string::npos);

    // Carga muito além do que a seção aguenta, mesmo com 4% de aço.
    const auto crushed = design(pinned(2500e3));
    ASSERT_TRUE(crushed.errors.empty()) << join(crushed.errors);
    EXPECT_FALSE(crushed.failures.empty());
    EXPECT_GT(crushed.worst, 1);

    // Menos de 14 cm não é pilar.
    const auto thin = design(pinned(100e3, 3, 0.12, 0.4));
    EXPECT_FALSE(thin.errors.empty());

    // 15 cm passa, com esforços majorados.
    const auto narrow = design(pinned(100e3, 2.5, 0.15, 0.4));
    ASSERT_TRUE(narrow.errors.empty()) << join(narrow.errors);
    near(narrow.lances.front().gammaN, 1.2);
    near(narrow.lances.front().nMax, 1.4 * 1.2 * 100e3);
}

TEST(Column, OffersOneOptionPerDiameterAndRespectsTheChoice) {
    const auto automatic = design(pinned(800e3, 3, 0.2, 0.4));
    ASSERT_TRUE(automatic.errors.empty()) << join(automatic.errors);
    ASSERT_GE(automatic.options.size(), 4u);
    double lightest = 1e30;
    for (const auto& o : automatic.options) {
        if (o.feasible) lightest = std::min(lightest, o.mass);
        else EXPECT_FALSE(o.reason.empty());
    }
    near(automatic.steelMass + automatic.stirrupMass, lightest, 1e-9);
    // φ32 passa de 1/8 de 20 cm.
    EXPECT_FALSE(automatic.options.back().feasible);
    Params p;
    p.phiBottom = 0.016;
    const auto chosen = design(pinned(800e3, 3, 0.2, 0.4), {1}, p);
    near(chosen.lances.front().phi, 0.016, 1e-9);
}

TEST(Column, DetailIsSavedInTheProjectAndItsSteelEntersTheTakeoff) {
    auto m = pinned(500e3);
    concrete::BeamDetail detail{0, {1}, Params{}, true, 3, 4};
    detail.params.phiBottom = 0.0125;
    ASSERT_FALSE(m.setDetail(detail));
    viga::persistence::Project project;
    project.model = m;
    const auto reopened = viga::persistence::fromJson(viga::persistence::toJson(project));
    ASSERT_EQ(reopened.model.details().size(), 1u);
    const auto& saved = reopened.model.details().begin()->second;
    EXPECT_TRUE(saved.column);
    EXPECT_EQ(saved.barsB, 3);
    EXPECT_EQ(saved.barsH, 4);
    near(saved.params.phiBottom, 0.0125, 1e-9);

    const auto d = design(m, {1}, saved.params);
    const auto before = concrete::takeoff(m, {});
    EXPECT_EQ(before.pending.size(), 1u);
    EXPECT_EQ(before.columns, 0);
    const auto t = concrete::takeoff(m, {}, {{1, d}});
    ASSERT_EQ(t.counted.size(), 1u);
    near(t.steelMass, d.steelMass + d.stirrupMass, 1e-6);
}
