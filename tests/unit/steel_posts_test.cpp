// Galpão com pilares de aço: montador, tesoura na mesa do pilar, apoio sobre o pilar de oitão, terça na alma, longarinas, base
// com o contravento da parede, quadro do X que só puxa, deslocamento do topo e fabricação.
#include "core/actions/ShedWind.h"
#include "core/building/TrussRoof.h"
#include "core/combinations/Combinations.h"
#include "core/foundations/FootingDesign.h"
#include "core/joints/Fields.h"
#include "core/joints/JointDesign.h"
#include "core/joints/Parts.h"
#include "core/materials/Presets.h"
#include "core/sections/Folded.h"
#include "core/solver/Solver.h"
#include "core/solver/Spatial.h"
#include "core/steel/Bracing.h"
#include "core/steel/ColdFormed.h"
#include "core/steel/Fabrication.h"
#include "core/steel/Member.h"
#include "persistence/ProjectSerializer.h"
#include "visualization/Solids.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <memory>
#include <numbers>
#include <set>

using namespace viga;
using building::TrussRoofPlan;
using model::Joint;
using model::JointKind;
using Under = TrussRoofPlan::Under;
using Results3d = solver::Results3d;

namespace {
TrussRoofPlan plan() {  // 12 × 15 m, apoio a 4 m
    TrussRoofPlan p;
    p.under = Under::Steel, p.gablePosts = 1, p.cladding = true;
    return p;
}
struct Steel {
    model::StructuralModel m;
    building::TrussRoofBars bars;
    std::unique_ptr<Results3d> results;
    std::unique_ptr<joints::Ends> ends;
    explicit Steel(const TrussRoofPlan& p = plan()) { EXPECT_EQ(building::buildTrussRoof(m, p, &bars), ""); }
    // Uma força em cada nó do topo dos pilares do beiral.
    void push(double x, double y) {
        for (int id : bars.columns) {
            const auto& e = m.elements().at(id);
            const int top = m.point3d(e.start).z > m.point3d(e.end).z ? e.start : e.end;
            bool last = true;
            for (int other : m.elementsOf(top)) last = last && !(m.vertical(other) && other != id && m.point3d(m.elements().at(other).end).z + m.point3d(m.elements().at(other).start).z > 2 * m.point3d(top).z);
            if (!last) continue;
            for (const auto& [value, direction] : {std::pair{x, model::LoadDirection::X}, std::pair{y, model::LoadDirection::Depth}}) {
                if (value == 0) continue;
                model::Load l;
                l.type = model::LoadType::PointForce, l.value = value, l.direction = direction, l.action = model::Action::Permanent;
                EXPECT_FALSE(m.addLoadOnNode(l, top));
            }
        }
    }
    void solve(double factor = 1) {
        const auto r = solver::analyze(m, {});
        ASSERT_TRUE(r.spatial) << (r.errors.empty() ? "" : r.errors.front());
        results = std::make_unique<Results3d>(*r.spatial);
        ends = std::make_unique<joints::Ends>(m, std::vector<concrete::LoadCase<Results3d>>{{results.get(), factor, "C1"}});
    }
    int node(double x, double y, double z) const {
        for (const auto& [id, n] : m.nodes()) {
            const auto p = m.point3d(id);
            if (std::hypot(std::hypot(p.x - x, p.y - y), p.z - z) < 1e-3) return id;
        }
        ADD_FAILURE() << x << " " << y << " " << z;
        return 0;
    }
    std::vector<Joint> of(JointKind kind) const {
        std::vector<Joint> out;
        for (const auto& j : joints::proposeJoints(m))
            if (j.kind == kind) out.push_back(j);
        return out;
    }
    Joint at(JointKind kind, int node, int bar = 0) const {
        for (const auto& j : of(kind))
            if (j.node == node && (!bar || j.bar == bar)) return j;
        ADD_FAILURE() << joints::kindName(kind) << " no nó " << node;
        return {};
    }
    joints::JointDesign design(const Joint& j) const { return joints::designJoint(m, j, *ends); }
    metal::Profile profile(int bar) const { return *metal::profileOf(m.sections().at(m.elements().at(bar).section)); }
};
const joints::Check* find(const joints::JointDesign& d, const std::string& name) {
    for (const auto& c : d.checks)
        if (c.name.find(name) != std::string::npos) return &c;
    return nullptr;
}
}

TEST(SteelPosts, BuilderPutsPedestalsColumnsAndWallBracing) {
    const auto p = plan();
    const Steel s(p);
    const double top = p.level + p.end;
    // Oito pilares no beiral, partidos nas três longarinas e no banzo de baixo; um de oitão em cada ponta; pedestal em todos.
    EXPECT_EQ(s.bars.pedestals.size(), 10u);
    EXPECT_EQ(s.bars.columns.size(), 8u * 5);
    EXPECT_EQ(s.bars.gables.size(), 2u * 4);
    for (int id : s.bars.pedestals) {
        EXPECT_FALSE(metal::isSteel(s.m, id));
        EXPECT_NEAR(s.m.length(id), p.pedestalUp, 1e-9);
        EXPECT_TRUE(s.m.supports().count(s.m.elements().at(id).start) || s.m.supports().count(s.m.elements().at(id).end));
    }
    // Pé rotulado: libera no pilar, e não no apoio.
    int hinged = 0;
    for (int id : s.bars.columns) {
        const auto& e = s.m.elements().at(id);
        const auto axes = solver::localAxes(s.m, id);
        EXPECT_GT(std::abs(axes.y.x), 0.999) << "a altura do perfil no vão";
        hinged += (e.releaseStart | e.releaseEnd) != 0;
    }
    EXPECT_EQ(hinged, 8);
    for (int id : s.bars.gables) EXPECT_GT(std::abs(solver::localAxes(s.m, id).y.y), 0.999) << "a do oitão recebe o vento de frente";
    // X das paredes: do pé ao topo, nos dois vãos das pontas e nos dois lados.
    int wall = 0;
    for (int id : s.bars.ties) {
        const auto a = s.m.point3d(s.m.elements().at(id).start), b = s.m.point3d(s.m.elements().at(id).end);
        if (std::abs(a.x - b.x) > 1e-6) continue;
        ++wall;
        EXPECT_NEAR(std::min(a.z, b.z), p.pedestalUp, 1e-9);
        EXPECT_NEAR(std::max(a.z, b.z), top, 1e-9);
    }
    EXPECT_EQ(wall, 8);
    // Sem montante na ponta: quem faz o papel dele é o pilar.
    EXPECT_EQ(s.bars.posts.size(), 4u * (p.panels - 1));
    // Engastado: nenhum pé liberado. Pilar baixo demais é recusado.
    auto fixed = p;
    fixed.feet = TrussRoofPlan::Feet::Fixed;
    for (const Steel f(fixed); int id : f.bars.columns) EXPECT_EQ(f.m.elements().at(id).releaseStart | f.m.elements().at(id).releaseEnd, 0u);
    auto wrong = p;
    wrong.level = 2;
    EXPECT_FALSE(building::trussRoofProblems(wrong).empty());
    // O pedestal aceita sapata.
    EXPECT_EQ(foundations::freeNodes(s.m).size(), 10u);
}

TEST(SteelPosts, PortalPlateWithOneChordByHand) {
    Steel s;
    s.push(8e3, 0);
    s.solve();
    // Banzo de baixo do pórtico do meio, no lado em que ele puxa o pilar.
    int node = 0, chord = 0;
    for (double x : {0.0, 12.0}) {
        const int n = s.node(x, 5, 4);
        for (int id : s.bars.bottom)
            if ((s.m.elements().at(id).start == n || s.m.elements().at(id).end == n) && s.ends->at(id, n).front().n > 5e3) node = n, chord = id;
    }
    ASSERT_GT(node, 0) << "um dos lados precisa puxar";
    auto j = s.at(JointKind::Portal, node);
    j.size = 1, j.plate = 0.0125, j.gauge = 0.100, j.offset = 0.030, j.edge = 0.030, j.weld = 0.003, j.width = 0.160;
    const auto d = s.design(j);
    ASSERT_TRUE(d.errors.empty()) << d.errors.front();
    ASSERT_EQ(d.bars.size(), 2u);
    const auto p = s.profile(chord), c = s.profile(s.bars.columns.front());
    const double centre = sections::propertiesOf(metal::cold::foldedOf(p)).centre;
    const auto& e = s.ends->at(chord, node).front();
    // As fileiras ficam a 30 mm das mesas abertas e da alma; o eixo do banzo não fica no meio delas.
    const double apart = p.bf + 2 * 0.030, below = centre + 0.030, turn = std::hypot(e.vy, e.vz) * (c.d / 2 + 0.0125);
    const double row = std::max(e.n * (1 - below / apart), e.n * below / apart) + turn / apart;
    const auto* pull = find(d, "Parafusos tracionados");
    ASSERT_TRUE(pull);
    EXPECT_NEAR(pull->demand, row / 2, 0.002 * row);
    EXPECT_NEAR(pull->capacity, 0.75 * (std::numbers::pi / 4) * 0.0159 * 0.0159 * 825e6 / 1.35, 0.005 * pull->capacity);
    // Alma do pilar: a faixa que a fileira alcança, entre 1,75 b de um lado e metade da distância do outro.
    const double b = (0.100 - c.tw) / 2, reach = std::min(3.5 * b, 1.75 * b + apart / 2);
    EXPECT_NEAR(find(d, "Alma do pilar, tração")->capacity, reach * c.tw * 345e6 / 1.10, 1);
    // Solda em volta do U, nas duas mesas e na alma: a chapa de frente resiste t fu / 1,55; ao longo, 0,75 t fu / 2. O metal, 0,75 · 0,7 perna fw / 1,65.
    const double around = 2 * p.bf + p.d, across = e.n / around, lengthwise = std::hypot(e.vz / (2 * p.bf), e.vy / p.d);
    EXPECT_NEAR(find(d, "junto à solda")->demand, std::hypot(across * 1.55 / (p.tf * 400e6), lengthwise * 2 / (0.75 * p.tf * 400e6)), 0.01 * find(d, "junto à solda")->demand);
    const auto* weld = find(d, "Solda das barras");
    ASSERT_TRUE(weld) << "chapa de mais de 2,5 mm";
    EXPECT_NEAR(weld->demand * 1000, std::hypot(across, lengthwise), 0.01 * across);
    EXPECT_NEAR(weld->capacity * 1000, 0.6 * 485e6 * 0.003 / std::numbers::sqrt2 / 1.35, 1);
    EXPECT_FALSE(find(d, "entre as barras")) << "uma barra só";
    EXPECT_EQ(d.bolts, 4);
    // O dobro do esforço dobra a força; a sugestão acha uma que passa com ele.
    s.solve(2);
    EXPECT_NEAR(find(s.design(j), "Parafusos tracionados")->demand, row, 0.004 * row);
    ASSERT_TRUE(joints::suggestJoint(s.m, j, *s.ends)) << s.design(j).failures.front();
    EXPECT_TRUE(s.design(j).ok());
}

TEST(SteelPosts, PortalPlateWithChordAndDiagonal) {
    Steel s;
    s.push(12e3, 0);
    s.solve();
    const int node = s.node(0, 5, 4.6);
    auto j = s.at(JointKind::Portal, node);
    j.size = 1, j.plate = 0.016, j.gauge = 0.100, j.offset = 0.030, j.edge = 0.030, j.weld = 0.002;
    const auto d = s.design(j);
    ASSERT_TRUE(d.errors.empty()) << d.errors.front();
    ASSERT_EQ(d.bars.size(), 3u) << "diagonal, banzo e pilar";
    EXPECT_EQ(s.bars.braces.end() == std::find(s.bars.braces.begin(), s.bars.braces.end(), d.bars[0]), false) << "a diagonal que desce vem primeiro";
    const auto *cut = find(d, "Parafusos, corte");
    ASSERT_TRUE(cut);
    // O cortante é a soma do que as duas barras fazem na vertical; a horizontal fica com a tração e o apoio na mesa.
    double up = 0, aside = 0;
    for (int k : {0, 1}) {
        const int bar = d.bars[static_cast<std::size_t>(k)];
        const auto axes = solver::localAxes(s.m, bar);
        const auto& e = s.ends->at(bar, node).front();
        const double sign = s.m.elements().at(bar).start == node ? 1 : -1;
        up += sign * (axes.x.z * e.n - axes.y.z * e.vy - axes.z.z * e.vz), aside += sign * (axes.x.y * e.n - axes.y.y * e.vy - axes.z.y * e.vz);
    }
    EXPECT_NEAR(cut->demand, std::hypot(up, aside) / 4, 1);
    // Barras afastadas pelo menos 10 mm uma da outra na chapa, e a diagonal não anda mais que um quarto da altura do pilar.
    EXPECT_TRUE(std::none_of(d.failures.begin(), d.failures.end(), [](const auto& f) { return f.find("Afastamento") != std::string::npos; }));
    EXPECT_TRUE(find(d, "entre as barras"));
    // Banzo mais largo que a mesa do pilar não serve.
    EXPECT_NEAR(joints::flangeFor(s.m, s.bars.columns), s.profile(s.bars.top.front()).d, 1e-9);
    model::Section slim;
    for (const auto& item : model::presetSections())
        if (item.name == "W 150 x 13,0") slim = item;
    auto thin = s.m;
    auto wide = s.m.sections().at(s.m.elements().at(s.bars.top.front()).section);
    wide.id = 0, wide.name = "U largo", wide.dimensions[0] = 0.200, wide.dimensions[1] = 0.075;
    int own = 0, other = 0;
    ASSERT_FALSE(thin.putSection(slim, &own) || thin.putSection(wide, &other));
    ASSERT_FALSE(thin.assign(s.bars.columns, std::nullopt, own) || thin.assign(s.bars.top, std::nullopt, other));
    const auto bad = joints::designJoint(thin, j, *s.ends);
    EXPECT_TRUE(std::any_of(bad.failures.begin(), bad.failures.end(), [](const auto& f) { return f.find("mesa do pilar só") != std::string::npos; }));
}

TEST(SteelPosts, TrussOverTheGablePostByHand) {
    Steel s;
    for (int id : s.bars.gables) {  // vento no pilar de oitão
        model::Load l;
        l.type = model::LoadType::Distributed, l.value = 3e3, l.direction = model::LoadDirection::Depth, l.action = model::Action::Permanent;
        ASSERT_FALSE(s.m.addLoadOnElement(l, id, 0, s.m.length(id)));
    }
    s.solve();
    const int node = s.node(6, 0, 4);
    auto j = s.at(JointKind::Cap, node);
    j.size = 1, j.plate = 0.0125, j.offset = 0.030, j.edge = 0.030, j.weld = 0.003, j.webWeld = 0.003, j.height = 0.150;
    const auto d = s.design(j);
    ASSERT_TRUE(d.errors.empty()) << d.errors.front();
    // Tudo o que chega ao nó, menos o pilar, desce por ele: a mesma força que o pilar mostra na ponta.
    int post = 0;
    for (int id : s.bars.gables)
        if (s.m.elements().at(id).start == node || s.m.elements().at(id).end == node) post = id;
    const auto& e = s.ends->at(post, node).front();
    const auto p = s.profile(post), chord = s.profile(s.bars.bottom.front());
    const double aside = std::max(p.d, chord.d) / 2 + 0.030, sideways = std::hypot(e.vy, e.vz);
    const auto* cut = find(d, "Parafusos, corte");
    ASSERT_TRUE(cut);
    EXPECT_NEAR(cut->demand, sideways / 2, 0.02 * sideways);
    EXPECT_GT(sideways, 3e3) << "o topo do pilar leva quase metade do vento";
    ASSERT_LT(e.n, 0) << "a tesoura assenta no pilar";
    EXPECT_NEAR(find(d, "Mesas do banzo")->demand, -e.n, 0.02 * -e.n + 5);
    EXPECT_NEAR(find(d, "Mesas do banzo")->capacity, 2 * chord.tf * (p.tw + 4 * 0.0125) * 250e6 / 1.20, 1);
    // Duas chapas até 30 mm além do parafuso.
    const auto plate = std::find_if(d.parts.begin(), d.parts.end(), [](const auto& q) { return q.kind == joints::Part::Kind::Plate; });
    EXPECT_NEAR(plate->mass, 2 * 7850 * 0.150 * 0.0125 * std::ceil(2 * (aside + 0.030) * 200 - 1e-6) / 200, 1e-6);
    // O apoio convive com o nó soldado da tesoura, mas não com outro apoio.
    ASSERT_FALSE(s.m.putJoint(s.at(JointKind::Truss, node)));
    ASSERT_FALSE(s.m.putJoint(j));
    auto again = j;
    again.kind = JointKind::Seat;
    EXPECT_TRUE(s.m.putJoint(again));
    // O pilar acaba embaixo das duas chapas.
    EXPECT_NEAR(joints::seatDrop(s.m, node), sections::propertiesOf(metal::cold::foldedOf(chord)).centre + 2 * 0.0125, 1e-9);
}

TEST(SteelPosts, PurlinOnTheColumnWebByHand) {
    Steel s;
    s.push(0, 8e3);
    s.solve();
    const int node = s.node(0, 5, 4.6);
    const auto fins = [&] {
        std::vector<Joint> out;
        for (const auto& j : s.of(JointKind::Fin))
            if (j.node == node) out.push_back(j);
        return out;
    }();
    ASSERT_EQ(fins.size(), 2u) << "uma de cada lado da alma";
    auto j = fins.front();
    j.size = 0, j.rows = 2, j.columns = 1, j.pitch = 0.100, j.edge = 0.025, j.offset = 0.010, j.plate = 0.0063, j.weld = 0.003;
    const auto d = s.design(j);
    ASSERT_TRUE(d.errors.empty()) << d.errors.front();
    const auto& e = s.ends->at(j.bar, node).front();
    const auto axes = solver::localAxes(s.m, j.bar);
    const auto c = s.profile(d.bars[1]);
    (void)axes;
    // Braço da alma ao parafuso: 10 + 25 mm. O momento vira um par nos dois parafusos, na direção da terça.
    const double arm = 0.035, across = std::abs(e.vy), along = std::abs(e.n), moment = across * arm;
    EXPECT_NEAR(find(d, "Parafusos, corte")->demand, std::hypot(along / 2 + moment / 0.100, across / 2), 0.02 * (along + across));
    const double high = 0.150, beta = 1 - 0.0063 / c.flat;
    EXPECT_NEAR(find(d, "Alma do pilar, flexão")->capacity, 345e6 * c.tw * c.tw / beta * (2 * high / c.flat + 4 * std::sqrt(beta)) / 1.10, 1);
    EXPECT_NEAR(find(d, "Alma do pilar, flexão")->demand, along + 4 * moment / high, 0.02 * along + 5);
    // Ela fica na altura das terças que passam sobre o banzo e para antes da alma.
    ASSERT_FALSE(s.m.putJoint(j));
    const auto chord = s.profile(s.bars.top.front());
    EXPECT_NEAR(joints::purlinLift(s.m, j.bar), sections::propertiesOf(metal::cold::foldedOf(chord)).centre + 0.010 + s.profile(j.bar).d, 1e-9);
    EXPECT_NEAR(joints::purlinCut(s.m, node, j.bar), c.tw / 2 + 0.010, 1e-9);
    const int over = s.bars.purlins[s.bars.purlins.size() / 2], other = s.m.elements().at(over).start;
    ASSERT_TRUE(joints::isPurlin(s.m, over));
    EXPECT_NEAR(joints::purlinCut(s.m, other, over), 0.005, 1e-9) << "nas outras, metade da folga";
}

TEST(SteelPosts, GirtsOnFlangesAndBetweenThem) {
    Steel s;
    s.push(0, 1e3);
    s.solve();
    // No canto chegam duas paredes: a do lado na mesa; a do oitão entre as mesas.
    const int corner = s.node(0, 0, 2.31);
    std::vector<joints::JointDesign> both;
    for (const auto& j : s.of(JointKind::Purlin))
        if (j.node == corner) both.push_back(s.design(j));
    ASSERT_EQ(both.size(), 2u);
    int fitted = 0;
    for (const auto& d : both) {
        EXPECT_TRUE(d.errors.empty());
        EXPECT_NE(d.place.find("longarina"), std::string::npos);
        fitted += std::any_of(d.notes.begin(), d.notes.end(), [](const auto& n) { return n.find("encaixa entre as duas mesas") != std::string::npos; });
    }
    EXPECT_EQ(fitted, 1);
    // Todas as longarinas de uma parede ficam no mesmo plano, apesar das profundidades diferentes dos pilares.
    std::map<std::pair<int, long>, std::set<long>> planes;
    for (const auto& j : s.of(JointKind::Purlin)) {
        if (!joints::isGirt(s.m, j.bar)) continue;
        const auto at = s.m.point3d(j.node);
        const auto out = solver::localAxes(s.m, j.bar).y;
        int post = 0;
        for (int id : s.m.elementsOf(j.node))
            if (s.m.vertical(id) && metal::isSteel(s.m, id)) post = id;
        const auto p = s.profile(post);
        const double face = std::abs(solver::localAxes(s.m, post).y.x * out.x + solver::localAxes(s.m, post).y.y * out.y) > 0.7 ? p.d / 2 : p.bf / 2;
        const bool side = std::abs(out.x) > 0.5;
        planes[{side ? 0 : 1, std::lround(side ? at.x : at.y)}].insert(std::lround((face + j.offset) * 1e5));
    }
    EXPECT_EQ(planes.size(), 4u);
    for (const auto& [wall, set] : planes) EXPECT_EQ(set.size(), 1u);
}

TEST(SteelPosts, BaseTakesTheWallBracing) {
    Steel s;
    s.push(0, 10e3);
    s.solve();
    const int foot = s.node(0, 0, 0.20);
    const auto j = s.at(JointKind::Base, foot);
    EXPECT_FALSE(j.outside) << "pé rotulado: chumbadores entre as mesas";
    EXPECT_NEAR(j.blockX, 0.40, 1e-9);
    EXPECT_NEAR(j.blockY, 0.50, 1e-9) << "o topo do pedestal";
    auto with = j;
    with.anchorShear = true;
    const auto d = s.design(with);
    ASSERT_TRUE(d.errors.empty()) << d.errors.front();
    int column = 0, tie = 0;
    for (int id : s.m.elementsOf(foot)) {
        if (s.m.elements().at(id).steel.tie) tie = id;
        else if (metal::isSteel(s.m, id)) column = id;
    }
    ASSERT_TRUE(column && tie);
    const auto& c = s.ends->at(column, foot).front();
    const auto& t = s.ends->at(tie, foot).front();
    ASSERT_GT(std::abs(t.n), 1e3);
    // A diagonal esticada leva as duas partes; a frouxa, nenhuma.
    const double force = std::max(2 * t.n, 0.0), cosine = 5 / std::hypot(5, 4.4);
    const auto axes = solver::localAxes(s.m, column);
    const double sign = s.m.elements().at(column).start == foot ? 1 : -1, way = s.m.point3d(s.m.elements().at(tie).start).y + s.m.point3d(s.m.elements().at(tie).end).y > 0 ? 1 : -1;
    const double hx = sign * (-axes.y.x * c.vy - axes.z.x * c.vz), hy = sign * (-axes.y.y * c.vy - axes.z.y * c.vz) + way * force * cosine;
    EXPECT_NEAR(find(d, "Chumbadores, corte")->demand, std::hypot(hx, hy) / with.anchors, 0.02 * std::hypot(hx, hy) + 2);
    // Engastada: o momento no eixo fraco entra junto com o do forte, em vez de reprovar.
    auto fixed = plan();
    fixed.feet = TrussRoofPlan::Feet::Fixed;
    Steel f(fixed);
    f.push(10e3, 30e3);
    f.solve();
    auto base = f.at(JointKind::Base, f.node(0, 5, 0.20));
    EXPECT_TRUE(base.outside);
    const auto both = f.design(base);
    EXPECT_TRUE(std::none_of(both.failures.begin(), both.failures.end(), [](const auto& n) { return n.find("só no eixo forte") != std::string::npos; }));
}

TEST(SteelPosts, TheFrameAroundALooseDiagonalByHand) {
    // Um quadro de 5 × 4 m com X: força horizontal H no alto. Com as duas diagonais, metade em cada; só com a esticada, tudo nela.
    model::StructuralModel m;
    int steel = 0, section = 0, angle = 0;
    for (const auto& item : model::presetMaterials())
        if (item.name.find("A572") != std::string::npos) ASSERT_FALSE(m.putMaterial(item, &steel));
    for (const auto& item : model::presetSections()) {
        if (item.name == "W 200 x 46,1") ASSERT_FALSE(m.putSection(item, &section));
        if (item.name == "L 76,2 x 6,4") ASSERT_FALSE(m.putSection(item, &angle));
    }
    int n[4];
    const model::Point3 at[] = {{0, 0, 0}, {0, 5, 0}, {0, 0, 4}, {0, 5, 4}};
    for (int i = 0; i < 4; ++i) ASSERT_FALSE(m.addNode3d(at[i], false, &n[i]));
    const auto bar = [&](int a, int b, int s, bool tie, unsigned foot = model::kReleaseMoment) {
        int id = 0;
        EXPECT_FALSE(m.addElement(n[a], n[b], &id));
        EXPECT_FALSE(m.assign({id}, steel, s));
        EXPECT_FALSE(m.setReleases(id, foot, model::kReleaseMoment));
        auto rules = m.elements().at(id).steel;
        rules.tie = tie;
        m.setSteelRules(id, rules);
        return id;
    };
    const int left = bar(0, 2, section, false, 0), right = bar(1, 3, section, false, 0), strut = bar(2, 3, section, false), up = bar(0, 3, angle, true), down = bar(1, 2, angle, true);
    for (int i : {0, 1}) ASSERT_FALSE(m.setSupport(n[i], model::kFixed3d));
    const auto frame = metal::bracingOf(m);
    EXPECT_EQ(frame.size(), 3u) << "os dois pilares e a escora; embaixo não há barra";
    EXPECT_FALSE(frame.count(up));
    const double diagonal = std::hypot(5, 4), half = 6e3;
    const auto axial = [&](int id) { return id == up ? half : id == down ? -half : 0.0; };
    EXPECT_NEAR(metal::addedPush(frame, left, axial), half * 4 / diagonal, 1e-6);
    EXPECT_NEAR(metal::addedPush(frame, right, axial), half * 4 / diagonal, 1e-6);
    EXPECT_NEAR(metal::addedPush(frame, strut, axial), half * 5 / diagonal, 1e-6);
    // As duas esticadas: nenhuma fica frouxa.
    EXPECT_EQ(metal::addedPush(frame, strut, [&](int id) { return id == up || id == down ? half : 0.0; }), 0);
    // No pé, a esticada puxa o dobro; no outro, nada.
    const auto here = metal::addedPull(m, n[0], axial), there = metal::addedPull(m, n[1], axial);
    EXPECT_NEAR(here.y, half * 5 / diagonal, 1e-6);
    EXPECT_NEAR(there.y, -half * 5 / diagonal, 1e-6) << "a compressão que ela fazia sai";
    // E chega à verificação do pilar e às pontas das ligações.
    model::Load l;
    l.type = model::LoadType::PointForce, l.value = 20e3, l.direction = model::LoadDirection::Depth, l.action = model::Action::Permanent;
    ASSERT_FALSE(m.addLoadOnNode(l, n[2]));
    const auto r = solver::analyze(m, {});
    ASSERT_TRUE(r.spatial) << r.errors.front();
    const std::vector<concrete::LoadCase<Results3d>> cases{{&*r.spatial, 1.0, "C1"}};
    const joints::Ends ends(m, cases);
    // O nó do alto à direita só tem pilar, escora e a diagonal esticada: com ela levando tudo, o pilar segura toda a vertical dela.
    const double whole = 20e3 * diagonal / 5;
    EXPECT_NEAR(2 * ends.at(up, n[3]).front().n, whole, 0.05 * whole);
    EXPECT_NEAR(ends.at(right, n[3]).front().n, -whole * 4 / diagonal, 0.05 * whole);
    for (const auto& d : metal::designMembers(m, cases, {}))
        if (d.elements.front() == right) {
            const auto push = std::find_if(d.checks.begin(), d.checks.end(), [](const auto& c) { return c.name == "Compressão"; });
            ASSERT_NE(push, d.checks.end());
            EXPECT_NEAR(push->demand, whole * 4 / diagonal, 0.05 * whole);
        }
}

TEST(SteelPosts, RoofBracingReachesChordAndColumn) {
    Steel s;
    s.push(0, 10e3);
    s.solve();
    // Toda ponta rotulada de contravento tem um gusset: no banzo, na quina dele; no pilar, entre as mesas.
    const auto all = s.of(JointKind::Gusset);
    std::set<std::pair<int, int>> joined;
    int level = 0, flush = 0;
    for (const auto& j : all) {
        const auto d = s.design(j);
        ASSERT_TRUE(d.errors.empty()) << d.errors.front();
        for (int bar : d.bars) joined.insert({j.node, bar});
        for (const auto& note : d.notes) level += note.find("Chapa deitada") != std::string::npos, flush += note.find("na quina dele") != std::string::npos;
    }
    for (int id : s.bars.ties) {
        const auto& e = s.m.elements().at(id);
        for (const auto& [node, free] : {std::pair{e.start, e.releaseStart}, std::pair{e.end, e.releaseEnd}})
            if (free) EXPECT_TRUE(joined.count({node, id})) << s.m.elementName(id) << " no nó " << node;
    }
    EXPECT_EQ(level, 8) << "nos quatro cantos e nos quatro pilares vizinhos";
    EXPECT_GT(flush, 7);
}

TEST(SteelPosts, GirtsDoNotBraceTheColumnAndTheTopMovesByHand) {
    Steel s;
    s.push(12e3, 0);
    s.solve();
    const std::vector<concrete::LoadCase<Results3d>> cases{{s.results.get(), 1.0, "C1"}};
    int seen = 0;
    for (const auto& d : metal::designMembers(s.m, cases, {})) {
        if (d.elements.front() != s.bars.columns.front() && d.elements.back() != s.bars.columns.front()) continue;
        ++seen;
        EXPECT_EQ(d.elements.size(), 5u) << "uma barra só, do pé ao topo";
        EXPECT_NEAR(d.ly, 4.40, 1e-6) << "nenhuma longarina conta";
        EXPECT_NEAR(d.lx, 3.80, 1e-6) << "no vão, o banzo de baixo segura";
        EXPECT_TRUE(std::any_of(d.notes.begin(), d.notes.end(), [](const auto& n) { return n.find("longarinas não contam") != std::string::npos; }));
    }
    EXPECT_EQ(seen, 1);
    // Deslocamento: o do topo do pilar que mais anda, com o vento inteiro, comparado com a altura dele sobre 300.
    auto wind = s.m;
    std::vector<int> loads;
    for (const auto& [id, l] : wind.loads())
        if (l.type == model::LoadType::PointForce) loads.push_back(id);
    for (int id : loads) {
        auto l = wind.loads().at(id);
        l.action = model::Action::WindXPlus;
        ASSERT_FALSE(wind.changeLoad(l));
    }
    solver::Options options;
    options.combinations.enabled = true;
    const auto all = solver::analyzeCombinations(wind, options);
    ASSERT_FALSE(all.drift.empty());
    auto only = wind;
    std::array<double, model::kActions> factors{};
    factors[static_cast<std::size_t>(model::Action::WindXPlus)] = 1;
    only.scaleLoads(factors);
    const auto alone = solver::analyze(only, {});
    ASSERT_TRUE(alone.spatial);
    // O pior entre os do beiral (4,40 m de pilar) e os de oitão (3,80 m), sem contar o pedestal.
    double most = 0, top = 0, height = 0;
    for (const auto& d : alone.spatial->displacements) {
        const auto at = s.m.point3d(d.node);
        const bool eaves = std::abs(at.z - 4.6) < 1e-6 && (at.x < 1e-6 || at.x > 12 - 1e-6), gable = std::abs(at.z - 4) < 1e-6 && std::abs(at.x - 6) < 1e-6 && (at.y < 1e-6 || at.y > 15 - 1e-6);
        if (!eaves && !gable) continue;
        const double own = eaves ? 4.40 : 3.80, u = std::abs(d.value[0]);
        if (u / own > most) most = u / own, top = u, height = own;
    }
    EXPECT_TRUE(all.drift.front().steel);
    EXPECT_NEAR(all.drift.front().top, top, 0.01 * top);
    EXPECT_NEAR(all.drift.front().topLimit, height / 300, 1e-9);
    EXPECT_EQ(all.drift.front().storeyLimit, 0);
    // O cálculo rápido, sem as combinações últimas, dá o mesmo.
    const auto quick = solver::windDrift(wind, options);
    ASSERT_EQ(quick.size(), all.drift.size());
    for (std::size_t i = 0; i < quick.size(); ++i) EXPECT_NEAR(quick[i].ratio(), all.drift[i].ratio(), 1e-9);
}

TEST(SteelPosts, ShopCutsAtTheEndPlate) {
    Steel s;
    for (auto j : joints::proposeJoints(s.m)) {
        if (j.kind == JointKind::Portal) j.plate = 0.0125;
        ASSERT_FALSE(s.m.putJoint(j)) << joints::kindName(j.kind);
    }
    const auto shop = metal::shopOf(s.m, 6);
    ASSERT_FALSE(shop.trusses.empty());
    const auto c = s.profile(s.bars.columns.front());
    // O banzo de baixo vai de chapa a chapa, no esquadro.
    const int clear = static_cast<int>(std::lround((12 - 2 * (c.d / 2 + 0.0125)) * 1000));
    const auto& pieces = shop.trusses.front().pieces;
    const auto bottom = std::find_if(pieces.begin(), pieces.end(), [&](const auto& p) { return p.length == clear; });
    ASSERT_NE(bottom, pieces.end()) << clear;
    EXPECT_TRUE(bottom->ends.empty());
    // O de cima acompanha os 10%: as duas pontas a 84,3 graus.
    EXPECT_TRUE(std::any_of(pieces.begin(), pieces.end(), [](const auto& p) { return p.ends == "uma ponta a 84,3°; uma ponta a 84,3°"; }));
    // Pilares inteiros, apesar das longarinas; o de oitão para embaixo das chapas do apoio.
    std::map<std::string, std::set<int>> whole;
    for (const auto& p : shop.loose)
        if (p.mark.starts_with("BR")) whole[p.profile].insert(p.length);
    ASSERT_EQ(whole.size(), 2u);
    for (const auto& [profile, lengths] : whole) EXPECT_EQ(lengths.size(), 1u) << profile;
    const double centre = sections::propertiesOf(metal::cold::foldedOf(s.profile(s.bars.bottom.front()))).centre;
    double cap = 0;
    for (const auto& [id, j] : s.m.joints())
        if (j.kind == JointKind::Cap) cap = j.plate;
    EXPECT_NEAR(*whole["W 200 x 26,6"].begin(), (3.80 - centre - 2 * cap) * 1000, 1);
    EXPECT_GT(*whole["W 200 x 46,1"].begin(), 4400) << "passa do banzo de cima para receber a chapa";
}

TEST(SteelPosts, FileAndFieldsRoundTrip) {
    Steel s;
    persistence::Project p;
    int kinds = 0;
    for (const auto& j : joints::proposeJoints(s.m)) {
        ASSERT_FALSE(s.m.putJoint(j));
        kinds |= 1 << static_cast<int>(j.kind);
    }
    for (const auto k : {JointKind::Portal, JointKind::Cap, JointKind::Fin, JointKind::Base, JointKind::Purlin, JointKind::Truss, JointKind::Gusset}) EXPECT_TRUE(kinds & (1 << static_cast<int>(k))) << joints::kindName(k);
    p.model = s.m;
    const auto text = persistence::toJson(p);
    EXPECT_NE(text.find("\"29.0\""), std::string::npos);
    EXPECT_TRUE(persistence::fromJson(text).model == s.m);
}

TEST(SteelPosts, RandomMeasuresNeverBreakTheRules) {
    Steel s;
    s.push(6e3, 4e3);
    s.solve(1.4);
    const auto results = *s.results;
    const joints::Ends two(s.m, std::vector<concrete::LoadCase<Results3d>>{{&results, 2.8, "C1"}});
    std::map<JointKind, std::vector<Joint>> base;
    for (const auto kind : {JointKind::Portal, JointKind::Cap, JointKind::Fin})
        for (auto j : s.of(kind))
            if (base[kind].size() < 4) {
                joints::suggestJoint(s.m, j, *s.ends);
                base[kind].push_back(j);
            }
    unsigned seed = 62;
    const auto random = [&seed](double low, double high) {
        seed = seed * 1664525u + 1013904223u;
        return low + (high - low) * (seed >> 8) / 16777216.0;
    };
    for (const auto& [kind, list] : base) {
        int valid = 0, approved = 0;
        for (int i = 0; i < 600; ++i) {
            auto j = list[static_cast<std::size_t>(random(0, static_cast<double>(list.size()) - 0.001))];
            for (auto& field : joints::fieldsOf(j)) {
                if (random(0, 1) < 0.75) continue;
                if (auto* const* flag = std::get_if<bool*>(&field.at)) **flag = random(0, 1) < 0.5;
                else if (auto* const* choice = std::get_if<int*>(&field.at)) **choice = field.choices.empty() ? static_cast<int>(random(0, 9)) : static_cast<int>(random(0, static_cast<double>(field.choices.size()) - 0.001));
                else if (double& v = **std::get_if<double*>(&field.at); v > 0) v *= std::exp(random(-0.5, 0.5));
                else v = random(0, 0.3);
            }
            const auto d = s.design(j);
            if (!d.errors.empty()) continue;
            ++valid;
            ASSERT_TRUE(std::isfinite(d.mass) && d.mass > 0) << i;
            for (const auto& c : d.checks) ASSERT_TRUE(std::isfinite(c.demand) && std::isfinite(c.capacity) && std::isfinite(c.ratio) && c.ratio >= 0) << i << " " << c.name;
            for (const auto& q : d.blocks)
                for (const auto& at : q.outline) ASSERT_TRUE(std::isfinite(at.x + at.y + at.z)) << i;
            ASSERT_EQ(d.ok(), joints::designJoint(s.m, j, *s.ends, true).ok()) << i;
            if (!d.ok()) continue;
            ++approved;
            EXPECT_GE(joints::designJoint(s.m, j, two).ratio, d.ratio - 1e-9) << i;
        }
        EXPECT_GT(valid, 400) << joints::kindName(kind);
        EXPECT_GT(approved, 40) << joints::kindName(kind);
    }
}

// Nenhuma ponta rotulada de mão-francesa ou contravento fica sem gusset, em todas as formas, com e sem pilares.
TEST(SteelPosts, EveryBraceEndGetsAGusset) {
    for (const auto shape : {TrussRoofPlan::Shape::Gable, TrussRoofPlan::Shape::Parallel, TrussRoofPlan::Shape::Flat, TrussRoofPlan::Shape::Single})
        for (const auto web : {TrussRoofPlan::Web::Pratt, TrussRoofPlan::Web::Howe})
            for (const auto under : {Under::Supports, Under::Concrete, Under::Steel}) {
                auto p = plan();
                p.shape = shape, p.web = web, p.under = under, p.end = 0.9, p.eave = 0.7, p.stays = true;
                const Steel s(p);
                const joints::Ends none(s.m, std::vector<concrete::LoadCase<Results3d>>{});
                std::set<std::pair<int, int>> joined;
                for (const auto& j : s.of(JointKind::Gusset))
                    for (int bar : joints::designJoint(s.m, j, none, true).bars) joined.insert({j.node, bar});
                int missing = 0, ends = 0;
                for (const auto* list : {&s.bars.ties, &s.bars.knees})
                    for (int id : *list) {
                        const auto& e = s.m.elements().at(id);
                        for (const auto& [node, free] : {std::pair{e.start, e.releaseStart}, std::pair{e.end, e.releaseEnd}})
                            if (free) ++ends, missing += !joined.count({node, id});
                    }
                EXPECT_EQ(missing, 0) << "de " << ends << ", forma " << static_cast<int>(shape) << ", diagonais " << static_cast<int>(web) << ", apoio " << static_cast<int>(under);
            }
}

TEST(SteelPosts, StaysAtMidHeight) {
    auto p = plan();
    p.stays = true;
    Steel s(p);
    const Steel bare;
    const double top = p.level + p.end, half = (p.pedestalUp + top) / 2;
    EXPECT_NEAR(p.stayAt(0), half, 1e-9);
    // Três vãos de cada lado; nos dois das pontas, com X, a escora é partida no cruzamento.
    EXPECT_EQ(s.bars.stays.size(), 2u * (1 + 2 + 2));
    for (int id : s.bars.stays) {
        const auto& e = s.m.elements().at(id);
        EXPECT_NEAR(s.m.point3d(e.start).z, half, 1e-9);
        EXPECT_GT(std::abs(solver::localAxes(s.m, id).y.z), 0.999) << "alma em pé";
        EXPECT_FALSE(e.steel.sheeted);
    }
    EXPECT_EQ(s.bars.ties.size(), bare.bars.ties.size() + 8) << "as oito diagonais das paredes, partidas no meio";
    // O vento não muda: a escora não é longarina.
    actions::WindSettings wind;
    wind.shed.on = true;
    const auto with = actions::computeShedWind(s.m, wind), without = actions::computeShedWind(bare.m, wind);
    ASSERT_TRUE(with.errors.empty() && without.errors.empty());
    const auto total = [](const model::StructuralModel& from, const actions::ShedWind& w) {
        auto m = from;
        actions::applyShedWind(m, w);
        std::map<std::pair<int, int>, double> sum;
        for (const auto& [id, l] : m.loads())
            for (const auto& g : l.segments) sum[{static_cast<int>(l.action), static_cast<int>(l.direction)}] += l.value * (g.b - g.a);
        return sum;
    };
    const auto a = total(s.m, with), b = total(bare.m, without);
    ASSERT_EQ(a.size(), b.size());
    for (const auto& [key, value] : a) EXPECT_NEAR(value, b.at(key), 1e-6 * std::abs(value) + 1e-6);
    // Pilar: metade do comprimento no eixo fraco; o tombamento fica com a altura toda.
    s.push(8e3, 0);
    s.solve();
    const std::vector<concrete::LoadCase<Results3d>> cases{{s.results.get(), 1.0, "C1"}};
    int seen = 0;
    for (const auto& d : metal::designMembers(s.m, cases, {}))
        if (std::count(s.bars.columns.begin(), s.bars.columns.end(), d.elements.front())) {
            ++seen;
            EXPECT_NEAR(d.ly, half - p.pedestalUp, 1e-6);
            EXPECT_NEAR(d.lb, top - p.pedestalUp, 1e-6);
        }
    EXPECT_EQ(seen, 8);
    // Longarina nunca cai no mesmo nó.
    for (double gap : {0.8, 1.0, 1.2, 1.6, 2.0})
        for (double level : {3.0, 4.0, 5.3, 6.0}) {
            auto q = p;
            q.girtGap = gap, q.level = level;
            for (double z : q.girtRows()) EXPECT_GT(std::abs(z - q.stayAt(0)), 0.049) << gap << " " << level;
        }
}

TEST(SteelPosts, StayHoldsTheColumnsByHand) {
    auto p = plan();
    p.stays = true, p.bays = 5;  // X no primeiro e no último vão
    const Steel s(p);
    const auto bracing = metal::bracingOf(s.m);
    const double half = p.stayAt(0);
    // Compressão de 100 kN no pilar 1, 200 no 2, 300 no 3 ...; a escora solta.
    const auto axial = [&](int id) {
        if (!s.m.vertical(id)) return 0.0;
        return -100e3 * std::round(s.m.point3d(s.m.elements().at(id).start).y / p.bay + 1);
    };
    const auto stay = [&](double from, double to) {
        const int a = s.node(0, from, half), b = s.node(0, to, half);
        for (int id : s.bars.stays)
            if (const auto& e = s.m.elements().at(id); (e.start == a && e.end == b) || (e.start == b && e.end == a)) return id;
        ADD_FAILURE() << from << " " << to;
        return 0;
    };
    // Do cruzamento (2,5 m) para trás só o pilar da ponta; para a frente, os de 5 e 10 m; no vão do meio, nenhum passa.
    EXPECT_NEAR(metal::addedPush(bracing, stay(0, 2.5), axial), 1e3, 1e-6);
    EXPECT_NEAR(metal::addedPush(bracing, stay(2.5, 5), axial), 2e3 + 3e3, 1e-6);
    EXPECT_NEAR(metal::addedPush(bracing, stay(5, 10), axial), 3e3, 1e-6);
    EXPECT_NEAR(metal::addedPush(bracing, stay(10, 15), axial), 0, 1e-6);
    EXPECT_NEAR(metal::addedPush(bracing, stay(15, 20), axial), 4e3, 1e-6);
    EXPECT_NEAR(metal::addedPush(bracing, stay(20, 22.5), axial), 4e3 + 5e3, 1e-6);
    // Escora tracionada: a mesma força, para mais tração.
    const int pulled = stay(2.5, 5);
    EXPECT_NEAR(metal::addedPush(bracing, pulled, [&](int id) { return id == pulled ? 7e3 : axial(id); }), -5e3, 1e-6);
}

TEST(SteelPosts, StayOnTheColumnWeb) {
    auto p = plan();
    p.stays = true;
    Steel s(p);
    s.push(0, 10e3);
    s.solve();
    const double half = p.stayAt(0);
    // No pilar do meio chegam duas, uma de cada lado da alma; na ponta, uma.
    for (const auto& [y, count] : {std::pair{0.0, 1}, std::pair{5.0, 2}, std::pair{10.0, 2}, std::pair{15.0, 1}}) {
        const int node = s.node(0, y, half);
        int found = 0;
        for (const auto& j : s.of(JointKind::Fin))
            if (j.node == node) {
                ++found;
                EXPECT_TRUE(std::count(s.bars.stays.begin(), s.bars.stays.end(), j.bar));
                auto fitted = j;
                EXPECT_TRUE(joints::suggestJoint(s.m, fitted, *s.ends));
                const auto d = s.design(fitted);
                EXPECT_TRUE(d.ok());
                // Dois parafusos ou mais dividem a normal com a força de travamento e o cortante.
                const auto& e = s.ends->at(j.bar, node).front();
                const auto* shear = find(d, "corte");
                ASSERT_TRUE(shear);
                EXPECT_GE(shear->demand * fitted.rows * fitted.columns, std::abs(e.n) - 1);
            }
        EXPECT_EQ(found, count) << y;
    }
    // Na oficina: peça própria, mais curta que o vão.
    for (const auto& j : joints::proposeJoints(s.m)) ASSERT_FALSE(s.m.putJoint(j));
    int stays = 0;
    for (const auto& piece : metal::shopOf(s.m, 6).loose)
        if (piece.mark.starts_with("ES")) {
            stays += piece.total;
            EXPECT_LT(piece.length, 5000);
            EXPECT_GT(piece.length, 4900);
        }
    EXPECT_EQ(stays, 6) << "inteiras de pilar a pilar";
}

// No 3D e na obra, a escora passa de costas para os contraventos, sem um atravessar o outro.
TEST(SteelPosts, StayPassesBesideTheBracing) {
    auto p = plan();
    p.stays = true, p.post = "W 310 x 44,5";
    Steel s(p);
    s.push(0, 1e3);
    s.solve();
    for (const auto& j : joints::proposeJoints(s.m)) ASSERT_FALSE(s.m.putJoint(j));
    const auto across = [&](int id) {
        double low = 1e9, high = -1e9;
        for (const auto& face : view::barSolid(s.m, id).faces)
            for (const auto& c : face.corners) low = std::min(low, c.x), high = std::max(high, c.x);
        return std::pair{low, high};
    };
    for (double x : {0.0, 12.0}) {
        double ties = 1e9;
        for (int id : s.bars.ties)
            if (std::abs(s.m.point3d(s.m.elements().at(id).start).x - x) + std::abs(s.m.point3d(s.m.elements().at(id).end).x - x) < 1e-6) ties = std::min(ties, across(id).first);
        for (int id : s.bars.stays) {
            if (std::abs(s.m.point3d(s.m.elements().at(id).start).x - x) > 1e-6) continue;
            const auto [low, high] = across(id);
            EXPECT_LT(high, ties + 1e-6);
            EXPECT_GT(low, x - 0.310 / 2 + 0.010) << "entre as mesas do pilar";
        }
    }
    // A chapa na alma acompanha: encosta nas costas da escora.
    for (const auto& [id, j] : s.m.joints()) {
        if (j.kind != JointKind::Fin || !std::count(s.bars.stays.begin(), s.bars.stays.end(), j.bar)) continue;
        const auto d = s.design(j);
        ASSERT_FALSE(d.blocks.empty());
        double near = 1e9;
        for (const auto& c : d.blocks.front().outline) near = std::min({near, std::abs(c.x - across(j.bar).second), std::abs(c.x + d.blocks.front().depth.x - across(j.bar).second)});
        EXPECT_LT(near, 1e-4);
        EXPECT_TRUE(std::none_of(d.checks.begin(), d.checks.end(), [](const auto& c) { return c.name.find("erça") != std::string::npos; }));
    }
}

TEST(SteelPosts, EavesOnTheOuterFlangeByHand) {
    auto p = plan();
    p.eave = 0.8;
    Steel s(p);
    EXPECT_TRUE(building::trussRoofProblems(p).empty());
    EXPECT_EQ(s.bars.struts.size(), 8u);
    s.push(6e3, 3e3);
    s.solve();
    // No topo do pilar, uma chapa para cada lado; cada uma com as suas barras.
    const int node = s.node(0, 5, 4.6);
    std::vector<Joint> both;
    for (const auto& j : s.of(JointKind::Portal))
        if (j.node == node) both.push_back(j);
    ASSERT_EQ(both.size(), 2u);
    EXPECT_GT(both[0].bar, 0);
    EXPECT_GT(both[1].bar, 0);
    for (auto j : both) {
        j.size = 1, j.plate = 0.0125, j.gauge = 0.100, j.offset = 0.030, j.edge = 0.030, j.weld = 0.003, j.width = 0.160;
        const auto d = s.design(j);
        ASSERT_TRUE(d.errors.empty()) << d.errors.front();
        const auto other = s.m.elements().at(j.bar);
        const double away = s.m.point3d(other.start == node ? other.end : other.start).x;
        if (away > 0) {
            EXPECT_EQ(d.bars.size(), 3u) << "banzo, diagonal e pilar";
            continue;
        }
        // Do lado de fora, só o banzo do beiral, engastado: o momento de lado divide-se pelas colunas de parafusos, o do plano pelas fileiras.
        ASSERT_EQ(d.bars.size(), 2u);
        const auto q = s.profile(j.bar), c = s.profile(s.bars.columns.front());
        const auto& e = s.ends->at(j.bar, node).front();
        const double slope = p.slope, cosine = 1 / std::hypot(1, slope), centre = sections::propertiesOf(metal::cold::foldedOf(q)).centre;
        const double tall = q.bf / cosine, apart = tall + 2 * 0.030, low = centre / cosine, reach = c.d / 2 + 0.0125;
        const double sign = s.m.elements().at(j.bar).start == node ? 1 : -1;
        const auto axes = solver::localAxes(s.m, j.bar);
        const double pull = -sign * (axes.x.x * e.n - axes.y.x * e.vy - axes.z.x * e.vz);
        const double turn = std::hypot(e.vy, e.vz) * reach / cosine + std::abs(e.my);
        const double open = std::max(0.0, pull) * std::max((low + 0.030), apart - (low + 0.030)) / apart;
        const double row = open + turn / apart + std::abs(e.mz) / 0.100;
        EXPECT_GT(std::abs(e.my), 1) << "engastado no pilar";
        const auto* bolts = find(d, "Parafusos tracionados");
        ASSERT_TRUE(bolts);
        EXPECT_NEAR(bolts->demand, row / 2, 0.01 * row);
    }
    // A chapa de dentro é a mesma conta de quando não há beiral.
    for (const auto& j : both) EXPECT_TRUE([&] { auto k = j; return joints::suggestJoint(s.m, k, *s.ends) && s.design(k).ok(); }());
    // Na base do beiral, a escora tem a chapa dela por fora do pilar, no nó do banzo de baixo.
    const int foot = s.node(0, 5, 4);
    int plates = 0;
    for (const auto& j : s.of(JointKind::Portal)) plates += j.node == foot;
    EXPECT_EQ(plates, 2);
    // Arquivo: a versão nova só aparece quando há chapa dos dois lados.
    for (const auto& j : joints::proposeJoints(s.m)) ASSERT_FALSE(s.m.putJoint(j));
    persistence::Project project;
    project.model = s.m;
    const auto text = persistence::toJson(project);
    EXPECT_NE(text.find("\"30.0\""), std::string::npos);
    EXPECT_TRUE(persistence::fromJson(text).model == s.m);
    // Na oficina, o beiral é peça separada da tesoura, e a tesoura não muda.
    Steel bare;
    for (const auto& j : joints::proposeJoints(bare.m)) ASSERT_FALSE(bare.m.putJoint(j));
    const auto with = metal::shopOf(s.m, 6), without = metal::shopOf(bare.m, 6);
    EXPECT_GT(with.trusses.size(), without.trusses.size());
    int brackets = 0;
    for (const auto& t : with.trusses)
        if (t.pieces.size() <= 2) ++brackets;
    EXPECT_GE(brackets, 1) << "banzo e escora do beiral";
}

// A busca de medidas descarta cedo quem já falha em poucas combinações: isso só vale se todas as combinações nunca derem menos.
TEST(SteelPosts, FewCombinationsNeverAskForMore) {
    Steel s;
    s.push(6e3, 4e3);
    s.solve();
    const auto first = *s.results;
    std::vector<concrete::LoadCase<Results3d>> cases;
    for (int i = 0; i < 6; ++i) cases.push_back({&first, 0.5 + 0.4 * i, "C" + std::to_string(i + 1)});
    const joints::Ends all(s.m, cases);
    std::set<JointKind> seen;
    for (auto j : joints::proposeJoints(s.m)) {
        if (!seen.insert(j.kind).second) continue;
        const auto whole = joints::designJoint(s.m, j, all, true);
        double most = 0;
        for (std::size_t i = 0; i < cases.size(); ++i) {
            const auto one = joints::designJoint(s.m, j, all.pick(j.node, {i}), true);
            EXPECT_LE(one.ratio, whole.ratio + 1e-9) << joints::kindName(j.kind);
            if (!one.ok()) {
                EXPECT_FALSE(whole.ok()) << joints::kindName(j.kind);
            }
            most = std::max(most, one.ratio);
        }
        EXPECT_NEAR(most, whole.ratio, 1e-9 + 1e-6 * whole.ratio) << joints::kindName(j.kind) << ": a pior combinação sozinha dá o mesmo que todas";
        // Sugerida com todas, atende em todas.
        if (auto best = j; joints::suggestJoint(s.m, best, all)) {
            EXPECT_TRUE(joints::designJoint(s.m, best, all).ok()) << joints::kindName(j.kind);
        }
    }
    EXPECT_GE(seen.size(), 7u);
}

// Um parafuso por diagonal prende a escora nos contraventos; um só precisa levar a força dos dois trechos.
TEST(SteelPosts, StayBoltedToTheBracingByHand) {
    auto p = plan();
    p.stays = true;
    Steel s(p);
    s.push(0, 20e3);
    s.solve();
    const double half = p.stayAt(0);
    const int middle = s.node(0, 2.5, half);
    std::vector<int> pieces;
    for (int id : s.bars.stays)
        if (s.m.elements().at(id).start == middle || s.m.elements().at(id).end == middle) pieces.push_back(id);
    ASSERT_EQ(pieces.size(), 2u);
    const double force = std::abs(s.ends->at(pieces[0], middle).front().n) + std::abs(s.ends->at(pieces[1], middle).front().n);
    ASSERT_GT(force, 100);
    int crossed = 0, extra = 0;
    for (auto j : s.of(JointKind::Fin)) {
        if (!std::count(s.bars.stays.begin(), s.bars.stays.end(), j.bar)) continue;
        j.size = 1;  // 5/8" ASTM A325
        const auto d = s.design(j);
        const auto* cut = find(d, "Cruzamento, corte");
        if (!std::count(pieces.begin(), pieces.end(), j.bar)) {
            const auto& e = s.m.elements().at(j.bar);
            const double y = (s.m.point3d(e.start).y + s.m.point3d(e.end).y) / 2;
            EXPECT_EQ(cut != nullptr, std::abs(y - 7.5) > 1) << "no vão do meio não há contravento";
            continue;
        }
        ++crossed, extra += d.bolts - j.rows * j.columns;
        ASSERT_TRUE(cut);
        EXPECT_NEAR(cut->demand, force, 1e-6 * force);
        EXPECT_NEAR(cut->capacity, find(d, "Parafusos, corte")->capacity, 1e-6);
        // Cantoneira de 50,8 × 4,8: furo no meio da aba.
        const auto* leg = find(d, "Cruzamento, cantoneira no furo");
        ASSERT_TRUE(leg);
        const double clear = 0.0508 / 2 - (0.0159 + 0.0015) / 2;
        EXPECT_NEAR(leg->capacity, std::min(1.2 * clear, 2.4 * 0.0159) * s.profile(s.bars.ties.front()).tf * 400e6 / 1.35, 0.02 * leg->capacity);
        // O 3D ganha os dois parafusos.
        EXPECT_GE(d.blocks.size(), static_cast<std::size_t>(1 + j.rows * j.columns));
    }
    EXPECT_EQ(crossed, 2);
    EXPECT_EQ(extra, 2) << "os dois parafusos contados uma vez só";
}
