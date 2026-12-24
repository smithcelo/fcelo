#include "core/concrete/Column.h"
#include "core/concrete/Formulas.h"
#include "core/concrete/Section.h"
#include "core/concrete/Takeoff.h"
#include "core/solver/Solver.h"
#include "core/solver/Spatial.h"
#include "core/concrete/Schedule.h"
#include "core/foundations/FootingDesign.h"
#include "core/materials/Presets.h"
#include "persistence/ProjectSerializer.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <functional>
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
    // Meio do pilar: mínimo em H sozinho; mínimo em B somado à 2ª ordem; e a envoltória
    // mínima a 45° (11.3.3.4.3).
    ASSERT_EQ(l.cases.size(), 7u);
    EXPECT_EQ(l.cases[6].name, "mínimo");
    near(l.cases[6].mh, H.minimum / std::numbers::sqrt2);
    near(l.cases[6].mb, (B.minimum + M2) / std::numbers::sqrt2);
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

// ------------------------------------------------- circular, L, pilar-parede e regra do meio
namespace {
void shaped(StructuralModel& m, const std::string& shape, const std::vector<double>& dimensions) {
    model::Section section{0, "S", 0, 0};
    section.shape = shape;
    section.dimensions = dimensions;
    const auto refused = m.putSection(section);
    EXPECT_FALSE(refused) << *refused;
}

// Pilar rotulado nas pontas, em 3D, com normal e momentos de cálculo dados em cada ponta: h em
// torno da altura e b em torno da base da seção.
struct Ends {
    double n, hBase = 0, hTop = 0, bBase = 0, bTop = 0;
};
ColumnDesign ended(const std::string& shape, const std::vector<double>& dimensions, double strength, double L, const Ends& e,
                   double gammaN = 1, Params p = {}) {
    StructuralModel m;
    EXPECT_FALSE(m.putMaterial({0, "C", 25e9, "GPa", 2e6, strength, 0, 0.2}));
    shaped(m, shape, dimensions);
    EXPECT_FALSE(m.addNodeAt(0, 0, false));
    EXPECT_FALSE(m.addNodeAt(0, L, false));
    EXPECT_FALSE(m.addElement(1, 2));
    EXPECT_FALSE(m.assign({1}, 1, 1));
    model::Support base, top;
    base.ux = base.uy = base.ud = base.rv = true, base.rx = base.rz = false;
    top.ux = top.ud = true, top.uy = top.rx = top.rz = top.rv = false;
    EXPECT_FALSE(m.setSupport(1, base));
    EXPECT_FALSE(m.setSupport(2, top));
    load(m, 2, -e.n / gammaN, LoadDirection::Y);
    const auto moment = [&](int node, double value, model::MomentAxis axis) {
        if (value == 0) return;
        Load l{0, LoadType::PointMoment, value / gammaN};
        l.axis = axis;
        EXPECT_FALSE(m.addLoadOnNode(l, node));
    };
    moment(1, e.hBase, model::MomentAxis::Front), moment(2, -e.hTop, model::MomentAxis::Front);
    moment(1, e.bBase, model::MomentAxis::X), moment(2, -e.bTop, model::MomentAxis::X);
    const auto analysis = solver::analyzeSpatial(m);
    EXPECT_TRUE(analysis.results) << join(analysis.errors);
    p.fck = strength, p.gammaF = 1;
    return concrete::designColumn(m, *analysis.results, {0, {1}, p, true});
}

const concrete::ColumnCase* find(const concrete::Lance& l, const std::string& name, const std::function<bool(const concrete::ColumnCase&)>& test) {
    for (const auto& c : l.cases)
        if (c.name == name && test(c)) return &c;
    return nullptr;
}

double ringSteel(double diameter, double inset, double strength, double n, double moment) {
    Params p;
    p.fck = strength;
    double low = 0, high = 100e-4;
    for (int i = 0; i < 50; ++i) {
        const double area = (low + high) / 2;
        auto s = concrete::circleSection(diameter);
        for (int k = 0; k < 12; ++k) {
            const double a = 2 * pi * k / 12;
            s.bars.push_back({(diameter / 2 - inset) * std::sin(a), (diameter / 2 - inset) * std::cos(a), area / 12});
        }
        (concrete::roundRatio(p, s, n, moment) > 1 ? low : high) = area;
    }
    return high * 1e4;
}
}

TEST(Section, CircularSteelMatchesPublishedExamples) {
    // Fernandes et al. (UFU), CA-50. D 50, C25, 840 kN e 210 kN·m: as fontes comparadas lá dão de
    // 13,55 a 14,52 cm². D 40, C20, 900 kN e 100 kN·m: de 11,06 a 13,21 cm².
    near(ringSteel(0.50, 0.025, 25e6, 840e3, 210e3), 13.55, 0.01);
    near(ringSteel(0.40, 0.030, 20e6, 900e3, 100e3), 11.06, 0.01);
    // Compressão centrada: área exata do círculo.
    near(concrete::axialLimits(Params{.fck = fck}, concrete::circleSection(0.4))[0], sigma * pi * 0.04);
}

TEST(Section, InclinedNeutralAxisMatchesAnIndependentGrid) {
    const Params p{.fck = fck};
    // L 60×50×20 em todas as direções e quadrado 30×30 na diagonal, somados em células de 1 mm com a
    // parábola-retângulo, no domínio 3 e com a linha neutra fora da seção.
    for (const bool angled : {true, false}) {
        const double B = angled ? 0.6 : 0.3, Ht = angled ? 0.5 : 0.3, t = angled ? 0.2 : 0.3;
        auto s = angled ? concrete::angleSection(B, Ht, t) : concrete::rectangleSection(B, Ht);
        const double z0 = s.outline[0][0], y0 = s.outline[0][1], As = 5e-4;
        s.bars = {{z0 + 0.05, y0 + 0.05, As}, {z0 + 0.05, y0 + Ht - 0.05, As}, {z0 + B - 0.05, y0 + 0.05, As}};
        for (const double angle : angled ? std::vector<double>{0.0, 0.7, pi / 2, 2.4, pi, 4.0, 5.5} : std::vector<double>{0.4, pi / 4, 2.0})
            for (const double x : {0.22, 1.1}) {
                const double nz = std::sin(angle), ny = std::cos(angle);
                double top = -1e9, bottom = 1e9, n = 0, mz = 0, my = 0, deepest = 0;
                for (const auto& q : s.outline) top = std::max(top, nz * q[0] + ny * q[1]), bottom = std::min(bottom, nz * q[0] + ny * q[1]);
                const double height = top - bottom;
                for (const auto& bar : s.bars) deepest = std::max(deepest, top - (nz * bar.z + ny * bar.y));
                const auto strain = [&](double from) {
                    if (x > height) return 0.002 * (x - from) / (x - 3.0 / 7 * height);
                    return x <= 0.0035 / 0.0135 * deepest ? 0.010 * (x - from) / (deepest - x) : 0.0035 * (x - from) / x;
                };
                const auto stress = [&](double e) {
                    if (e <= 0) return 0.0;
                    return e >= 0.002 ? sigma : sigma * (1 - std::pow(1 - e / 0.002, 2));
                };
                constexpr double cell = 0.001;
                for (double z = cell / 2; z < B; z += cell)
                    for (double y = cell / 2; y < Ht; y += cell) {
                        if (z > t && y > t) continue;
                        const double gz = z0 + z, gy = y0 + y, force = stress(strain(top - (nz * gz + ny * gy))) * cell * cell;
                        n += force, mz += force * gy, my += force * gz;
                    }
                for (const auto& bar : s.bars) {
                    const double e = strain(top - (nz * bar.z + ny * bar.y));
                    const double force = As * (std::clamp(210e9 * e, -fydValue, fydValue) - stress(e));
                    n += force, mz += force * bar.y, my += force * bar.z;
                }
                const auto r = concrete::resultant(p, s, angle, x);
                EXPECT_NEAR(r.n, n, 0.005 * std::abs(n) + 3e3) << angled << ' ' << angle << ' ' << x;
                EXPECT_NEAR(r.mz, mz, 0.01 * std::hypot(mz, my) + 500) << angled << ' ' << angle << ' ' << x;
                EXPECT_NEAR(r.my, my, 0.01 * std::hypot(mz, my) + 500) << angled << ' ' << angle << ' ' << x;
            }
    }
}

TEST(Column, MiddleSectionFollowsPublishedExamples) {
    // Bastos (UNESP), pilares de borda e de canto pela curvatura aproximada. Borda, 15×40, C30,
    // 840 kN, 35 e 20 kN·m: no meio, 0,6·35 + 0,4·20 = 29,0 e mais 19,07 de 2ª ordem.
    const auto edge = ended("rectangle", {0.15, 0.40}, 30e6, 2.8, {840e3, 0, 0, 35e3, 20e3}, 1.2);
    ASSERT_TRUE(edge.errors.empty()) << join(edge.errors);
    const auto& E = edge.lances.front();
    near(E.direction[1].alphaB * E.direction[1].base, 29.0e3, 2e-3);
    near(E.direction[1].second, 19.07e3, 5e-3);
    near(E.direction[0].minimum, 22.68e3, 2e-3);
    ASSERT_TRUE(find(E, "meio", [](const auto& c) { return std::abs(c.mb - 48.07e3) < 300; }));
    // O momento da ponta (35) não volta a aparecer inteiro no meio de quem não tem 2ª ordem.
    // Canto, 18×50, C25, 1250 kN, 30 kN·m trocando de lado: mínimo 25,50 mais 33,25.
    const auto corner = ended("rectangle", {0.18, 0.50}, 25e6, 3.5, {1250e3, 0, 0, 30e3, -30e3}, 1.05);
    const auto& C = corner.lances.front();
    near(C.direction[1].lambda, 67.3, 2e-3);
    near(C.direction[1].second, 33.25e3, 5e-3);
    ASSERT_TRUE(find(C, "meio", [](const auto& c) { return std::abs(c.mb - 58.75e3) < 300; }));
    near(C.direction[0].minimum, 37.5e3);
    Params thin;
    thin.cover = 0.025;
    // Canto, 15×30, C30, 588 kN, 35 e 11,05 kN·m: 14,11 numa direção e 27,35 na outra.
    const auto third = ended("rectangle", {0.15, 0.30}, 30e6, 3.0, {588e3, 35e3, -35e3, 11.05e3, -11.05e3}, 1.2, thin);
    const auto& T = third.lances.front();
    ASSERT_TRUE(find(T, "meio", [](const auto& c) { return std::abs(c.mb - 27.35e3) < 300 && std::abs(c.mh - 14.0e3) < 300; }));
    // Na ponta, o momento inteiro.
    ASSERT_TRUE(find(T, "base", [](const auto& c) { return std::abs(c.mh - 35e3) < 100; }));
    for (const auto& c : T.cases)
        if (c.name == "meio") EXPECT_LT(c.mh, 30e3);
    EXPECT_TRUE(third.ok()) << join(third.failures);
}

TEST(Column, MinimumEnvelopeGovernsACentredSquare) {
    const auto d = design(pinned(900e3, 3, 0.25, 0.25));
    ASSERT_TRUE(d.errors.empty()) << join(d.errors);
    const auto& l = d.lances.front();
    double axis = 0, inclined = 0;
    for (const auto& c : l.cases) (c.name == "mínimo" ? inclined : axis) = std::max(c.name == "mínimo" ? inclined : axis, c.ratio);
    EXPECT_GT(inclined, axis) << "o quadrado é mais fraco na diagonal";
    near(l.worst, inclined, 1e-9);
}

TEST(Column, CircularDependsOnlyOnTheResultant) {
    const auto straight = ended("circle", {0.40}, 25e6, 4.0, {1000e3, 50e3, -20e3});
    const auto turned = ended("circle", {0.40}, 25e6, 4.0, {1000e3, 30e3, -12e3, 40e3, -16e3});
    ASSERT_TRUE(straight.ok()) << join(straight.errors) << join(straight.failures);
    const auto &a = straight.lances.front(), &c = turned.lances.front();
    EXPECT_EQ(concrete::sizeText(a), "D 40");
    near(a.area, pi * 0.04);
    near(a.direction[0].lambda, 4 * 4.0 / 0.4);  // le / (D/4)
    near(a.direction[0].base, 50e3);
    near(a.direction[0].alphaB, 0.44);
    near(c.direction[0].base, 50e3), near(c.direction[0].top, 20e3), near(c.direction[0].alphaB, 0.44);
    near(c.worst, a.worst, 1e-6);
    EXPECT_GE(a.bars(), 6);
    const auto bars = concrete::barsOf(a, straight.cover);
    ASSERT_EQ(static_cast<int>(bars.size()), a.bars());
    for (const auto& bar : bars) near(std::hypot(bar.z, bar.y), 0.2 - straight.cover - a.phiStirrup - a.phi / 2);
    ASSERT_EQ(a.loops.size(), 1u);
    near(a.loops[0].length, pi * (0.4 - 2 * straight.cover) + 2 * std::max(10 * a.phiStirrup, 0.07));
    EXPECT_EQ(a.crossties, 0);
    // Menos de 14 cm não é pilar; 20 cm tem menos de 360 cm².
    EXPECT_FALSE(ended("circle", {0.12}, 25e6, 2.0, {50e3}).errors.empty());
    EXPECT_FALSE(ended("circle", {0.20}, 25e6, 2.0, {50e3}).failures.empty());
}

TEST(Column, AngleKeepsTheSenseOfTheMoments) {
    // Balanço em L 60×60×20 empurrado no topo para +X: comprime o lado +X, que é o −y da seção
    // (y local aponta para −X). Empurrado em +Y, comprime o −z.
    StructuralModel m;
    material(m);
    shaped(m, "l", {0.6, 0.6, 0.2});
    ASSERT_FALSE(m.addNodeAt(0, 0, false));
    ASSERT_FALSE(m.addNodeAt(0, 3, false));
    ASSERT_FALSE(m.addElement(1, 2));
    ASSERT_FALSE(m.assign({1}, 1, 1));
    ASSERT_FALSE(m.setSupport(1, model::kFixed3d));
    const auto run = [&](double x, double y) {
        auto own = m;
        load(own, 2, -300e3, LoadDirection::Y);
        load(own, 2, x, LoadDirection::X);
        load(own, 2, y, LoadDirection::Depth);
        const auto analysis = solver::analyzeSpatial(own);
        EXPECT_TRUE(analysis.results) << join(analysis.errors);
        return concrete::designColumn(own, *analysis.results, {0, {1}, Params{}, true});
    };
    const auto one = run(40e3, 40e3), other = run(-40e3, -40e3);
    ASSERT_TRUE(one.errors.empty()) << join(one.errors);
    const auto& l = one.lances.front();
    const double M = 1.4 * 120e3;
    EXPECT_TRUE(find(l, "base", [&](const auto& c) { return std::abs(c.mh + M) < 10 && std::abs(c.mb + M) < 10; }));
    // Comprimir o canto das abas não é o mesmo que comprimir as pontas.
    Params fixed;
    const auto section = concrete::sectionOf(l, one.cover);
    const double corner = concrete::capacityRatio(fixed, section, 1500e3, -M, -M), tips = concrete::capacityRatio(fixed, section, 1500e3, M, M);
    EXPECT_GT(std::abs(corner / tips - 1), 0.05) << corner << ' ' << tips;
    EXPECT_NE(l.worst, other.lances.front().worst);
    // Esbeltez pela menor inércia: Iyy − |Iyz| nas abas iguais.
    const double c = 0.22, I = 0.2 * 0.36 * 0.6 / 3 - 0.2 * c * c + 0.4 * 0.008 / 3, product = 0.12 * (0.1 - c) * (0.3 - c) + 0.08 * (0.4 - c) * (0.1 - c);
    near(l.direction[0].lambda, 6.0 / std::sqrt((I - std::abs(product)) / 0.2), 1e-6);
    // Armadura dentro do concreto, com o cobrimento, e um estribo por aba.
    const auto bars = concrete::barsOf(l, one.cover);
    ASSERT_EQ(static_cast<int>(bars.size()), l.bars());
    const double edge = one.cover + l.phiStirrup + l.phi / 2, z0 = section.outline[0][0], y0 = section.outline[0][1];
    double sumZ = 0;
    for (const auto& bar : bars) {
        const double z = bar.z - z0, y = bar.y - y0;
        EXPECT_GE(std::min(z, y), edge - 1e-9);
        EXPECT_LE(std::min(z, y), 0.2 - edge + 1e-9);
        EXPECT_LE(std::max(z, y), 0.6 - edge + 1e-9);
        sumZ += bar.area;
    }
    near(sumZ, l.steelArea);
    ASSERT_EQ(l.loops.size(), 2u);
    near(l.loops[0].a, 0.2 - 2 * one.cover), near(l.loops[0].b, 0.6 - 2 * one.cover);
    near(l.loops[1].a, 0.6 - 2 * one.cover), near(l.loops[1].b, 0.2 - 2 * one.cover);
    EXPECT_EQ(static_cast<int>(concrete::tiesOf(l, one.cover).size()), l.crossties);

    // Aba comprida demais: parede composta, fora do escopo.
    EXPECT_FALSE(ended("l", {1.2, 1.2, 0.2}, 25e6, 3, {500e3}).failures.empty());
}

TEST(Column, PlaneAndSpatialAgreeOnTheSenseOfTheAngle) {
    StructuralModel m;
    material(m);
    shaped(m, "l", {0.6, 0.5, 0.2});
    ASSERT_FALSE(m.addNodeAt(0, 0, false));
    ASSERT_FALSE(m.addNodeAt(0, 3, false));
    ASSERT_FALSE(m.addElement(1, 2));
    ASSERT_FALSE(m.assign({1}, 1, 1));
    ASSERT_FALSE(m.setSupport(1, model::kFixed3d));
    load(m, 2, -300e3, LoadDirection::Y);
    load(m, 2, 30e3, LoadDirection::X);
    const auto spatial = solver::analyzeSpatial(m);
    ASSERT_TRUE(spatial.results);
    const auto three = concrete::designColumn(m, *spatial.results, {0, {1}, Params{}, true});
    ASSERT_FALSE(m.setSupport(1, model::Support{true, true, true}));
    const auto two = design(m);
    ASSERT_EQ(two.lances.front().cases.size(), three.lances.front().cases.size());
    for (std::size_t i = 0; i < two.lances.front().cases.size(); ++i)
        EXPECT_NEAR(two.lances.front().cases[i].mh, three.lances.front().cases[i].mh, 5) << i;
}

TEST(Column, WallStripsMatchAPublishedExample) {
    // Monografia da UFRN: parede 25×180, le 3 m, C30, 4075 kN, 1714,52/2520,19 e 12,52/21,23 kN·m.
    // Três faixas de 60 cm: 4158,54 e 2291,74 kN, momentos mínimos 93,57 e 51,56 kN·m, λ 41,57.
    Params p;
    p.cover = 0.03;
    const auto d = ended("rectangle", {0.25, 1.80}, 30e6, 3.0, {4075e3, 1714.52e3, 2520.19e3, 12.52e3, 21.23e3}, 1, p);
    ASSERT_TRUE(d.errors.empty()) << join(d.errors);
    const auto& l = d.lances.front();
    EXPECT_TRUE(l.wall);
    EXPECT_EQ(l.strips, 3);
    near(l.direction[1].lambda, 41.57);
    const auto force = [&](double n) { return find(l, "faixa", [&](const auto& c) { return std::abs(c.n - n) < 500; }); };
    const auto *outer = force(4158.54e3), *inner = force(2291.74e3);
    ASSERT_TRUE(outer && inner);
    near(outer->strip, 0.60);
    // Momentos abaixo do mínimo: αb = 1, λ1 = 35 e entra a 2ª ordem da faixa.
    const double nu = 4158.54e3 / (0.25 * 0.6 * 30e6 / 1.4);
    near(outer->mb, 93.57e3 + 4158.54e3 * 0.9 * 0.005 / (0.25 * (nu + 0.5)), 2e-3);
    EXPECT_GT(inner->mb, 51.56e3);
    // Baixa e larga: λi < 35 dispensa as faixas.
    EXPECT_EQ(ended("rectangle", {0.25, 1.80}, 30e6, 2.4, {4075e3}, 1, p).lances.front().strips, 0);
}

TEST(Column, WallHasItsOwnTransverseSteelAndSpacing) {
    const auto d = design(pinned(2500e3, 2.8, 0.20, 1.50));
    ASSERT_TRUE(d.ok()) << join(d.errors) << join(d.failures);
    const auto& l = d.lances.front();
    EXPECT_TRUE(l.wall);
    const double A = pi * l.phi * l.phi / 4, At = pi * l.phiStirrup * l.phiStirrup / 4;
    // Por metro de face, 25% do longitudinal.
    EXPECT_GE(At / l.spacing, 0.25 * l.barsH * A / 1.50 * (1 - 1e-6));
    EXPECT_LE((1.50 - 2 * d.cover - 2 * l.phiStirrup - l.phi) / (l.barsH - 1), 0.40 + 1e-9);
    EXPECT_EQ(static_cast<int>(concrete::tiesOf(l, d.cover).size()), l.crossties);
    EXPECT_GT(l.crossties, 0);
    // A faixa de aço uniforme soma o aço das faces grandes.
    const auto strip = concrete::sectionOf(l, d.cover, 0.5);
    double area = 0;
    for (const auto& bar : strip.bars) area += bar.area;
    near(area, 2 * l.barsH * A / 3);
}

TEST(Column, NewShapesEnterTheScheduleTheFileAndTheFooting) {
    StructuralModel m;
    material(m);
    shaped(m, "circle", {0.40});
    ASSERT_FALSE(m.addNodeAt(0, 0, false));
    ASSERT_FALSE(m.addNodeAt(0, 3, false));
    ASSERT_FALSE(m.addElement(1, 2));
    ASSERT_FALSE(m.assign({1}, 1, 1));
    ASSERT_FALSE(m.setSupport(1, model::Support{true, true, true}));
    ASSERT_FALSE(m.setSupport(2, model::Support{true, false, false}));
    load(m, 2, -600e3, LoadDirection::Y);
    concrete::BeamDetail detail{0, {1}, Params{}, true, 14, 0};
    ASSERT_FALSE(m.setDetail(detail));
    const auto d = concrete::designColumn(m, *solver::analyze(m).results, m.details().at(1));
    ASSERT_TRUE(d.ok()) << join(d.errors) << join(d.failures);
    EXPECT_EQ(d.lances.front().bars(), 14);
    const auto pieces = concrete::schedule(m, {}, {{1, d}}, {}, {});
    double mass = 0;
    for (const auto& piece : pieces) mass += piece.mass();
    near(mass, d.steelMass + d.stirrupMass, 1e-6);
    ASSERT_EQ(pieces.size(), 2u);
    near(pieces[1].side0, 0.4 - 2 * d.cover);
    EXPECT_EQ(pieces[1].side1, 0);
    // Mais de 12 barras fixadas: formato que as versões antigas recusam em vez de abrir errado.
    viga::persistence::Project project;
    project.model = m;
    const auto text = viga::persistence::toJson(project);
    EXPECT_NE(text.find("\"11."), std::string::npos);
    EXPECT_EQ(viga::persistence::fromJson(text).model.details().begin()->second.barsB, 14);
    // Sapata: o quadrado de mesma área.
    model::Footing f;
    f.node = 1, f.material = 1, f.a = f.b = 1.8, f.h = 0.5, f.depth = 1.0, f.soil = 300e3;
    const auto analysis = solver::analyze(m);
    ASSERT_TRUE(analysis.results);
    const auto footing = foundations::designFooting(m, f, {});
    near(footing.ap * footing.bp, pi * 0.04);

    // Número de barras de outra seção: explica e pede para voltar ao automático.
    detail.barsB = 4;
    const auto wrong = concrete::designColumn(m, *analysis.results, detail);
    EXPECT_NE(join(wrong.failures).find("Automático"), std::string::npos);
}
