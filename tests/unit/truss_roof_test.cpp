// Montador da cobertura com tesouras: geometria, cargas, vento, flambagem do conjunto e apoio com chumbadores.
#include "core/actions/ShedWind.h"
#include "core/building/TrussRoof.h"
#include "core/combinations/Combinations.h"
#include "core/joints/Fields.h"
#include "core/joints/JointDesign.h"
#include "core/joints/Parts.h"
#include "core/materials/Presets.h"
#include "core/sizing/Sizing.h"
#include "core/solver/Modes.h"
#include "core/solver/Solver.h"
#include "core/steel/ColdFormed.h"
#include "core/steel/Member.h"
#include "persistence/ProjectSerializer.h"

#include <gtest/gtest.h>

#include <cmath>
#include <iostream>
#include <map>
#include <memory>
#include <numbers>
#include <set>

using namespace viga;
using building::TrussRoofPlan;

namespace {
double total(const model::StructuralModel& m, model::Action action, model::LoadDirection direction) {
    double out = 0;
    for (const auto& [id, l] : m.loads()) {
        if (l.action != action || l.direction != direction) continue;
        if (l.type == model::LoadType::PointForce) out += l.value;
        else
            for (const auto& s : l.segments) out += l.value * (s.b - s.a);
    }
    return out;
}
struct Built {
    model::StructuralModel m;
    building::TrussRoofBars bars;
    explicit Built(const TrussRoofPlan& p) { EXPECT_EQ(building::buildTrussRoof(m, p, &bars), ""); }
};
actions::WindSettings blowing(double below) {
    actions::WindSettings w;
    w.shed.on = true, w.shed.below = below;
    return w;
}
const joints::Check* find(const joints::JointDesign& d, const std::string& name) {
    for (const auto& c : d.checks)
        if (c.name.find(name) != std::string::npos) return &c;
    return nullptr;
}
}

TEST(TrussRoof, GeometryAndLoads) {
    for (const auto shape : {TrussRoofPlan::Shape::Gable, TrussRoofPlan::Shape::Parallel, TrussRoofPlan::Shape::Flat})
        for (const auto web : {TrussRoofPlan::Web::Pratt, TrussRoofPlan::Web::Howe})
            for (const auto under : {TrussRoofPlan::Under::Supports, TrussRoofPlan::Under::Concrete}) {
                TrussRoofPlan p;
                p.shape = shape, p.web = web, p.under = under, p.x = 3, p.y = -2, p.end = 0.8;
                const Built b(p);
                EXPECT_EQ(b.bars.top.size(), 4u * 8);
                EXPECT_EQ(b.bars.bottom.size(), 4u * 8);
                EXPECT_EQ(b.bars.braces.size(), 4u * 8);
                EXPECT_EQ(b.bars.posts.size(), 4u * 9);
                EXPECT_EQ(b.bars.knees.size(), 4u * 3) << "a cada 3 m, sem as pontas";
                EXPECT_EQ(b.bars.columns.size(), under == TrussRoofPlan::Under::Concrete ? 8u : 0u);
                EXPECT_EQ(b.m.supports().size(), 8u);
                double high = 0, low = 1e9, left = 1e9, front = 1e9;
                for (const auto& [id, n] : b.m.nodes()) {
                    const auto at = b.m.point3d(id);
                    high = std::max(high, at.z), low = std::min(low, at.z), left = std::min(left, at.x), front = std::min(front, at.y);
                }
                EXPECT_NEAR(high, 4 + 0.8 + (shape == TrussRoofPlan::Shape::Flat ? 0 : 0.6), 1e-9);
                EXPECT_NEAR(low, under == TrussRoofPlan::Under::Concrete ? 0 : 4, 1e-9);
                EXPECT_NEAR(left, 3, 1e-9);
                EXPECT_NEAR(front, -2, 1e-9);
                EXPECT_NEAR(total(b.m, model::Action::Permanent, model::LoadDirection::Y), -150 * 12 * 15, 1e-3);
                EXPECT_NEAR(total(b.m, model::Action::Live, model::LoadDirection::Y), -250 * 12 * 15, 1e-3);
                // Está travada: calcula, e nenhum nó soldado estranha a posição das barras.
                const auto r = solver::analyze(b.m, {});
                ASSERT_TRUE(r.spatial) << (r.errors.empty() ? "" : r.errors.front());
                const joints::Ends none(b.m, std::vector<concrete::LoadCase<solver::Results>>{});
                std::map<model::JointKind, int> kinds;
                for (const auto& j : joints::proposeJoints(b.m)) {
                    ++kinds[j.kind];
                    EXPECT_TRUE(joints::designJoint(b.m, j, none).errors.empty()) << joints::kindName(j.kind);
                }
                EXPECT_EQ(kinds[model::JointKind::Truss], 4 * 2 * 9);
                EXPECT_EQ(kinds[model::JointKind::Purlin], 4 * 9);
                EXPECT_EQ(kinds[model::JointKind::Seat], 8);
                // Num vão com X, toda terça toca em algum contravento.
                std::map<long, bool> touched;
                std::set<int> tied;
                for (int id : b.bars.ties) tied.insert({b.m.elements().at(id).start, b.m.elements().at(id).end});
                for (int id : b.bars.purlins) {
                    const auto& e = b.m.elements().at(id);
                    const auto at = b.m.point3d(e.start), to = b.m.point3d(e.end);
                    if (std::max(at.y, to.y) > -2 + 5 + 1e-6) continue;
                    touched[std::lround(at.x * 1000)] |= tied.count(e.start) || tied.count(e.end);
                }
                EXPECT_EQ(touched.size(), 9u);
                for (const auto& [x, yes] : touched) EXPECT_TRUE(yes) << "terça em x = " << x;
            }
}

TEST(TrussRoof, WrongMeasuresSayWhatToDoAndChangeNothing) {
    const TrussRoofPlan usual;
    EXPECT_TRUE(building::trussRoofProblems(usual).empty());
    const auto said = [&](auto change, const char* word) {
        auto p = usual;
        change(p);
        const auto list = building::trussRoofProblems(p);
        ASSERT_FALSE(list.empty()) << word;
        EXPECT_NE(list.front().find(word), std::string::npos) << list.front();
        model::StructuralModel m;
        EXPECT_FALSE(building::buildTrussRoof(m, p).empty());
        EXPECT_TRUE(m.nodes().empty());
        EXPECT_TRUE(building::trussRoofSketch(p).truss.empty());
    };
    said([](auto& p) { p.span = 60; }, "vão");
    said([](auto& p) { p.panels = 7; }, "par");
    said([](auto& p) { p.end = 0.1; }, "altura");
    said([](auto& p) { p.slope = 0.01; }, "inclinação");
    said([](auto& p) { p.span = 24, p.panels = 6; }, "deitadas");
    said([](auto& p) { p.end = 4, p.panels = 20; }, "em pé");
    said([](auto& p) { p.under = TrussRoofPlan::Under::Concrete, p.columnB = 0.1; }, "14 cm");
    EXPECT_EQ(building::usualPanels(12), 8);
    EXPECT_EQ(building::usualPanels(5) % 2, 0);
    // A prévia desenha o que é montado.
    const auto sketch = building::trussRoofSketch(usual);
    EXPECT_EQ(sketch.truss.size(), 8u * 3 + 9);
}

// Vão maior que o comprimento: a cumeeira continua sendo a das terças. E terças cortadas em pedaços cobrem a água toda.
TEST(TrussRoofWind, RidgeAndPurlinsAreRecognised) {
    for (double span : {8.0, 12.0, 20.0, 30.0}) {
        TrussRoofPlan p;
        p.span = span, p.panels = building::usualPanels(span), p.end = std::max(0.6, span / 20), p.bays = 2;
        const Built b(p);
        const auto shape = actions::shedOf(b.m);
        ASSERT_TRUE(shape) << shape.reason;
        EXPECT_FALSE(shape.ridgeAlongX) << span;
        EXPECT_NEAR(shape.span(), span, 1e-6);
        EXPECT_NEAR(shape.slope(), 0.10, 1e-6);
        const auto wind = actions::computeShedWind(b.m, blowing(4));
        ASSERT_TRUE(wind.errors.empty()) << wind.errors.front();
        EXPECT_EQ(wind.roofBars, "terças");
        EXPECT_NEAR(wind.shape.height(), 4 + p.end, 1e-6) << "a altura conta do chão, não do apoio";
        // Para cima, com o vento paralelo à cumeeira: a mesma força que a área pede.
        auto m = b.m;
        ASSERT_GT(actions::applyShedWind(m, wind), 0);
        for (const auto& c : wind.cases)
            for (std::size_t v = 0; v < c.total.size(); ++v) {
                const auto action = static_cast<model::Action>(static_cast<std::size_t>(model::Action::WindXPlus) + c.direction + 4 * v);
                EXPECT_NEAR(total(m, action, model::LoadDirection::Y), c.total[v][2], 0.01 * std::abs(c.total[v][2]) + 5) << span;
            }
    }
}

// Oitão com tesoura: cada montante leva a faixa ao lado dele, e a parede de baixo vai para os pilares que chegam ao chão.
TEST(TrussRoofWind, GableWallBelowTheTrussGoesToTheColumns) {
    TrussRoofPlan p;
    p.under = TrussRoofPlan::Under::Concrete;
    const Built b(p);
    auto settings = blowing(0);
    settings.shed.openings = actions::ShedSettings::Openings::Given, settings.shed.given = {0, 0};
    const auto wind = actions::computeShedWind(b.m, settings);
    ASSERT_TRUE(wind.errors.empty()) << wind.errors.front();
    const auto along = std::find_if(wind.cases.begin(), wind.cases.end(), [](const auto& c) { return c.direction == 2; });
    ASSERT_NE(along, wind.cases.end());
    // As duas paredes de oitão inteiras: retângulo até o beiral e o triângulo.
    const double area = 12 * 4.6 + 12 * 0.6 / 2, expected = (along->walls.front - along->walls.back) * along->wallPressure * area;
    EXPECT_NEAR(along->total[0][1], expected, 0.01 * expected);
    // Abaixo da tesoura, os dois pilares do canto dividem os 12 m.
    double low = 0;
    for (const auto& l : wind.loads)
        if (l.action == model::Action::WindYPlus && l.direction == model::LoadDirection::Depth && l.type == model::LoadType::Distributed)
            for (const auto& s : l.segments)
                if (std::count(b.bars.columns.begin(), b.bars.columns.end(), s.element) && std::abs(b.m.point3d(b.m.elements().at(s.element).start).y) < 1e-6) low += l.value * (s.b - s.a);
    EXPECT_NEAR(low, along->walls.front * along->wallPressure * 12 * 4, 0.01 * low);
    // Sem os pilares no modelo, essa parte da parede não entra.
    p.under = TrussRoofPlan::Under::Supports;
    const auto bare = actions::computeShedWind(Built(p).m, [&] { auto w = settings; w.shed.below = 4; return w; }());
    ASSERT_TRUE(bare.errors.empty());
    const auto same = std::find_if(bare.cases.begin(), bare.cases.end(), [](const auto& c) { return c.direction == 2; });
    EXPECT_NEAR(same->wallPressure, along->wallPressure, 1e-9);
    EXPECT_NEAR(same->total[0][1], (along->walls.front - along->walls.back) * along->wallPressure * (12 * 0.6 + 12 * 0.6 / 2), 0.01 * expected);
}

namespace {
// Pilar de aço em pé, engastado embaixo e solto em cima, com carga no topo.
struct Post {
    model::StructuralModel m;
    int bar = 0;
    solver::Options options;
    Post(double load, double height) {
        int steel = 0, section = 0, a = 0, b = 0;
        for (const auto& item : model::presetMaterials())
            if (item.name.find("A36") != std::string::npos) EXPECT_FALSE(m.putMaterial(item, &steel));
        for (const auto& s : model::presetSections())
            if (s.name == "HP 250 x 62,0") EXPECT_FALSE(m.putSection(s, &section));
        EXPECT_FALSE(m.addNode3d({0, 1, 0}, false, &a));
        EXPECT_FALSE(m.addNode3d({0, 1, height}, false, &b));
        EXPECT_FALSE(m.addElement(a, b, &bar));
        EXPECT_FALSE(m.assign({bar}, steel, section));
        EXPECT_FALSE(m.setSupport(a, model::kFixed3d));
        model::Load l;
        l.type = model::LoadType::PointForce, l.value = -load, l.direction = model::LoadDirection::Y;
        EXPECT_FALSE(m.addLoadOnNode(l, b));
        options.selfWeight = false, options.combinations.enabled = true;
    }
};
}

// O pilar em balanço: a conta da barra supõe K = 1; a flambagem do conjunto descobre o comprimento equivalente de 2 L.
TEST(WholeBuckling, CantileverColumnGetsTwiceItsHeight) {
    const double L = 5, load = 400e3;
    Post post(load, L);
    const auto all = solver::analyzeCombinations(post.m, post.options);
    const auto p = *metal::profileOf(post.m.sections().begin()->second);
    const double critical = std::pow(std::numbers::pi / (2 * L), 2) * metal::kModulus * p.iy;
    std::vector<concrete::LoadCase<solver::Results3d>> cases;
    for (int i : all.ultimate()) {
        const auto& r = all.analyses[static_cast<std::size_t>(i)].spatial;
        ASSERT_TRUE(r);
        ASSERT_TRUE(r->lean);
        ASSERT_EQ(r->lean->bars.size(), 1u);
        EXPECT_NEAR(r->lean->bars.front().critical, critical, 0.01 * critical);
        cases.push_back({&*r, 1, all.list[static_cast<std::size_t>(i)].name()});
    }
    ASSERT_FALSE(cases.empty());
    const auto designs = metal::designMembers(post.m, cases, {});
    ASSERT_EQ(designs.size(), 1u);
    const auto whole = std::find_if(designs[0].checks.begin(), designs[0].checks.end(), [](const auto& c) { return c.name == "Flambagem do conjunto"; });
    ASSERT_NE(whole, designs[0].checks.end());
    const auto capacity = metal::compression(p, {250e6, 400e6}, L, 2 * L, L);
    EXPECT_NEAR(whole->demand, 1.4 * load, 1);
    EXPECT_NEAR(whole->capacity, capacity.value, 0.02 * capacity.value);
    // Com pouca carga, o fator é alto e nada muda.
    Post light(20e3, L);
    for (const auto& a : solver::analyzeCombinations(light.m, light.options).analyses)
        EXPECT_FALSE(a.spatial && a.spatial->lean);
}

// O contravento só à tração afrouxa quando comprimido: não entra na flambagem do conjunto. A mesma barra, sem essa marca, entra.
TEST(WholeBuckling, SlackTiesDoNotCount) {
    const auto lean = [](bool tie) {
        Post post(400e3, 5);
        auto rules = post.m.elements().at(post.bar).steel;
        rules.tie = tie;
        post.m.setSteelRules(post.bar, rules);
        const auto all = solver::analyzeCombinations(post.m, post.options);
        return std::any_of(all.analyses.begin(), all.analyses.end(), [](const auto& a) { return a.spatial && a.spatial->lean; });
    };
    EXPECT_TRUE(lean(false));
    EXPECT_FALSE(lean(true));
}

TEST(WholeBuckling, QuickModesMatchTheFullOnes) {
    const int n = 300;
    std::vector<Eigen::Triplet<double>> k, b;
    std::vector<int> free;
    for (int i = 0; i < n; ++i) {
        k.emplace_back(i, i, 2 + 0.01 * i), b.emplace_back(i, i, 1.0 / (1 + i % 17));
        if (i) k.emplace_back(i, i - 1, -1), k.emplace_back(i - 1, i, -1);
        free.push_back(i);
    }
    Eigen::SparseMatrix<double> K(n, n), B(n, n);
    K.setFromTriplets(k.begin(), k.end()), B.setFromTriplets(b.begin(), b.end());
    const solver::detail::ModeSolver solver(K, free);
    const auto full = solver.largest(B, 2), quick = solver.largest(B, 2, 0.003), once = solver::detail::largestModes(K, B, free, 2);
    ASSERT_TRUE(full && quick && once);
    ASSERT_EQ(quick->size(), 2u);
    EXPECT_NEAR(quick->front().mu, full->front().mu, 0.005 * full->front().mu);
    EXPECT_DOUBLE_EQ(once->front().mu, full->front().mu);
}

// ---------------------------------------------------------------- apoio da tesoura

namespace {
struct Seated {
    TrussRoofPlan plan;
    std::unique_ptr<Built> roof;
    std::shared_ptr<solver::Results3d> results;
    std::unique_ptr<joints::Ends> ends;
    double factor;
    Seated(TrussRoofPlan::Under under, double times) : factor(times) {
        plan.under = under, plan.columnB = 0.30;
        roof = std::make_unique<Built>(plan);
        const auto r = solver::analyze(roof->m, {});
        EXPECT_TRUE(r.spatial);
        results = std::make_shared<solver::Results3d>(*r.spatial);
        ends = std::make_unique<joints::Ends>(roof->m, std::vector<concrete::LoadCase<solver::Results3d>>{{results.get(), times, "C1"}});
    }
    model::Joint joint() const {
        for (const auto& j : joints::proposeJoints(roof->m))
            if (j.kind == model::JointKind::Seat) return j;
        ADD_FAILURE() << "sem apoio";
        return {};
    }
    joints::JointDesign design(const model::Joint& j) const { return joints::designJoint(roof->m, j, *ends); }
};
}

TEST(TrussSeat, PlateAnchorsAndConcreteByHand) {
    // De cabeça para baixo (fator negativo), a carga do telhado vira arrancamento.
    const Seated up(TrussRoofPlan::Under::Supports, -1.4), down(TrussRoofPlan::Under::Supports, 1.4);
    auto j = up.joint();
    j.outside = true, j.anchors = 2, j.anchorSize = 1, j.offset = 0.030, j.edge = 0.030, j.plate = 0.0125, j.blockX = 0.40, j.anchorShear = true, j.height = 0.20, j.width = 0;
    double reaction = 0, sideways = 0;
    for (const auto& r : up.results->reactions)
        if (r.node == j.node) reaction = 1.4 * r.value[2], sideways = 1.4 * std::hypot(r.value[0], r.value[1]);
    ASSERT_GT(reaction, 1e3);
    const auto d = up.design(j);
    ASSERT_TRUE(d.errors.empty()) << d.errors.front();
    // O binário da força horizontal, do eixo do banzo até embaixo da chapa, também puxa.
    const auto chord = sections::propertiesOf(metal::cold::foldedOf(*metal::profileOf(up.roof->m.sections().at(up.roof->m.elements().at(up.roof->bars.bottom[0]).section))));
    const double each = reaction / 2 + sideways * (chord.centre + 0.0125) / (0.20 - 0.030), diameter = 0.0159, area = std::numbers::pi * diameter * diameter / 4;
    ASSERT_TRUE(find(d, "Chumbadores, tração"));
    EXPECT_NEAR(find(d, "Chumbadores, tração")->demand, each, 0.02 * each);
    EXPECT_NEAR(find(d, "Chumbadores, tração")->capacity, std::min(area * 250e6 / 1.10, 0.75 * area * 400e6 / 1.35), 1);
    // A chapa em balanço do banzo ao chumbador, numa largura de duas vezes o balanço.
    EXPECT_NEAR(find(d, "espessura pela tração")->demand, std::sqrt(4 * each * 0.030 * 1.10 / (250e6 * 0.060)), 2e-4);
    EXPECT_FALSE(find(d, "Concreto sob a chapa"));
    const auto pressed = down.design(j);
    const auto* concrete = find(pressed, "Concreto sob a chapa");
    ASSERT_TRUE(concrete);
    EXPECT_NEAR(concrete->demand, reaction, 0.02 * reaction);
    EXPECT_FALSE(find(pressed, "arrancamento do cone"));
    // A armadura do pilar no lugar do cone.
    j.blockSteel = true;
    EXPECT_TRUE(find(d, "arrancamento do cone"));
    EXPECT_FALSE(find(up.design(j), "arrancamento do cone"));
    EXPECT_EQ(d.views.size(), 2u);
    EXPECT_EQ(d.bolts, 2);
}

TEST(TrussSeat, ProposedOnTheColumnItFindsAndSuggested) {
    const Seated s(TrussRoofPlan::Under::Concrete, 1.4);
    auto j = s.joint();
    EXPECT_NEAR(j.blockX, 0.30, 1e-9);
    EXPECT_NEAR(j.blockY, 0.40, 1e-9);
    EXPECT_NEAR(j.fck, 25e6, 1);
    ASSERT_TRUE(joints::suggestJoint(s.roof->m, j, *s.ends));
    const auto d = s.design(j);
    EXPECT_TRUE(d.ok()) << (d.failures.empty() ? "" : d.failures.front());
    // Convive com o nó soldado no mesmo nó, e um só de cada.
    auto m = s.roof->m;
    model::Joint truss;
    truss.kind = model::JointKind::Truss, truss.node = j.node;
    ASSERT_FALSE(m.putJoint(truss));
    ASSERT_FALSE(m.putJoint(j));
    EXPECT_TRUE(m.putJoint(j));
    persistence::Project p;
    p.model = m;
    p.wind.shed.on = true, p.wind.shed.below = 3.5;
    const auto json = persistence::toJson(p);
    EXPECT_NE(json.find("\"27.0\""), std::string::npos);
    const auto back = persistence::fromJson(json);
    EXPECT_TRUE(back.model == p.model);
    EXPECT_EQ(back.wind.shed.below, 3.5);
    // Onde não há pilar nem apoio, diz.
    j.node = s.roof->m.elements().at(s.roof->bars.bottom[3]).end;
    EXPECT_FALSE(s.design(j).errors.empty());
    // Chapa que não cabe no pilar.
    j = s.joint();
    j.blockX = 0.12;
    EXPECT_FALSE(s.design(j).ok());
}

TEST(TrussSeat, RandomMeasuresNeverBreakTheRules) {
    const Seated a(TrussRoofPlan::Under::Concrete, 1.4), b(TrussRoofPlan::Under::Concrete, -1.4);
    unsigned seed = 11;
    const auto random = [&seed](double low, double high) {
        seed = seed * 1664525u + 1013904223u;
        return low + (high - low) * (seed >> 8) / 16777216.0;
    };
    int valid = 0, approved = 0;
    for (const auto* s : {&a, &b}) {
        auto base = s->joint();
        ASSERT_TRUE(joints::suggestJoint(s->roof->m, base, *s->ends));
        const joints::Ends twice(s->roof->m, std::vector<concrete::LoadCase<solver::Results3d>>{{s->results.get(), 2 * s->factor, "C1"}});
        for (int i = 0; i < 500; ++i) {
            auto j = base;
            for (auto& field : joints::fieldsOf(j)) {
                if (random(0, 1) < 0.7) continue;
                if (auto* const* flag = std::get_if<bool*>(&field.at)) **flag = random(0, 1) < 0.5;
                else if (auto* const* choice = std::get_if<int*>(&field.at)) **choice = field.choices.empty() ? static_cast<int>(random(0, 7)) : static_cast<int>(random(0, static_cast<double>(field.choices.size()) - 0.001));
                else if (double& v = **std::get_if<double*>(&field.at); v > 0) v *= std::exp(random(-0.4, 0.4));
                else v = random(0, 0.3);
            }
            const auto d = s->design(j);
            if (!d.errors.empty()) continue;
            ++valid;
            ASSERT_TRUE(std::isfinite(d.mass) && d.mass > 0) << i;
            for (const auto& c : d.checks) ASSERT_TRUE(std::isfinite(c.demand) && std::isfinite(c.capacity) && std::isfinite(c.ratio) && c.ratio >= 0) << i << " " << c.name;
            for (const auto& q : d.blocks)
                for (const auto& at : q.outline) ASSERT_TRUE(std::isfinite(at.x + at.y + at.z)) << i;
            ASSERT_EQ(d.ok(), joints::designJoint(s->roof->m, j, *s->ends, true).ok()) << i;
            if (!d.ok()) continue;
            ++approved;
            if (j.anchorShear) {
                EXPECT_GE(joints::designJoint(s->roof->m, j, twice).ratio, d.ratio - 1e-9) << i;
            }
        }
    }
    std::cout << "[apoio de tesoura] " << valid << " calculados, " << approved << " atendem\n";
    EXPECT_GT(valid, 400);
    EXPECT_GT(approved, 60);
}

// O pilar de concreto embaixo da tesoura é detalhado: o montante de aço em cima dele não o leva junto, e as barras dele não
// precisam entrar no banzo.
TEST(TrussRoof, ConcreteColumnUnderSteelIsDetailed) {
    TrussRoofPlan p;
    p.under = TrussRoofPlan::Under::Concrete;
    const Built b(p);
    std::vector<int> skipped;
    std::string why;
    const auto list = sizing::toDetail(b.m, &skipped, &why);
    ASSERT_EQ(list.size(), 8u) << why;
    for (const auto& d : list) {
        EXPECT_TRUE(d.column);
        ASSERT_EQ(d.elements.size(), 1u);
        EXPECT_TRUE(std::count(b.bars.columns.begin(), b.bars.columns.end(), d.elements.front()));
    }
}
