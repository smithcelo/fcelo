// Fechamento lateral: longarinas, correntes e portão no montador; vento em cada uma; suporte chumbado no pilar de concreto.
#include "core/actions/ShedWind.h"
#include "core/building/TrussRoof.h"
#include "core/concrete/Column.h"
#include "core/joints/Fields.h"
#include "core/joints/JointDesign.h"
#include "core/joints/Parts.h"
#include "core/solver/Solver.h"
#include "core/solver/Spatial.h"
#include "core/steel/Fabrication.h"
#include "persistence/ProjectSerializer.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <numbers>

using namespace viga;
using building::TrussRoofPlan;
using model::Action;
using model::LoadDirection;
using Under = TrussRoofPlan::Under;
using Gates = TrussRoofPlan::Gates;

namespace {
struct Built {
    model::StructuralModel m;
    building::TrussRoofBars bars;
    explicit Built(const TrussRoofPlan& p) { EXPECT_EQ(building::buildTrussRoof(m, p, &bars), ""); }
};
TrussRoofPlan closed() {  // 12 × 15 m, apoio a 4 m, longarinas em 0,77, 2,31 e 3,85 m
    TrussRoofPlan p;
    p.under = Under::Concrete, p.columnB = 0.30, p.cladding = true, p.gablePosts = 1;
    return p;
}
actions::WindSettings blowing(const TrussRoofPlan& p) {
    actions::WindSettings w;
    w.shed.on = true, w.shed.openings = actions::ShedSettings::Openings::Given, w.shed.given = {0, 0};
    for (int end : {0, 1})
        if (p.gated(end)) w.shed.gates.push_back({2 + end, p.x + p.gateNodes()[0] * p.panel(), p.x + p.gateNodes()[1] * p.panel(), p.gateHeight});
    return w;
}
const actions::ShedCase& caseOf(const actions::ShedWind& w, std::size_t direction) {
    for (const auto& c : w.cases)
        if (c.direction == direction) return c;
    throw std::runtime_error("sentido");
}
// Força do vento +Y numa barra.
double along(const model::StructuralModel& m, int bar) {
    double out = 0;
    for (const auto& [id, l] : m.loads())
        if (l.action == Action::WindYPlus && l.direction == LoadDirection::Depth)
            for (const auto& s : l.segments)
                if (s.element == bar) out += l.value * (s.b - s.a);
    return out;
}
const joints::Check* find(const joints::JointDesign& d, const std::string& name) {
    for (const auto& c : d.checks)
        if (c.name.find(name) != std::string::npos) return &c;
    return nullptr;
}
}

TEST(Cladding, RowsHangersAndLoads) {
    auto p = closed();
    EXPECT_EQ(p.girtRows(), (std::vector<double>{0.77, 2.31, 3.85})) << "a de baixo a meia distância do chão";
    const Built b(p), open([&] { auto q = p; q.cladding = false; return q; }());
    // Lados: 3 alturas × 3 vãos × 2; oitões: 3 × 2 × 2; todas passam de 4 m e são partidas pela corrente.
    EXPECT_EQ(b.bars.girts.size(), 2u * (18 + 12));
    EXPECT_EQ(b.bars.hangers.size(), 3u * (6 + 4)) << "entre as três alturas e daí à terça ou à tesoura";
    EXPECT_TRUE(open.bars.girts.empty());
    double weight = 0;
    for (const auto& [id, l] : b.m.loads())
        if (l.action == Action::Permanent)
            for (const auto& s : l.segments)
                if (std::count(b.bars.girts.begin(), b.bars.girts.end(), s.element)) weight += l.value * (s.b - s.a);
    // A parede toda: 30 m × 4,60 m dos lados e 24 m × 4,90 m dos oitões, em média.
    EXPECT_NEAR(weight, -100 * (30 * 4.6 + 24 * 4.9), 0.01 * 100 * 255);
    for (int id : b.bars.girts) {
        const auto axes = solver::localAxes(b.m, id);
        const auto at = b.m.point3d(b.m.elements().at(id).start), to = b.m.point3d(b.m.elements().at(id).end);
        const double outward = std::abs(at.x - to.x) < 1e-6 ? axes.y.x * (at.x > 6 ? 1 : -1) : axes.y.y * (at.y > 7 ? 1 : -1);
        EXPECT_NEAR(outward, 1, 1e-6) << "a mesa de cima do cálculo é a de fora, com a telha";
        EXPECT_TRUE(joints::isGirt(b.m, id));
    }
    const auto r = solver::analyze(b.m, {});
    ASSERT_TRUE(r.spatial) << (r.errors.empty() ? "" : r.errors.front());
}

TEST(Cladding, EachGirtTakesItsStripOfWind) {
    const auto p = closed();
    const Built b(p);
    const auto wind = actions::computeShedWind(b.m, blowing(p));
    ASSERT_TRUE(wind.errors.empty()) << wind.errors.front();
    EXPECT_EQ(wind.wallBars, "longarinas e pilares");
    auto m = b.m;
    actions::applyShedWind(m, wind);
    const auto& c = caseOf(wind, 2);
    const double q = c.walls.front * c.wallPressure;
    double gable = 0;
    for (int id : b.bars.girts) {
        const auto at = m.point3d(m.elements().at(id).start), to = m.point3d(m.elements().at(id).end);
        if (std::max(at.y, to.y) > 1e-6) continue;
        // 1,54 m de parede para as duas de baixo; a de cima, de 3,08 m ao pé da tesoura.
        EXPECT_NEAR(along(m, id), q * std::abs(at.x - to.x) * (at.z > 3 ? 0.92 : 1.54), 2) << at.z;
        gable += along(m, id);
    }
    EXPECT_NEAR(gable, q * 12 * 4, 5);
    for (const auto* list : {&b.bars.columns, &b.bars.gables})
        for (int id : *list) EXPECT_NEAR(along(m, id), std::abs(m.point3d(m.elements().at(id).start).y - 7.5) > 7 ? 0 : along(m, id), 1e-6) << "no oitão, o pilar só recebe pela longarina";
    // O total é o da parede sem longarinas; o montante da ponta não leva mais o vento dos lados.
    const auto bare = actions::computeShedWind(Built([&] { auto o = p; o.cladding = false; return o; }()).m, blowing(p));
    for (std::size_t d : {0u, 2u}) {
        EXPECT_NEAR(caseOf(bare, d).total[0][0], caseOf(wind, d).total[0][0], 20);
        EXPECT_NEAR(caseOf(bare, d).total[0][1], caseOf(wind, d).total[0][1], 20);
    }
    for (const auto& l : wind.loads)
        if (l.action == Action::WindXPlus && l.direction == LoadDirection::X)
            for (const auto& s : l.segments) EXPECT_FALSE(std::count(b.bars.posts.begin(), b.bars.posts.end(), s.element)) << s.element;
}

TEST(Cladding, WithEavesTheWallIsStillTheWall) {
    auto p = closed();
    p.eave = 0.8, p.verge = 0.8;
    const auto with = actions::computeShedWind(Built(p).m, blowing(p));
    ASSERT_TRUE(with.errors.empty());
    EXPECT_EQ(with.wallBars, "longarinas e pilares");
    p.cladding = false;
    const auto bare = actions::computeShedWind(Built(p).m, blowing(p));
    EXPECT_NEAR(caseOf(with, 0).total[0][0], caseOf(bare, 0).total[0][0], 20) << "a terça no balanço do beiral não leva parede";
}

TEST(Gate, JambsTakeTheClosedGateAndNothingElseIsLost) {
    auto p = closed();
    p.gates = Gates::First, p.gateWidth = 4, p.gateHeight = 3.2;
    EXPECT_EQ(p.gateNodes(), (std::array<int, 2>{2, 6})) << "4,5 m de eixo a eixo dariam 4,2 livres, mas os nós de 1,5 m só deixam 3 ou 6 m";
    EXPECT_EQ(p.gableNodes(0), (std::vector<int>{2, 6}));
    EXPECT_EQ(p.gableNodes(1), (std::vector<int>{4})) << "a outra ponta fica como estava";
    const Built b(p);
    const auto wind = actions::computeShedWind(b.m, blowing(p));
    ASSERT_TRUE(wind.errors.empty()) << wind.errors.front();
    EXPECT_EQ(wind.wallBars, "longarinas e pilares");
    auto m = b.m;
    actions::applyShedWind(m, wind);
    const auto& c = caseOf(wind, 2);
    const double q = c.walls.front * c.wallPressure;
    double jambs = 0, girts = 0;
    int inside = 0;
    for (int id : b.bars.gables)
        if (m.point3d(m.elements().at(id).start).y < 1e-6) jambs += along(m, id);
    for (int id : b.bars.girts) {
        const auto at = m.point3d(m.elements().at(id).start), to = m.point3d(m.elements().at(id).end);
        if (std::max(at.y, to.y) > 1e-6) continue;
        girts += along(m, id);
        const double mid = (at.x + to.x) / 2;
        if (mid > 3 && mid < 9) {
            EXPECT_GE(at.z, 3.2 - 1e-9) << "nada atravessa o portão";
            ++inside;
        }
    }
    EXPECT_EQ(inside, 4) << "a verga e a de cima, cada uma partida pela corrente";
    EXPECT_NEAR(jambs, q * 6 * 3.2, 5);
    EXPECT_NEAR(jambs + girts, q * 12 * 4, 10);
    // Vai e volta do arquivo, que passa a pedir a versão nova.
    persistence::Project project;
    project.model = b.m, project.wind = blowing(p);
    const auto json = persistence::toJson(project);
    EXPECT_NE(json.find("\"28.0\""), std::string::npos);
    EXPECT_TRUE(persistence::fromJson(json).wind == project.wind);
}

TEST(Gate, WrongMeasuresAreRefused) {
    const auto said = [](auto change, const char* word) {
        auto p = closed();
        p.gates = Gates::Both;
        change(p);
        const auto list = building::trussRoofProblems(p);
        ASSERT_FALSE(list.empty()) << word;
        EXPECT_NE(list.front().find(word), std::string::npos) << list.front();
    };
    said([](auto& p) { p.gateWidth = 10; }, "largo demais");
    said([](auto& p) { p.gateHeight = 3.9; }, "30 cm abaixo");
    said([](auto& p) { p.gateHeight = 1; }, "1,80 m");
    said([](auto& p) { p.girtGap = 4; }, "longarinas");
    EXPECT_TRUE(building::trussRoofProblems(closed()).empty());
}

// A longarina não trava o pilar de concreto: o comprimento de flambagem é o do chão ao apoio, e a armadura é uma só.
TEST(Cladding, GirtsDoNotBraceTheColumn) {
    const auto p = closed();
    const Built b(p), open([&] { auto q = p; q.cladding = false; return q; }());
    const auto designOf = [](const Built& one) {
        const auto r = solver::analyze(one.m, {});
        EXPECT_TRUE(r.spatial);
        concrete::BeamDetail detail;
        detail.column = true, detail.elements = concrete::columnThrough(one.m, one.bars.columns.front());
        return concrete::designColumn(one.m, std::vector<concrete::LoadCase<solver::Results3d>>{{&*r.spatial, 1.4, "C1"}}, detail);
    };
    const auto split = designOf(b), whole = designOf(open);
    ASSERT_TRUE(split.errors.empty()) << split.errors.front();
    ASSERT_EQ(whole.lances.size(), 1u);
    ASSERT_EQ(split.lances.size(), 1u);
    EXPECT_NEAR(split.lances[0].le, whole.lances[0].le, 1e-9);
    EXPECT_NEAR(split.lances[0].le, 4, 1e-9);
    EXPECT_EQ(b.m.elementNames(concrete::columnThrough(b.m, b.bars.columns.front())), b.m.elementName(b.bars.columns[0]) + " a " + b.m.elementName(b.bars.columns[3]));
}

TEST(GirtJoint, AnchorsAndPlateByHand) {
    // Uma longarina solta no canto, com sucção conhecida.
    const auto p = closed();
    Built b(p);
    const auto wind = actions::computeShedWind(b.m, blowing(p));
    actions::applyShedWind(b.m, wind);
    model::Joint joint;
    for (const auto& j : joints::proposeJoints(b.m))
        if (j.kind == model::JointKind::Girt && std::abs(b.m.point3d(j.node).z - 2.31) < 1e-6 && std::abs(b.m.point3d(j.node).x) < 1e-6 && std::abs(b.m.point3d(j.node).y - 5) < 1e-6) joint = j;
    ASSERT_GT(joint.node, 0) << "um suporte por pilar e altura";
    EXPECT_NEAR(joint.offset, 0.030, 1e-9);
    solver::Options options;
    const auto r = solver::analyze(b.m, options);
    ASSERT_TRUE(r.spatial);
    const joints::Ends ends(b.m, std::vector<concrete::LoadCase<solver::Results3d>>{{&*r.spatial, 1.0, "C1"}});
    joint.anchors = 2, joint.anchorSize = 1, joint.gauge = 0.12, joint.webPlate = 0.0095, joint.embedment = 0.20, joint.plate = 0.0063, joint.rows = 2, joint.pitch = 0.1;
    const auto d = joints::designJoint(b.m, joint, ends);
    ASSERT_TRUE(d.errors.empty()) << d.errors.front();
    ASSERT_EQ(d.bars.size(), 3u) << "as duas longarinas e o pilar";
    // As forças das duas pontas, para fora e para baixo, nos chumbadores: acima e abaixo do suporte.
    double out = 0, down = 0, pull = 0, uneven = 0;
    for (int k = 0; k < 2; ++k) {
        const auto axes = solver::localAxes(b.m, d.bars[static_cast<std::size_t>(k)]);
        const auto& e = ends.at(d.bars[static_cast<std::size_t>(k)], joint.node).front();
        const double sign = b.m.elements().at(d.bars[static_cast<std::size_t>(k)]).start == joint.node ? 1 : -1;
        const auto along3 = [&](auto pick) { return sign * (pick(axes.x) * e.n - pick(axes.y) * e.vy - pick(axes.z) * e.vz); };
        const double here = -along3([](const model::Point3& v) { return v.x; });
        out += here, uneven += (k ? -1 : 1) * here;
        down += -along3([](const model::Point3& v) { return v.z; });
        pull += along3([](const model::Point3& v) { return v.y; });
    }
    const double diameter = 0.0159, area = std::numbers::pi * diameter * diameter / 4;
    const auto* tension = find(d, "Chumbadores, tração");
    ASSERT_TRUE(tension);
    EXPECT_NEAR(tension->capacity, std::min(area * 250e6 / 1.10, 0.75 * area * 400e6 / 1.35), 1);
    const double lever = 0.030 + 0.075 + 0.0095, margin = 0.025, wide = std::max(2 * (0.005 + 0.025) + 2 * 0.025 + 0.010, 0.100);
    const double each = std::max(out, 0.0) / 2 + std::abs(down) * lever / (0.9 * (0.12 + margin)) + (std::abs(pull) * lever + std::abs(uneven) * (0.005 + joint.edge)) / (0.9 * wide / 2) / 2;
    EXPECT_NEAR(tension->demand, each, 0.01 * each + 5);
    const auto* cut = find(d, "Chumbadores, corte");
    ASSERT_TRUE(cut);
    EXPECT_NEAR(cut->demand, std::hypot(down, pull) / 2, 0.02 * std::abs(down) + 5);
    EXPECT_TRUE(find(d, "arrancamento do cone"));
    EXPECT_EQ(d.views.size(), 2u);
    // Porca sem lugar, chumbador além do pilar e chapa maior que a face são recusados.
    for (const auto& [change, word] : std::vector<std::pair<std::function<void(model::Joint&)>, std::string>>{
             {[](auto& j) { j.offset = 0.010; }, "porca"}, {[](auto& j) { j.embedment = 0.38; }, "dentro do pilar"}, {[](auto& j) { j.width = 0.35; }, "mais larga"}, {[](auto& j) { j.anchors = 6; }, "2 ou 4"}}) {
        auto j = joint;
        change(j);
        const auto bad = joints::designJoint(b.m, j, ends);
        EXPECT_TRUE(std::any_of(bad.failures.begin(), bad.failures.end(), [&, w = word](const std::string& f) { return f.find(w) != std::string::npos; })) << word;
    }
    // A sugestão passa, e os campos da janela vão e voltam do arquivo.
    ASSERT_TRUE(joints::suggestJoint(b.m, joint, ends));
    EXPECT_TRUE(joints::designJoint(b.m, joint, ends).ok());
    ASSERT_FALSE(b.m.putJoint(joint));
    persistence::Project project;
    project.model = b.m;
    EXPECT_TRUE(persistence::fromJson(persistence::toJson(project)).model == b.m);
    // Terça deitada como longarina e viga sem pilar não servem.
    auto wrong = joint;
    wrong.bar = b.bars.purlins.front(), wrong.node = b.m.elements().at(wrong.bar).start;
    EXPECT_FALSE(joints::designJoint(b.m, wrong, ends).errors.empty());
}

TEST(GirtJoint, RandomMeasuresNeverBreakTheRules) {
    const auto p = closed();
    Built b(p);
    actions::applyShedWind(b.m, actions::computeShedWind(b.m, blowing(p)));
    solver::Options options;
    options.combinations.enabled = true;
    const auto r = solver::analyze(b.m, options);
    ASSERT_TRUE(r.spatial);
    const auto endsBy = [&](double factor) { return joints::Ends(b.m, std::vector<concrete::LoadCase<solver::Results3d>>{{&*r.spatial, factor, "C1"}}); };
    const auto one = endsBy(1.4), two = endsBy(2.8);
    std::vector<model::Joint> base;
    for (auto j : joints::proposeJoints(b.m))
        if (j.kind == model::JointKind::Girt && base.size() < 6) {
            EXPECT_TRUE(joints::suggestJoint(b.m, j, one));
            base.push_back(j);
        }
    unsigned seed = 77;
    const auto random = [&seed](double low, double high) {
        seed = seed * 1664525u + 1013904223u;
        return low + (high - low) * (seed >> 8) / 16777216.0;
    };
    int valid = 0, approved = 0;
    for (int i = 0; i < 1500; ++i) {
        auto j = base[static_cast<std::size_t>(random(0, static_cast<double>(base.size()) - 0.001))];
        for (auto& field : joints::fieldsOf(j)) {
            if (random(0, 1) < 0.8) continue;
            if (auto* const* flag = std::get_if<bool*>(&field.at)) **flag = random(0, 1) < 0.5;
            else if (auto* const* choice = std::get_if<int*>(&field.at)) **choice = field.choices.empty() ? static_cast<int>(random(0, 9)) : static_cast<int>(random(0, static_cast<double>(field.choices.size()) - 0.001));
            else if (double& v = **std::get_if<double*>(&field.at); v > 0) v *= std::exp(random(-0.5, 0.5));
            else v = random(0, 0.3);
        }
        const auto d = joints::designJoint(b.m, j, one);
        if (!d.errors.empty()) continue;
        ++valid;
        ASSERT_TRUE(std::isfinite(d.mass) && d.mass > 0) << i;
        for (const auto& c : d.checks) ASSERT_TRUE(std::isfinite(c.demand) && std::isfinite(c.capacity) && std::isfinite(c.ratio) && c.ratio >= 0) << i << " " << c.name;
        for (const auto& q : d.blocks)
            for (const auto& at : q.outline) ASSERT_TRUE(std::isfinite(at.x + at.y + at.z)) << i;
        ASSERT_EQ(d.ok(), joints::designJoint(b.m, j, one, true).ok()) << i;
        if (!d.ok()) continue;
        ++approved;
        EXPECT_GE(joints::designJoint(b.m, j, two).ratio, d.ratio - 1e-9) << i;
    }
    EXPECT_GT(valid, 1000);
    EXPECT_GT(approved, 200);
}

TEST(GirtJoint, FacesAreFlushOutside) {
    // Oitão: cantos com 30 cm e o do meio com 40 cm atravessados à parede. A longarina fica no mesmo plano.
    const Built b(closed());
    std::map<long, double> outer;
    int seen = 0;
    for (const auto& j : joints::proposeJoints(b.m)) {
        if (j.kind != model::JointKind::Girt) continue;
        const auto at = b.m.point3d(j.node);
        const auto to = b.m.point3d(b.m.elements().at(j.bar).start), from = b.m.point3d(b.m.elements().at(j.bar).end);
        if (at.y > 1e-6 || std::abs(to.y - from.y) > 1e-6) continue;
        ++seen;
        EXPECT_NEAR(j.offset, std::abs(at.x - 6) < 1e-6 ? 0.030 : 0.080, 1e-9) << at.x;
    }
    EXPECT_EQ(seen, 9);
}

TEST(Cladding, ShopListsGirtsAndHangers) {
    const auto p = closed();
    Built b(p);
    for (const auto& j : joints::proposeJoints(b.m)) ASSERT_FALSE(b.m.putJoint(j));
    const auto shop = metal::shopOf(b.m, 6, {});
    std::map<std::string, std::pair<int, int>> found;  // marca: quantidade e comprimento
    for (const auto& piece : shop.loose) found[piece.mark] = {piece.total, piece.length};
    EXPECT_EQ(found["LO1"], (std::pair{12, 5990})) << "12 de 6 m nos oitões, inteiras apesar da corrente";
    EXPECT_EQ(found["LO2"], (std::pair{18, 4990}));
    EXPECT_EQ(found["CR1"].second, 1540);
    int hangers = 0;
    for (const auto& [mark, item] : found)
        if (mark.starts_with("CR")) hangers += item.first;
    EXPECT_EQ(hangers, 30);
}
