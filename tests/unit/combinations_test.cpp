// Combinações de ações: fatores da norma, somas conferidas à mão, dimensionamento
// pela envoltória e arquivo.
#include "core/combinations/Combinations.h"
#include "core/concrete/Column.h"
#include "core/concrete/Design.h"
#include "core/slabs/SlabDesign.h"
#include "core/slabs/Slabs.h"
#include "persistence/ProjectSerializer.h"

#include <gtest/gtest.h>

#include <cmath>
#include <set>

namespace {
using namespace viga;
using model::Action;
using model::Load;
using model::LoadDirection;
using model::LoadType;
using model::NodeId;
using model::Point3;
using model::StructuralModel;
using solver::Combination;
using solver::LimitState;

constexpr double kE = 25e9;

StructuralModel base(double strengthTension = 2.6e6, double strengthCompression = 25e6) {
    StructuralModel m;
    EXPECT_FALSE(m.putMaterial({0, "Material", kE, "GPa", strengthTension, strengthCompression, 0, 0.2}));
    model::Section s{0, "20x50", 0.1, 0.2 * 0.125 / 12};
    s.shape = "rectangle";
    s.dimensions = {0.2, 0.5};
    EXPECT_FALSE(m.putSection(s));
    model::Section c{0, "30x30", 0.09, 0.3 * 0.027 / 12};
    c.shape = "rectangle";
    c.dimensions = {0.3, 0.3};
    EXPECT_FALSE(m.putSection(c));
    return m;
}
NodeId node(StructuralModel& m, Point3 at) {
    if (const auto found = m.nodeAtPoint(at)) return *found;
    NodeId id = 0;
    EXPECT_FALSE(m.addNode3d(at, false, &id));
    return id;
}
int bar(StructuralModel& m, Point3 a, Point3 b, int section) {
    int id = 0;
    const NodeId from = node(m, a), to = node(m, b);  // numerados nesta ordem
    EXPECT_FALSE(m.addElement(from, to, &id));
    EXPECT_FALSE(m.assign({id}, 1, section));
    return id;
}
void spread(StructuralModel& m, int element, double value, Action action) {
    Load l{0, LoadType::Distributed, value};
    l.action = action;
    EXPECT_FALSE(m.addLoadOnElement(l, element, 0, m.length(element)));
}
void push(StructuralModel& m, NodeId at, double value, LoadDirection direction, Action action) {
    Load l{0, LoadType::PointForce, value};
    l.direction = direction;
    l.action = action;
    EXPECT_FALSE(m.addLoadOnNode(l, at));
}
// Viga biapoiada de 6 m.
StructuralModel beam() {
    StructuralModel m = base();
    bar(m, {0, 0, 0}, {6, 0, 0}, 1);
    EXPECT_FALSE(m.setSupport(1, model::kPinned));
    EXPECT_FALSE(m.setSupport(2, model::kRoller));
    return m;
}
solver::Options on() {
    solver::Options o;
    o.combinations.enabled = true;
    return o;
}
// Pórtico espacial de um vão em cada direção e dois pavimentos, com as três naturezas.
StructuralModel tower() {
    StructuralModel m = base();
    for (int k = 0; k < 2; ++k) {
        const double z = 3.0 * k;
        for (double x : {0.0, 5.0})
            for (double y : {0.0, 4.0}) bar(m, {x, y, z}, {x, y, z + 3}, 2);
        for (double y : {0.0, 4.0}) {
            const int id = bar(m, {0, y, z + 3}, {5, y, z + 3}, 1);
            spread(m, id, -12e3, Action::Permanent);
            spread(m, id, -6e3, Action::Live);
        }
        for (double x : {0.0, 5.0}) spread(m, bar(m, {x, 0, z + 3}, {x, 4, z + 3}, 1), -8e3, Action::Permanent);
    }
    for (double x : {0.0, 5.0})
        for (double y : {0.0, 4.0}) {
            EXPECT_FALSE(m.setSupport(node(m, {x, y, 0}), model::kFixed3d));
            for (double z : {3.0, 6.0}) {
                push(m, node(m, {x, y, z}), 9e3, LoadDirection::X, Action::WindXPlus);
                push(m, node(m, {x, y, z}), -9e3, LoadDirection::X, Action::WindXMinus);
                push(m, node(m, {x, y, z}), 7e3, LoadDirection::Depth, Action::WindYPlus);
                push(m, node(m, {x, y, z}), -7e3, LoadDirection::Depth, Action::WindYMinus);
            }
        }
    return m;
}
std::vector<concrete::LoadCase<solver::Results3d>> ultimateCases(const solver::Combined& all) {
    std::vector<concrete::LoadCase<solver::Results3d>> out;
    for (int i : all.ultimate()) out.push_back({&*all.analyses[i].spatial, 1, all.list[i].name()});
    return out;
}
}

TEST(Combinations, FactorsFollowTheNorm) {
    std::array<bool, model::kActions> present{};
    present[0] = present[1] = present[2] = true;  // G, Q, W+X
    std::set<std::vector<double>> ultimate, quasi, frequent, rare;
    for (const auto& c : solver::combinationsFor(present, {})) {
        std::vector<double> f;
        for (int i = 0; i < 3; ++i) f.push_back(std::round(c.factors[i] * 1000) / 1000);
        (c.state == LimitState::Ultimate         ? ultimate
         : c.state == LimitState::QuasiPermanent ? quasi
         : c.state == LimitState::Frequent       ? frequent
                                                 : rare)
            .insert(f);
        for (int i = 3; i < 6; ++i) EXPECT_EQ(c.factors[i], 0);
    }
    // 1,4 G + 1,4 (Q + 0,6 W), 1,4 G + 1,4 (W + 0,5 Q)... e a permanente favorável.
    const std::set<std::vector<double>> expected{{1.4, 0, 0},      {1.4, 1.4, 0},   {1, 1.4, 0},
                                                 {1.4, 1.4, 0.84}, {1, 1.4, 0.84},  {1.4, 0.7, 1.4},
                                                 {1, 0.7, 1.4},    {1.4, 0, 1.4},   {1, 0, 1.4}};
    EXPECT_EQ(ultimate, expected);
    EXPECT_EQ(quasi, (std::set<std::vector<double>>{{1, 0.3, 0}}));
    EXPECT_EQ(frequent, (std::set<std::vector<double>>{{1, 0.4, 0}, {1, 0.3, 0.3}}));
    EXPECT_EQ(rare, (std::set<std::vector<double>>{{1, 1, 0}, {1, 1, 0.3}, {1, 0.4, 1}, {1, 0, 1}}));

    // Dois sentidos do vento nunca aparecem juntos.
    present.fill(true);
    const auto all = solver::combinationsFor(present, {});
    for (const auto& c : all) EXPECT_LE(std::count_if(c.factors.begin() + 2, c.factors.end(), [](double k) { return k != 0; }), 1);
    EXPECT_EQ(std::count_if(all.begin(), all.end(), [](const auto& c) { return c.state == LimitState::Ultimate; }), 51);
    // Num prédio só há quatro ventos.
    for (std::size_t i = 6; i < present.size(); ++i) present[i] = false;
    const auto four = solver::combinationsFor(present, {});
    EXPECT_EQ(std::count_if(four.begin(), four.end(), [](const auto& c) { return c.state == LimitState::Ultimate; }), 27);
    EXPECT_EQ(all[4].formula(), "1,4 G + 0,7 Q + 1,4 W+X");

    // Só permanentes: nada a combinar.
    present.fill(false);
    present[0] = true;
    EXPECT_EQ(solver::combinationsFor(present, {}).size(), 2u);
}

TEST(Combinations, SimpleBeamByHand) {
    auto m = beam();
    spread(m, 1, -10e3, Action::Permanent);
    spread(m, 1, -5e3, Action::Live);
    const auto all = solver::analyzeCombinations(m, on());
    ASSERT_TRUE(all.characteristic.results);
    EXPECT_TRUE(all.failures.empty());
    const auto moment = [](const solver::Analysis& a) { return a.results->maxMoment.value; };
    EXPECT_NEAR(moment(all.characteristic), 15e3 * 36 / 8, 1);  // G + Q
    double ultimate = 0;
    for (std::size_t i = 0; i < all.list.size(); ++i) {
        const auto& f = all.list[i].factors;
        EXPECT_NEAR(moment(all.analyses[i]), (f[0] * 10e3 + f[1] * 5e3) * 36 / 8, 1) << all.list[i].name();
        if (all.list[i].state == LimitState::Ultimate) ultimate = std::max(ultimate, moment(all.analyses[i]));
    }
    ASSERT_EQ(all.envelope.bars.size(), 1u);
    const auto& top = all.envelope.bars[0].max[static_cast<int>(solver::Effort::MomentZ)];
    EXPECT_NEAR(top.value, 1.4 * 15e3 * 36 / 8, 1);
    EXPECT_NEAR(top.value, ultimate, 1);
    EXPECT_NEAR(top.at, 3, 1e-6);
    EXPECT_EQ(all.list[top.combination].formula(), "1,4 G + 1,4 Q");
    // Reação vertical máxima: 1,4 (10 + 5) · 3; mínima: a menor carga, 1,4 G.
    EXPECT_NEAR(all.envelope.supports[0].max[2].value, 63e3, 1);
    EXPECT_NEAR(all.envelope.supports[0].min[2].value, 42e3, 1);
}

TEST(Combinations, OnlyPermanentLoadsDesignAsBefore) {
    auto m = beam();
    spread(m, 1, -20e3, Action::Permanent);
    concrete::BeamDetail detail{0, {1}, {}};
    const auto before = concrete::design(m, *solver::analyze(m).results, detail);
    const auto all = solver::analyzeCombinations(m, on());
    std::vector<concrete::LoadCase<solver::Results>> cases;
    for (int i : all.ultimate()) cases.push_back({&*all.analyses[i].results, 1, all.list[i].name()});
    ASSERT_EQ(cases.size(), 1u);
    const auto after = concrete::design(m, cases, detail);
    ASSERT_TRUE(before.ok());
    ASSERT_TRUE(after.ok());
    EXPECT_NEAR(after.at(3).md, before.at(3).md, 1e-3);
    EXPECT_NEAR(after.steelMass, before.steelMass, 1e-9);
    EXPECT_NEAR(after.stirrupMass, before.stirrupMass, 1e-9);
    EXPECT_NEAR(after.momentRatio, before.momentRatio, 1e-9);
}

TEST(Combinations, FavourablePermanentGovernsUplift) {
    // Vento que levanta a viga: a permanente alivia, então entra com 1,0.
    auto m = beam();
    spread(m, 1, -10e3, Action::Permanent);
    spread(m, 1, 20e3, Action::WindXPlus);
    const auto all = solver::analyzeCombinations(m, on());
    std::vector<concrete::LoadCase<solver::Results>> cases;
    for (int i : all.ultimate()) cases.push_back({&*all.analyses[i].results, 1, all.list[i].formula()});
    const auto d = concrete::design(m, cases, {0, {1}, {}});
    ASSERT_TRUE(d.errors.empty());
    const auto& s = d.at(3);
    EXPECT_NEAR(s.mdMax, 1.4 * 10e3 * 4.5, 1);
    EXPECT_NEAR(s.mdMin, (1.0 * 10e3 - 1.4 * 20e3) * 4.5, 1);
    EXPECT_GE(s.mrdPositive, s.mdMax);
    EXPECT_GE(s.mrdNegative, -s.mdMin);
    // Manda a sucção: é maior e tem a combinação certa.
    const auto& top = all.envelope.bars[0].min[static_cast<int>(solver::Effort::MomentZ)];
    EXPECT_EQ(all.list[top.combination].formula(), "1 G + 1,4 W+X");
    EXPECT_LE(d.momentRatio, 1 + 1e-6);
    EXPECT_TRUE(d.ok()) << (d.failures.empty() ? "" : d.failures.front());
}

TEST(Combinations, EveryCombinationBalancesItsOwnLoads) {
    const auto m = tower();
    const auto all = solver::analyzeCombinations(m, on());
    ASSERT_TRUE(all.characteristic.spatial);
    ASSERT_TRUE(all.failures.empty()) << all.failures.front();
    const double g = 2 * (2 * 12e3 * 5 + 2 * 8e3 * 4), q = 2 * 2 * 6e3 * 5, wx = 8 * 9e3, wy = 8 * 7e3;
    for (std::size_t i = 0; i < all.list.size(); ++i) {
        const auto& f = all.list[i].factors;
        std::array<double, 3> sum{};
        for (const auto& r : all.analyses[i].spatial->reactions)
            for (int k = 0; k < 3; ++k) sum[k] += r.value[k];
        EXPECT_NEAR(sum[0], -(f[2] - f[3]) * wx, 1) << all.list[i].formula();
        EXPECT_NEAR(sum[1], -(f[4] - f[5]) * wy, 1) << all.list[i].formula();
        EXPECT_NEAR(sum[2], f[0] * g + f[1] * q, 1) << all.list[i].formula();
    }
    // A envoltória contém todas as combinações, em todos os pontos.
    ASSERT_EQ(all.envelope.high.size(), all.characteristic.spatial->pieces.size());
    for (int i : all.ultimate()) {
        const auto& pieces = all.analyses[i].spatial->pieces;
        for (std::size_t p = 0; p < pieces.size(); ++p)
            for (int k : {0, 8, 16}) {
                const double s = pieces[p].s0 + (pieces[p].s1 - pieces[p].s0) * k / 16;
                const double v = pieces[p].at(solver::Effort::MomentZ, s);
                EXPECT_LE(v, all.envelope.high[p][5][k] + 1e-6);
                EXPECT_GE(v, all.envelope.low[p][5][k] - 1e-6);
            }
    }
}

TEST(Combinations, SecondOrderUsesTheFactoredLoads) {
    // Pilar em balanço: a 2ª ordem não se soma, tem de sair das cargas majoradas.
    StructuralModel m = base();
    const int id = bar(m, {0, 0, 0}, {0, 0, 5}, 2);
    ASSERT_FALSE(m.setSupport(m.elements().at(id).start, model::kFixed));
    push(m, 2, -400e3, LoadDirection::Y, Action::Permanent);
    push(m, 2, 10e3, LoadDirection::X, Action::WindXPlus);
    auto options = on();
    options.type = solver::AnalysisType::PDelta;
    const auto all = solver::analyzeCombinations(m, options);
    bool found = false;
    for (std::size_t i = 0; i < all.list.size(); ++i) {
        if (all.list[i].formula() != "1,4 G + 1,4 W+X") continue;
        found = true;
        auto factored = m;
        factored.scaleLoads(all.list[i].factors);
        solver::Options alone;
        alone.type = solver::AnalysisType::PDelta;
        const auto direct = solver::analyze(factored, alone);
        ASSERT_TRUE(direct.results);
        ASSERT_TRUE(all.analyses[i].results);
        const double moment = std::abs(all.analyses[i].results->minMoment.value) +
                              std::abs(all.analyses[i].results->maxMoment.value);
        EXPECT_NEAR(moment, std::abs(direct.results->minMoment.value) + std::abs(direct.results->maxMoment.value), 1);
        // Solução exata: H·tan(kL)/k, com k² = P/EI.
        const double p = 1.4 * 400e3, k = std::sqrt(p / (kE * 0.3 * 0.027 / 12));
        EXPECT_NEAR(moment, 14e3 * std::tan(k * 5) / k, 14e3 * std::tan(k * 5) / k * 2e-3);
    }
    EXPECT_TRUE(found);
}

TEST(Combinations, WindDriftUsesOnlyTheFrequentWind) {
    // Balanço com força no topo: u = 0,3 · F · h³ / (3 EI), limite h/1700.
    StructuralModel m = base();
    bar(m, {0, 0, 0}, {0, 0, 4}, 2);
    ASSERT_FALSE(m.setSupport(1, model::kFixed3d));
    push(m, 2, -100e3, LoadDirection::Y, Action::Permanent);
    push(m, 2, 3e3, LoadDirection::Depth, Action::Permanent);  // não é vento: fica de fora
    push(m, 2, 8e3, LoadDirection::Depth, Action::WindYPlus);
    const auto all = solver::analyzeCombinations(m, on());
    ASSERT_EQ(all.drift.size(), 1u);
    const double expected = 0.3 * 8e3 * 64 / (3 * kE * 0.3 * 0.027 / 12);
    EXPECT_NEAR(all.drift[0].top, expected, expected * 1e-6);
    EXPECT_NEAR(all.drift[0].topLimit, 4.0 / 1700, 1e-12);
    EXPECT_NEAR(all.drift[0].storeyLimit, 4.0 / 850, 1e-12);
    EXPECT_NEAR(all.drift[0].ratio(), expected / (4.0 / 1700), 1e-6);
}

TEST(Combinations, DeflectionCombinationDependsOnTheMaterial) {
    const auto largest = [](double tension, double compression) {
        StructuralModel m = base(tension, compression);
        bar(m, {0, 0, 0}, {6, 0, 0}, 1);
        EXPECT_FALSE(m.setSupport(1, model::kPinned));
        EXPECT_FALSE(m.setSupport(2, model::kRoller));
        spread(m, 1, -10e3, Action::Permanent);
        spread(m, 1, -10e3, Action::Live);
        const auto all = solver::analyzeCombinations(m, on());
        return all.characteristic.results->spans.at(0).deflection;
    };
    const double unit = 5 * 1e3 * std::pow(6, 4) / (384 * kE * 0.2 * 0.125 / 12);
    EXPECT_NEAR(largest(2.6e6, 25e6), 13 * unit, 1e-7);    // concreto: G + 0,3 Q
    EXPECT_NEAR(largest(250e6, 250e6), 20 * unit, 1e-7);   // aço: G + Q (rara)
}

TEST(Combinations, DesignCoversEveryCombination) {
    const auto m = tower();
    const auto all = solver::analyzeCombinations(m, on());
    const auto cases = ultimateCases(all);
    ASSERT_EQ(cases.size(), 27u);

    // Viga do primeiro pavimento: nos dois sentidos, a pior de todas em cada ponto.
    const concrete::BeamDetail detail{0, {5}, {}};
    ASSERT_TRUE(m.level(5));
    const auto d = concrete::design(m, cases, detail);
    ASSERT_TRUE(d.errors.empty());
    double high = -1e30, low = 1e30;
    for (const auto& c : cases) {
        const auto one = concrete::design(m, std::vector{c}, detail);
        high = std::max(high, one.at(0).mdMax), low = std::min(low, one.at(0).mdMin);
        EXPECT_LE(std::abs(one.at(2.5).vd), std::abs(d.at(2.5).vd) + 1e-6);
    }
    EXPECT_NEAR(d.at(0).mdMax, high, 1);
    EXPECT_NEAR(d.at(0).mdMin, low, 1);

    // Pilar com a armadura fixa: o aproveitamento é o maior entre as combinações.
    concrete::BeamDetail post{0, {1}, {}};
    post.column = true;
    post.params.phiBottom = 0.020;
    post.barsB = post.barsH = 3;
    const auto column = concrete::designColumn(m, cases, post);
    ASSERT_TRUE(column.errors.empty());
    double worst = 0, axial = 0;
    for (const auto& c : cases) {
        const auto one = concrete::designColumn(m, std::vector{c}, post);
        ASSERT_TRUE(one.errors.empty());
        worst = std::max(worst, one.lances[0].worst), axial = std::max(axial, one.lances[0].nMax);
    }
    EXPECT_NEAR(column.lances[0].worst, worst, 0.005 * worst);
    EXPECT_NEAR(column.lances[0].nMax, axial, 1);
    EXPECT_FALSE(column.combinations.at(column.lances[0].combination).empty());
}

TEST(Combinations, SlabLoadsAreSplitByNature) {
    StructuralModel m = tower();
    for (const auto& corners : slabs::bays(m)) {
        model::Slab slab;
        slab.corners = corners;
        slab.material = 1;
        slab.finishes = 1000, slab.live = 2000;
        ASSERT_FALSE(m.putSlab(slab));
    }
    ASSERT_EQ(m.slabs().size(), 2u);
    const auto all = solver::analyzeCombinations(m, on());
    ASSERT_TRUE(all.characteristic.spatial);
    const double area = 2 * 20, g = 2 * (2 * 12e3 * 5 + 2 * 8e3 * 4) + 1000 * area, q = 2 * 2 * 6e3 * 5 + 2000 * area;
    for (std::size_t i = 0; i < all.list.size(); ++i) {
        double sum = 0;
        for (const auto& r : all.analyses[i].spatial->reactions) sum += r.value[2];
        EXPECT_NEAR(sum, all.list[i].factors[0] * g + all.list[i].factors[1] * q, 1) << all.list[i].formula();
    }
    // Momentos da laje com γg e γq próprios: proporcionais a 1,4·1 + 1,6·2.
    const auto same = slabs::designSlabs(m, false), other = slabs::designSlabs(m, false, 1.4, 1.6);
    EXPECT_NEAR(other[0].design, 1.4 * 1000 + 1.6 * 2000, 1e-6);
    EXPECT_NEAR(other[0].steel[0].md / same[0].steel[0].md, (1.4 + 3.2) / 4.2, 1e-6);
    EXPECT_NEAR(other[0].vd / same[0].vd, (1.4 + 3.2) / 4.2, 1e-9);
}

TEST(Combinations, FileKeepsNatureCoefficientsAndWind) {
    persistence::Project p;
    p.model = tower();
    p.analysis = on();
    p.analysis.combinations.psi0 = 0.7;
    p.analysis.combinations.gammaG = 1.35;
    p.wind.v0 = 35, p.wind.category = 2, p.wind.drag = {1.2, 0};
    auto wall = p.model.loads().begin()->second;
    wall.origin = model::LoadOrigin::Wall;
    ASSERT_FALSE(p.model.changeLoad(wall));
    const std::string text = persistence::toJson(p);
    EXPECT_NE(text.find("\"formatVersion\": \"7.0\""), std::string::npos);
    const auto again = persistence::fromJson(text);
    EXPECT_EQ(again.model, p.model);
    EXPECT_EQ(again.analysis, p.analysis);
    EXPECT_EQ(again.wind, p.wind);
    EXPECT_EQ(again.model.loads().begin()->second.origin, model::LoadOrigin::Wall);

    // Só permanentes: o arquivo continua abrindo nas versões anteriores.
    persistence::Project plain;
    plain.model = beam();
    spread(plain.model, 1, -1e3, Action::Permanent);
    EXPECT_NE(persistence::toJson(plain).find("\"formatVersion\": \"3.2\""), std::string::npos);
    // Projeto de antes das combinações: nada muda no dimensionamento dele.
    const auto old = persistence::load(std::string(VIGA_TESTS_DIR) + "/integration/exemplo_3d.viga");
    EXPECT_FALSE(old.analysis.combinations.enabled);
}
