// Peso próprio e detalhamento de vigas de concreto armado (NBR 6118:2023).
// Os valores de referência foram calculados à mão, com as fórmulas da norma.
#include "core/concrete/Design.h"
#include "core/concrete/Formulas.h"
#include "core/solver/Solver.h"
#include "persistence/ProjectSerializer.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>

using namespace viga::model;
namespace rc = viga::concrete;
using viga::solver::Options;
using viga::solver::Results;

namespace {
// Barra contínua sobre o eixo X com nós nas posições dadas; concreto do exemplo
// (25 kN/m³) e seção b x h.
StructuralModel beam(std::vector<double> x, double b = 0.2, double h = 0.5) {
    StructuralModel m;
    m.addExampleLibrary();
    int section = 0;
    EXPECT_FALSE(m.putSection({0, "Viga", 0, 0, "cm2", "cm4", "rectangle", {b, h}, "cm"}, &section));
    for (double at : x) EXPECT_FALSE(m.addNode(at, false));
    for (std::size_t i = 1; i < x.size(); ++i) {
        ElementId id = 0;
        EXPECT_FALSE(m.addElement(static_cast<int>(i), static_cast<int>(i + 1), &id));
        m.assign({id}, 2, section);
    }
    return m;
}
void uniform(StructuralModel& m, double from, double to, double value) {
    EXPECT_FALSE(m.addLoad(LoadType::Distributed, from, to, -value));
}
Results solve(const StructuralModel& m, Options options = {}) {
    const auto a = viga::solver::analyze(m, options);
    EXPECT_TRUE(a.results) << (a.errors.empty() ? "" : a.errors.front());
    return a.results.value_or(Results{});
}
rc::Design detail(StructuralModel& m, rc::Params params = {}) {
    std::vector<int> elements;
    for (const auto& [id, e] : m.elements()) elements.push_back(id);
    const Results r = solve(m);
    return rc::design(m, r, {0, elements, params});
}
StructuralModel simple(double span = 6, double load = 20e3) {
    auto m = beam({0, span});
    EXPECT_FALSE(m.setSupport(1, kPinned));
    EXPECT_FALSE(m.setSupport(2, kRoller));
    uniform(m, 0, span, load);
    return m;
}
StructuralModel twoSpans() {
    auto m = beam({0, 5, 10});
    EXPECT_FALSE(m.setSupport(1, kPinned));
    EXPECT_FALSE(m.setSupport(2, kRoller));
    EXPECT_FALSE(m.setSupport(3, kRoller));
    uniform(m, 0, 10, 30e3);
    return m;
}
// Em toda a viga o aço ancorado cobre o necessário e as resistências cobrem os
// esforços de cálculo.
void expectCovered(const rc::Design& d) {
    ASSERT_TRUE(d.ok()) << (d.errors.empty() ? d.failures.front() : d.errors.front());
    for (const auto& s : d.stations) {
        ASSERT_GE(s.steelBottom, s.requiredBottom - 1e-9) << "x = " << s.x;
        ASSERT_GE(s.steelTop, s.requiredTop - 1e-9) << "x = " << s.x;
        ASSERT_LE(s.momentRatio(), 1 + 1e-6) << "x = " << s.x;
        ASSERT_LE(s.shearRatio(), 1 + 1e-6) << "x = " << s.x;
    }
    for (const auto& bar : d.bars) {
        // Dentro da viga ou, no apoio de largura conhecida, até a face de fora dele.
        double before = 0, after = 0;
        for (const auto& s : d.holders) {
            if (s.x < 1e-6) before = s.before;
            if (s.x > d.length - 1e-6) after = s.after;
        }
        EXPECT_GE(bar.x0, -before - 1e-9);
        EXPECT_LE(bar.x1, d.length + after + 1e-9);
        EXPECT_LT(bar.x0, bar.x1);
        EXPECT_GT(bar.across, 0);
        EXPECT_LT(bar.across, d.width);
        EXPECT_GT(bar.height, 0);
        EXPECT_LT(bar.height, d.height);
    }
}
}

TEST(SelfWeight, IsAddedOnlyWhenAsked) {
    auto m = beam({0, 6});
    ASSERT_FALSE(m.setSupport(1, kPinned));
    ASSERT_FALSE(m.setSupport(2, kRoller));
    Options options;
    EXPECT_NEAR(solve(m, options).reactions[0].force, 0, 1e-6);
    options.selfWeight = true;
    const auto r = solve(m, options);
    // 25 kN/m³ x 0,2 x 0,5 = 2,5 kN/m.
    EXPECT_NEAR(r.selfWeight, 15000, 1e-6);
    EXPECT_NEAR(r.reactions[0].force, 7500, 1e-6);
    EXPECT_NEAR(r.maxMoment.value, 2500.0 * 36 / 8, 1e-6);
    EXPECT_TRUE(m.loads().empty());  // o modelo não muda
}

TEST(SelfWeight, FollowsTheBarLengthAndReportsMissingWeight) {
    StructuralModel m = beam({0, 3});
    ASSERT_FALSE(m.addNodeAt(3, 4, false));
    ElementId column = 0;
    ASSERT_FALSE(m.addElement(2, 3, &column));
    Material light = m.materials().at(2);
    light.id = 0;
    light.unitWeight = 0;
    light.name = "Sem peso";
    int id = 0;
    ASSERT_FALSE(m.putMaterial(light, &id));
    m.assign({column}, id, m.elements().at(1).section);
    ASSERT_FALSE(m.setSupport(1, kFixed));
    Options options;
    options.selfWeight = true;
    const auto r = solve(m, options);
    EXPECT_NEAR(r.selfWeight, 2500.0 * 3, 1e-6);
    EXPECT_TRUE(std::any_of(r.notes.begin(), r.notes.end(),
                            [](const std::string& n) { return n.find("Peso próprio não incluído") != std::string::npos; }));
}

TEST(SelfWeight, AndDetailsAreSavedInTheProject) {
    viga::persistence::Project p;
    p.model = simple();
    p.analysis.selfWeight = true;
    rc::Params params;
    params.fck = 30e6;
    params.phiBottom = 0.016;
    ASSERT_FALSE(p.model.setDetail({0, {1}, params}));
    const auto loaded = viga::persistence::fromJson(viga::persistence::toJson(p));
    EXPECT_TRUE(loaded.analysis.selfWeight);
    EXPECT_EQ(loaded.model.details(), p.model.details());
    EXPECT_EQ(loaded.model.materials().at(2).unitWeight, 25e3);
}

TEST(Concrete, FlexureMatchesHandCalculation) {
    const rc::Params p;  // C25, CA-50, γc 1,4, γs 1,15
    // b = 20, d = 45, Md = 100 kN·m: k = 0,1627; y = 8,04 cm; As = 5,61 cm².
    const double as = rc::requiredSteel(p, 0.2, 0.45, 100e3);
    EXPECT_NEAR(as * 1e4, 5.61, 0.005);
    EXPECT_NEAR(rc::resistingMoment(p, 0.2, 0.45, as), 100e3, 1);
    EXPECT_LT(rc::requiredSteel(p, 0.2, 0.45, 200e3), 0);  // passaria de x/d = 0,45
    EXPECT_EQ(rc::requiredSteel(p, 0.2, 0.45, 0), 0);
    EXPECT_NEAR(rc::minimumRatio(25e6), 0.0015, 1e-12);
}

TEST(Concrete, ShearAndAnchorageMatchHandCalculation) {
    const rc::Params p;
    // fct,m = 2,565 MPa; fctd = 1,282 MPa.
    EXPECT_NEAR(rc::shearConcrete(p, 0.2, 0.45), 69.25e3, 50);
    EXPECT_NEAR(rc::shearCrushing(p, 0.2, 0.45), 390.6e3, 100);
    EXPECT_NEAR(rc::minimumStirrups(p, 0.2), 0.2 * 2.565 / 500 * 0.2, 1e-7);
    // lb = φ/4 · fyd / fbd = 37,7 φ em boa aderência.
    EXPECT_NEAR(rc::anchorageLength(p, 0.016, true), 0.602, 0.002);
    EXPECT_NEAR(rc::anchorageLength(p, 0.016, false), 0.602 / 0.7, 0.003);
}

TEST(Detailing, SimpleBeamIsCoveredAndStaggered) {
    auto m = simple();
    const auto d = detail(m);
    expectCovered(d);
    // Md = 1,4 x 20 x 36 / 8 = 126 kN·m no meio do vão.
    EXPECT_NEAR(d.at(3).md, 126e3, 50);
    EXPECT_NEAR(d.at(0).vd, 84e3, 50);
    EXPECT_EQ(d.supports, (std::vector<double>{0, 6}));
    // Nem toda barra de baixo vai de ponta a ponta.
    int full = 0, cut = 0;
    for (const auto& bar : d.bars)
        if (bar.face == rc::Face::Bottom) (bar.x0 < 0.05 && bar.x1 > 5.95 ? full : cut)++;
    EXPECT_GE(full, 2);
    EXPECT_GE(cut, 1);
    EXPECT_GT(d.steelMass, 0);
    EXPECT_FALSE(d.zones.empty());
    // Menos estribos no meio que nos apoios, ou o mesmo.
    EXPECT_LE(d.at(0.1).spacing, d.at(3).spacing);
}

TEST(Detailing, ContinuousBeamHasTopSteelOverTheSupport) {
    auto m = twoSpans();
    const auto d = detail(m);
    expectCovered(d);
    // M no apoio central = -q L² / 8 = -93,75 kN·m, majorado.
    EXPECT_NEAR(d.at(5).md, -1.4 * 30e3 * 25 / 8, 100);
    EXPECT_GT(d.at(5).steelTop, d.at(2).steelTop);
    EXPECT_EQ(d.supports.size(), 3u);
    EXPECT_EQ(d.joints, (std::vector<double>{5}));
    for (const auto& bar : d.bars)
        if (bar.face == rc::Face::Top && bar.diameter > 0.0081) EXPECT_LT(bar.x1 - bar.x0, 8);
}

TEST(Detailing, CantileverAndSelfWeightAreCovered) {
    auto m = beam({0, 2.5}, 0.2, 0.5);
    ASSERT_FALSE(m.setSupport(1, kFixed));
    uniform(m, 0, 2.5, 15e3);
    const auto d = detail(m);
    expectCovered(d);
    EXPECT_GT(d.at(0).steelTop, d.at(2.4).steelTop - 1e-12);
    EXPECT_TRUE(std::any_of(d.notes.begin(), d.notes.end(),
                            [](const std::string& n) { return n.find("ancorar") != std::string::npos; }));
}

TEST(Detailing, DeepAndHeavilyLoadedBeams) {
    // h = 80 cm tem armadura de pele; carga alta usa mais de uma camada.
    auto m = beam({0, 7}, 0.2, 0.8);
    ASSERT_FALSE(m.setSupport(1, kPinned));
    ASSERT_FALSE(m.setSupport(2, kRoller));
    uniform(m, 0, 7, 45e3);
    rc::Params p;
    p.phiBottom = 0.016;
    const auto d = detail(m, p);
    expectCovered(d);
    EXPECT_EQ(d.phiBottom, 0.016);
    EXPECT_TRUE(std::any_of(d.bars.begin(), d.bars.end(), [](const auto& b) { return b.face == rc::Face::Skin; }));
    EXPECT_TRUE(std::any_of(d.bars.begin(), d.bars.end(), [](const auto& b) { return b.layer > 1; }));
}

TEST(Detailing, OffersOptionsAndPicksAFeasibleOne) {
    auto m = simple();
    const auto automatic = detail(m);
    ASSERT_EQ(automatic.bottomOptions.size(), rc::barDiameters().size());
    int feasible = 0;
    for (const auto& o : automatic.bottomOptions) feasible += o.feasible;
    EXPECT_GE(feasible, 3);
    for (const auto& o : automatic.bottomOptions)
        if (o.feasible) {
            rc::Params p;
            p.phiBottom = o.diameter;
            const auto chosen = detail(m, p);
            EXPECT_EQ(chosen.phiBottom, o.diameter);
            expectCovered(chosen);
        }
    for (const auto& o : automatic.stirrupOptions)
        if (o.feasible) {
            rc::Params p;
            p.phiStirrup = o.diameter;
            expectCovered(detail(m, p));
        }
}

TEST(Detailing, SectionAtAPointListsTheBarsThere) {
    auto m = simple();
    const auto d = detail(m);
    const auto middle = d.barsAt(3), end = d.barsAt(0.05);
    EXPECT_GT(middle.size(), end.size());
}

TEST(Detailing, ImpossibleBeamsSayWhy) {
    auto weak = beam({0, 6}, 0.12, 0.25);
    ASSERT_FALSE(weak.setSupport(1, kPinned));
    ASSERT_FALSE(weak.setSupport(2, kRoller));
    uniform(weak, 0, 6, 40e3);
    const auto d = detail(weak);
    EXPECT_TRUE(d.errors.empty());
    EXPECT_FALSE(d.ok());

    auto m = twoSpans();
    std::vector<int> column = {1};
    ASSERT_FALSE(m.addNodeAt(0, -3, false));
    ElementId id = 0;
    ASSERT_FALSE(m.addElement(4, 1, &id));
    column = {id};
    EXPECT_NE(rc::checkBeam(m, column).find("horizontais"), std::string::npos);
    std::vector<int> mixed = {2, 1};
    EXPECT_EQ(rc::checkBeam(m, mixed), "");
    EXPECT_EQ(mixed, (std::vector<int>{1, 2}));  // em ordem, da esquerda para a direita
}

TEST(Detailing, FollowsEditsOfTheBars) {
    auto m = twoSpans();
    ASSERT_FALSE(m.setDetail({0, {1, 2}, {}}));
    ASSERT_FALSE(m.addNode(2, true));  // dividir uma barra mantém a viga inteira
    EXPECT_EQ(m.details().at(1).elements.size(), 3u);
    std::vector<int> elements = m.details().at(1).elements;
    EXPECT_EQ(rc::checkBeam(m, elements), "");
    ASSERT_FALSE(m.setDetail({0, {elements[0]}, {}}));  // substitui o que se sobrepõe
    EXPECT_EQ(m.details().size(), 1u);
    m.remove({}, {elements[0]});
    EXPECT_TRUE(m.details().empty());
}

TEST(Detailing, BeamOnColumnsUsesThemAsSupports) {
    auto m = beam({0, 6});
    ElementId left = 0, right = 0;
    EXPECT_FALSE(m.addNodeAt(0, -3, false));  // nó 3
    EXPECT_FALSE(m.addNodeAt(6, -3, false));  // nó 4
    EXPECT_FALSE(m.addElement(3, 1, &left));
    EXPECT_FALSE(m.addElement(4, 2, &right));
    m.assign({left, right}, 2, m.sections().rbegin()->first);
    EXPECT_FALSE(m.setSupport(3, kFixed));
    EXPECT_FALSE(m.setSupport(4, kFixed));
    uniform(m, 0, 6, 25e3);
    const Results r = solve(m);
    const auto d = rc::design(m, r, {0, {1}, {}});
    ASSERT_TRUE(d.ok()) << (d.errors.empty() ? d.failures.front() : d.errors.front());
    ASSERT_EQ(d.supports.size(), 2u);
    EXPECT_GT(d.at(0).requiredTop, 0);  // o pilar transmite momento à ponta da viga
    expectCovered(d);
}

TEST(Detailing, ExampleProjectIsDetailed) {
    std::ifstream file(std::string(VIGA_TESTS_DIR) + "/integration/exemplo_viga_concreto.viga", std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    auto p = viga::persistence::fromJson(text);
    ASSERT_EQ(p.model.details().size(), 1u);
    const Results r = solve(p.model, p.analysis);
    expectCovered(rc::design(p.model, r, p.model.details().begin()->second));
}

TEST(Detailing, StraightBarsRunTheWholeBeam) {
    auto m = twoSpans();
    const auto staggered = detail(m);
    rc::Params params;
    params.straightBars = true;
    const auto straight = detail(m, params);
    expectCovered(straight);
    for (const auto& bar : straight.bars) {
        EXPECT_NEAR(bar.x0, params.cover, 1e-9);
        EXPECT_NEAR(bar.x1, straight.length - params.cover, 1e-9);
    }
    EXPECT_GT(straight.steelMass, staggered.steelMass);
}

TEST(Detailing, UniformStirrupsUseTheTightestSpacing) {
    auto m = twoSpans();
    const auto varying = detail(m);
    ASSERT_GT(varying.zones.size(), 1u);
    rc::Params params;
    params.uniformStirrups = true;
    params.phiStirrup = varying.phiStirrup;
    const auto uniform = detail(m, params);
    expectCovered(uniform);
    ASSERT_EQ(uniform.zones.size(), 1u);
    double tightest = 1;
    for (const auto& zone : varying.zones) tightest = std::min(tightest, zone.spacing);
    EXPECT_NEAR(uniform.zones[0].spacing, tightest, 1e-9);
    EXPECT_GT(uniform.stirrupCount, varying.stirrupCount);
}

TEST(Detailing, HangerBarsAreAlwaysThereAndMarked) {
    for (const bool straight : {false, true}) {
        auto m = simple();
        rc::Params params;
        params.straightBars = straight;
        const auto d = detail(m, params);
        for (double x : {0.1, 3.0, 5.9}) {
            int hangers = 0;
            for (const auto* bar : d.barsAt(x)) hangers += bar->hanger;
            EXPECT_EQ(hangers, 2) << x;
        }
        EXPECT_EQ(std::count_if(d.positions.begin(), d.positions.end(), [](const auto& p) { return p.hanger; }), 1);
    }
}

TEST(Detailing, MissingSteelIsNeverShownAsSafe) {
    auto m = beam({0, 6}, 0.2, 0.4);
    EXPECT_FALSE(m.setSupport(1, kPinned));
    EXPECT_FALSE(m.setSupport(2, kRoller));
    uniform(m, 0, 6, 30e3);
    rc::Params params;
    params.doubleSteel = false;
    const auto d = detail(m, params);
    ASSERT_FALSE(d.ok());
    EXPECT_TRUE(d.momentUnresisted);
    EXPECT_TRUE(d.at(3).momentUnresisted());
    ASSERT_FALSE(d.failures.empty());
    EXPECT_NE(d.failures.front().find("armadura dupla"), std::string::npos) << d.failures.front();
    EXPECT_NE(d.failures.front().find("Aumente a altura"), std::string::npos);
    // Com quatro vezes a carga, nem a armadura dupla serve.
    uniform(m, 0, 6, 90e3);
    const auto worse = detail(m);
    ASSERT_FALSE(worse.ok());
    EXPECT_TRUE(worse.momentUnresisted);
}

TEST(Detailing, CuttingChoicesAreSavedInTheProject) {
    viga::persistence::Project p;
    p.model = simple();
    rc::Params params;
    params.straightBars = true;
    params.uniformStirrups = true;
    ASSERT_FALSE(p.model.setDetail({0, {1}, params}));
    const auto back = viga::persistence::fromJson(viga::persistence::toJson(p));
    EXPECT_EQ(back.model.details(), p.model.details());
}
