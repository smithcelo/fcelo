// Espelhar e girar: a cópia tem de se comportar, no cálculo, como a imagem do original.
#include "core/building/Carry.h"
#include "core/model/Axes.h"
#include "core/solver/Joints.h"
#include "core/solver/Spatial.h"
#include "core/stairs/Stairs.h"
#include "helpers/Building.h"
#include "helpers/TrussRoof.h"
#include "visualization/Snaps.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <numbers>

using namespace viga;
using model::Load;
using model::LoadDirection;
using model::LoadType;
using model::MomentAxis;
using model::Motion;
using model::Point3;

namespace {
constexpr double kPi = std::numbers::pi;

model::Selection everything(const model::StructuralModel& m) {
    model::Selection s;
    for (const auto& [id, n] : m.nodes()) s.nodes.insert(id);
    for (const auto& [id, e] : m.elements()) s.elements.insert(id);
    return s;
}

// Uma estrutura sem simetria nenhuma, com um pouco de cada coisa que tem direção.
struct Crooked {
    model::StructuralModel m;
    int steel = 0;
    int section(const std::string& shape, std::vector<double> d) {
        int id = 0;
        EXPECT_FALSE(m.putSection({0, shape + std::to_string(m.sections().size()), 0, 0, "cm2", "cm4", shape, d, "mm"}, &id));
        return id;
    }
    int bar(int a, int b, int s, double degrees = 0) {
        int id = 0;
        EXPECT_FALSE(m.addElement(a, b, &id));
        EXPECT_FALSE(m.assign({id}, steel, s));
        EXPECT_FALSE(m.setRoll(id, degrees * kPi / 180));
        return id;
    }
    Crooked() {
        for (const auto& item : model::presetMaterials())
            if (!steel && item.name.find("A36") != std::string::npos) EXPECT_FALSE(m.putMaterial(item, &steel));
        for (const Point3 p : {Point3{0, 0, 0}, Point3{0, 0, 3}, Point3{4, 1, 3.5}, Point3{4, 1, 0}, Point3{2, 3, 4}, Point3{2, 3, 0}})
            EXPECT_FALSE(m.addNode3d(p, false));
        const int box = section("rectangle", {0.12, 0.25}), wide = section("w", {0.2, 0.1, 0.006, 0.01, 0.01}),
                  tee = section("t", {0.2, 0.15, 0.02, 0.02}), channel = section("u", {0.2, 0.08, 0.006, 0.01}),
                  angle = section("l", {0.15, 0.09, 0.01}), square = section("square", {0.15});
        bar(1, 2, box), bar(4, 3, wide, 90);
        const int beam = bar(2, 3, tee), slanted = bar(2, 5, channel, 30), knee = bar(3, 5, angle, -20);
        bar(6, 5, square, 10);
        EXPECT_FALSE(m.setSupport(1, model::kFixed3d));
        EXPECT_FALSE(m.setSupport(4, model::kPinned3d));
        EXPECT_FALSE(m.setSupport(6, model::kFixed3d));
        EXPECT_FALSE(m.setReleases(beam, model::kReleaseMoment, 0));
        EXPECT_FALSE(m.setSpring(knee, false, 4e5));
        const auto put = [&](Load load, int at, double a, double b) {
            const auto error = m.addLoadOnElement(load, at, a, b);
            EXPECT_FALSE(error) << *error;
        };
        Load q{0, LoadType::Distributed, -3e3};
        q.direction = LoadDirection::Local, q.valueEnd = -7e3;
        put(q, beam, 0.5, 3.5);
        q.direction = LoadDirection::ProjectedY, q.valueEnd = -2e3;
        put(q, slanted, 0, 2);
        q.direction = LoadDirection::X, q.valueEnd.reset();
        put(q, 1, 0, 3);
        q.direction = LoadDirection::Depth, q.valueEnd = 1e3;
        put(q, 2, 1, 3);
        Load f{0, LoadType::PointForce, -5e3};
        f.direction = LoadDirection::Local, f.offset = 0.08;
        put(f, knee, 1, 1);
        f.direction = LoadDirection::X;
        put(f, slanted, 1.2, 1.2);
        f.direction = LoadDirection::Depth, f.offset = 0;
        EXPECT_FALSE(m.addLoadOnNode(f, 5));
        Load c{0, LoadType::PointMoment, 2e3};
        for (const auto axis : {MomentAxis::X, MomentAxis::Front, MomentAxis::Z}) {
            c.axis = axis, c.value += 700;
            put(c, 6, 1.5, 1.5);
        }
        EXPECT_FALSE(m.addLoadOnNode(c, 3));
    }
};

void expectImage(const Motion& t, const char* what) {
    SCOPED_TRACE(what);
    Crooked s;
    const auto piece = model::copyFragment(s.m, everything(s.m));
    ASSERT_FALSE(building::obstacle(s.m, piece, t));
    const auto report = building::paste(s.m, piece, t);
    ASSERT_EQ(report.elements.size(), 6u) << (report.problems.empty() ? "" : report.problems.front());
    ASSERT_EQ(report.supports, 3);
    EXPECT_TRUE(s.m.validate().empty());
    const auto run = solver::analyzeSpatial(s.m);
    ASSERT_TRUE(run.results) << (run.errors.empty() ? "" : run.errors.front());
    std::map<int, solver::Six> moved;
    for (const auto& d : run.results->displacements) moved[d.node] = d.value;
    double largest = 0;
    for (const auto& [id, v] : moved) largest = std::max(largest, std::hypot(v[0], v[1], v[2]));
    ASSERT_GT(largest, 1e-3);
    for (int id = 1; id <= 6; ++id) {
        const auto twin = s.m.nodeAtPoint(t(s.m.point3d(id)));
        ASSERT_TRUE(twin && *twin > 6);
        const auto &a = moved.at(id), &b = moved.at(*twin);
        const Point3 u = t.direction({a[0], a[1], a[2]});
        // O giro é um pseudovetor, e o de Y é positivo no sentido anti-horário visto de frente.
        const Point3 r = model::scaled(t.direction({a[3], -a[4], a[5]}), t.mirrored() ? -1 : 1);
        const double expected[6] = {u.x, u.y, u.z, r.x, -r.y, r.z};
        for (int i = 0; i < 6; ++i) EXPECT_NEAR(b[i], expected[i], 1e-7 * largest) << "N" << id << " grau " << i;
    }
}

// Pórtico pela metade: o eixo passa pelo topo.
model::StructuralModel half() {
    model::StructuralModel m;
    m.addExampleLibrary();
    for (const Point3 p : {Point3{0, 0, 0}, Point3{0, 0, 3}, Point3{4, 0, 4}, Point3{4, 0, 0}}) EXPECT_FALSE(m.addNode3d(p, false));
    for (const auto& [a, b] : {std::pair{1, 2}, std::pair{2, 3}, std::pair{4, 3}}) EXPECT_FALSE(m.addElement(a, b));
    EXPECT_FALSE(m.assign({1, 2, 3}, 2, 1));
    EXPECT_FALSE(m.setSupport(1, model::kFixed3d));
    EXPECT_FALSE(m.setSupport(4, model::kFixed3d));
    EXPECT_FALSE(m.addLoadOnElement(Load{0, LoadType::Distributed, -10e3}, 2, 0, m.length(2)));
    EXPECT_FALSE(m.addLoadOnNode(Load{0, LoadType::PointForce, -20e3}, 3));
    return m;
}
}

TEST(Carry, MirroredAndTurnedCopiesDeflectAsTheImageOfTheOriginal) {
    expectImage(Motion::mirror({12, 0, 0}, {1, 0, 0}), "espelho em X");
    expectImage(Motion::mirror({0, 9, 0}, {0, 1, 0}), "espelho em Y");
    expectImage(Motion::mirror({0, 0, -8}, {0, 0, 1}), "de cabeça para baixo");
    expectImage(Motion::mirror({12, 3, 0}, {3, -1.7, 0}), "eixo inclinado em planta");
    expectImage(Motion::mirror({12, 3, 1}, {3, 1, 0.8}), "eixo inclinado no espaço");
    expectImage(Motion::turn({12, 9, 0}, 2, kPi / 2), "90 graus em planta");
    expectImage(Motion::turn({12, 9, 0}, 2, 37 * kPi / 180), "37 graus em planta");
    expectImage(Motion::turn({12, 0, 20}, 1, 25 * kPi / 180), "25 graus de frente");
    expectImage(Motion::turn({0, 15, 9}, 0, 140 * kPi / 180), "140 graus de lado");
}

TEST(Carry, LocalAxesAreTheSolversOwn) {
    Crooked s;
    for (const auto& [id, e] : s.m.elements()) {
        const auto mine = model::axesOf(s.m.point3d(e.start), s.m.point3d(e.end), e.roll);
        const auto theirs = solver::localAxes(s.m, id);
        for (const auto& [a, b] : {std::pair{mine.x, theirs.x}, std::pair{mine.y, theirs.y}, std::pair{mine.z, theirs.z}})
            EXPECT_NEAR(std::hypot(a.x - b.x, a.y - b.y, a.z - b.z), 0, 1e-12) << id;
    }
}

TEST(Carry, HalfAFrameBecomesTheWholeWithoutDoublingWhatIsOnTheAxis) {
    auto m = half();
    const auto original = m;
    const auto piece = model::copyFragment(m, everything(m));
    const auto report = building::paste(m, piece, Motion::mirror({4, 0, 0}, {1, 0, 0}));
    EXPECT_EQ(report.nodes.size(), 2u);
    EXPECT_EQ(report.elements.size(), 2u) << "o pilar do eixo já existe";
    EXPECT_EQ(m.supports().size(), 3u);
    EXPECT_EQ(m.loads().size(), 3u) << "a força no nó do eixo não se repete";
    EXPECT_TRUE(m.validate().empty());
    for (const auto& [id, e] : original.elements()) EXPECT_TRUE(m.elements().at(id) == e) << "o original não muda";
    // O pilar espelhado não ganha um giro de 180° à toa.
    for (const auto& [id, e] : m.elements()) EXPECT_EQ(e.roll, 0) << id;
    const auto run = solver::analyzeSpatial(m);
    ASSERT_TRUE(run.results);
    double sway = 0;
    for (const auto& d : run.results->displacements)
        if (d.node == 3) sway = d.value[0];
    EXPECT_NEAR(sway, 0, 1e-9) << "estrutura e cargas simétricas: o topo não anda de lado";
}

TEST(Carry, RefusesAnAxisThatPutsTheCopyOnTopOfTheOriginal) {
    auto m = half();
    model::Selection beam;
    beam.elements = {2};
    const auto slope = model::copyFragment(m, beam);
    EXPECT_FALSE(building::obstacle(m, slope, Motion::mirror({2, 0, 0}, {1, 0, 0}))) << "inclinada: as duas formam um X";
    int level = 0;
    ASSERT_FALSE(m.addNode3d({9, 0, 3}, false));
    ASSERT_FALSE(m.addNode3d({14, 0, 3}, false));
    ASSERT_FALSE(m.addElement(5, 6, &level));
    beam.elements = {level};
    const auto flat = model::copyFragment(m, beam);
    const auto why = building::obstacle(m, flat, Motion::mirror({10, 0, 0}, {1, 0, 0}));
    ASSERT_TRUE(why);
    EXPECT_NE(why->find(m.elementName(level)), std::string::npos) << *why;
    EXPECT_TRUE(building::obstacle(m, flat, Motion::mirror({11.5, 0, 0}, {1, 0, 0}))) << "simétrica: nada a criar";
    EXPECT_FALSE(building::obstacle(m, flat, Motion::mirror({14, 0, 0}, {1, 0, 0})));
    EXPECT_TRUE(building::obstacle(m, flat, Motion::turn({0, 0, 0}, 2, kPi / 2).power(4)));
}

TEST(Carry, WindChangesSideAndTheProgramsOwnWindStaysBehind) {
    auto m = half();
    Load push{0, LoadType::Distributed, 2e3};
    push.direction = LoadDirection::X, push.action = model::Action::WindXPlus;
    ASSERT_FALSE(m.addLoadOnElement(push, 1, 0, 3));
    push.origin = model::LoadOrigin::Wind;
    ASSERT_FALSE(m.addLoadOnElement(push, 1, 0, 3));
    const auto report = building::paste(m, model::copyFragment(m, everything(m)), Motion::mirror({4, 0, 0}, {1, 0, 0}));
    const auto column = m.element3d({8, 0, 1.5});
    ASSERT_TRUE(column);
    int found = 0;
    for (const auto& [id, load] : m.loads()) {
        if (load.segments.empty() || load.segments.front().element != *column) continue;
        ++found;
        EXPECT_EQ(load.action, model::Action::WindXMinus);
        EXPECT_DOUBLE_EQ(load.value, -2e3);
        EXPECT_EQ(load.origin, model::LoadOrigin::User);
    }
    EXPECT_EQ(found, 1);
    EXPECT_TRUE(std::any_of(report.problems.begin(), report.problems.end(), [](const std::string& p) { return p.find("vento") != std::string::npos; }));
}

TEST(Carry, AnglesSwapLegsAndZeesAreReported) {
    Crooked s;
    const auto sections = s.m.sections().size();
    const auto piece = model::copyFragment(s.m, everything(s.m));
    // Em X, a barra troca de ponta, e isso já é o espelho: a mesma cantoneira serve.
    building::paste(s.m, piece, Motion::mirror({12, 0, 0}, {1, 0, 0}));
    EXPECT_EQ(s.m.sections().size(), sections);
    building::paste(s.m, piece, Motion::mirror({0, 12, 0}, {0, 1, 0}));
    ASSERT_EQ(s.m.sections().size(), sections + 1);
    const auto made = std::prev(s.m.sections().end())->second;
    EXPECT_EQ(made.dimensions, (std::vector<double>{0.09, 0.15, 0.01}));
    EXPECT_NE(made.name.find("espelhada"), std::string::npos);
    building::paste(s.m, piece, Motion::mirror({0, 30, 0}, {0, 1, 0}));
    EXPECT_EQ(s.m.sections().size(), sections + 1) << "a mesma seção serve às duas cópias";

    int zee = 0;
    ASSERT_FALSE(s.m.putSection({0, "Z", 0, 0, "cm2", "cm4", "ze", {0.2, 0.075, 0.02, 0.002}, "mm"}, &zee));
    ASSERT_FALSE(s.m.assign({3}, std::nullopt, zee));
    model::Selection one;
    one.elements = {3};
    const auto purlin = model::copyFragment(s.m, one);
    auto twin = s.m;
    EXPECT_EQ(building::carried(twin, purlin, Motion::mirror({0, 30, 0}, {0, 1, 0})).notes.size(), 1u);
    EXPECT_TRUE(building::carried(twin, purlin, Motion::turn({0, 30, 0}, 2, -kPi / 2)).notes.empty());
}

TEST(Carry, AlignedColumnFacesFollowTheMirror) {
    for (const auto& [t, sx, sy] : {std::tuple{Motion::mirror({6, 0, 0}, {1, 0, 0}), -1, 1}, std::tuple{Motion::mirror({0, 6, 0}, {0, 1, 0}), 1, -1},
                                    std::tuple{Motion::turn({6, 6, 0}, 2, kPi), -1, -1}}) {
        model::StructuralModel m;
        int concrete = 0, wide = 0, narrow = 0;
        for (const auto& item : model::presetMaterials())
            if (!concrete && item.name.find("C30") != std::string::npos) ASSERT_FALSE(m.putMaterial(item, &concrete));
        ASSERT_FALSE(m.putSection({0, "20x60", 0, 0, "cm2", "cm4", "rectangle", {0.3, 0.6}, "cm"}, &wide));
        ASSERT_FALSE(m.putSection({0, "20x40", 0, 0, "cm2", "cm4", "rectangle", {0.2, 0.4}, "cm"}, &narrow));
        for (double z : {0.0, 3.0, 6.0}) ASSERT_FALSE(m.addNode3d({0, 0, z}, false));
        ASSERT_FALSE(m.addElement(1, 2));
        ASSERT_FALSE(m.addElement(2, 3));
        ASSERT_FALSE(m.assign({1}, concrete, wide));
        ASSERT_FALSE(m.assign({2}, concrete, narrow));
        concrete::BeamDetail d;
        d.elements = {1, 2}, d.column = true, d.alignB = 1, d.alignH = -1, d.barsB = 2, d.barsH = 4;
        ASSERT_FALSE(m.setDetail(d));
        const auto before = solver::columnShifts(m);
        ASSERT_EQ(before.size(), 1u);
        building::paste(m, model::copyFragment(m, everything(m)), t);
        const auto upper = m.element3d(t({0, 0, 4.5}));
        ASSERT_TRUE(upper);
        const auto after = solver::columnShifts(m);
        ASSERT_TRUE(after.count(*upper));
        EXPECT_NEAR(after.at(*upper)[0], sx * before.at(2)[0], 1e-9);
        EXPECT_NEAR(after.at(*upper)[1], sy * before.at(2)[1], 1e-9);
    }
}

TEST(Carry, FloorsStairsAndFoundationsGoAlong) {
    tests::Building b;
    b.x = {0, 5}, b.y = {0, 4}, b.floors = 1;
    b.build();
    auto& m = b.m;
    model::Slab slab = m.slabs().begin()->second;
    slab.way = 2, slab.openings = {{{0.5, 1}, {1.5, 1}, {1.5, 1.8}, {0.5, 1.8}}};
    ASSERT_FALSE(m.putSlab(slab));
    model::Stair stair;
    stair.node = b.node.at({0, 0, 0}), stair.dx = 1.5, stair.dy = 0.3, stair.direction = 1, stair.material = b.concrete;
    stair.shape = model::StairShape::UShape, stair.left = true, stair.risers1 = 9, stair.risers2 = 9;
    ASSERT_FALSE(m.putStair(stair));
    model::Footing base;
    base.node = b.node.at({0, 0, 0}), base.material = b.concrete, base.a = 1.2, base.b = 1.8;
    ASSERT_FALSE(m.putFooting(base));
    const auto piece = model::copyFragment(m, everything(m));
    const auto old = stairs::layout(m, stair, false, false);
    ASSERT_FALSE(old.panels.empty());
    for (const auto& [t, quarter] : {std::pair{Motion::mirror({12, 0, 0}, {1, 0, 0}), false}, std::pair{Motion::mirror({0, 12, 0}, {0, 1, 0}), false},
                                     std::pair{Motion::turn({20, 20, 0}, 2, kPi / 2), true}, std::pair{Motion::mirror({30, 30, 0}, {1, 1, 0}), true}}) {
        auto twin = m;
        const auto report = building::paste(twin, piece, t);
        EXPECT_EQ(report.slabs, 1);
        ASSERT_EQ(report.stairs, 1);
        ASSERT_EQ(report.footings, 1);
        const auto& copy = std::prev(twin.slabs().end())->second;
        EXPECT_EQ(copy.way, quarter ? 3 : 2);
        const Point3 from = twin.point3d(copy.corners[0]), hole{from.x + copy.openings[0][0][0], from.y + copy.openings[0][0][1], from.z};
        double nearest = 1e9;
        for (const auto& p : slab.openings[0]) {
            const Point3 o = m.point3d(slab.corners[0]), q = t({o.x + p[0], o.y + p[1], o.z});
            nearest = std::min(nearest, std::hypot(q.x - hole.x, q.y - hole.y));
        }
        EXPECT_NEAR(nearest, 0, 1e-9);
        const auto& footing = std::prev(twin.footings().end())->second;
        EXPECT_DOUBLE_EQ(footing.a, quarter ? 1.8 : 1.2);
        // Cada lance e o patamar caem na imagem dos originais.
        const auto now = stairs::layout(twin, std::prev(twin.stairs().end())->second, false, false);
        ASSERT_EQ(now.panels.size(), old.panels.size());
        for (std::size_t i = 0; i < old.panels.size(); ++i) {
            const auto &a = old.panels[i], &c = now.panels[i];
            const Point3 p = t({a.x0, a.y0, 0}), q = t({a.x1, a.y1, 0});
            EXPECT_NEAR(c.x0, std::min(p.x, q.x), 1e-9) << i;
            EXPECT_NEAR(c.x1, std::max(p.x, q.x), 1e-9) << i;
            EXPECT_NEAR(c.y0, std::min(p.y, q.y), 1e-9) << i;
            EXPECT_NEAR(c.y1, std::max(p.y, q.y), 1e-9) << i;
            EXPECT_EQ(a.direction < 0, c.direction < 0);
        }
    }
    auto twin = m;
    const auto odd = building::paste(twin, piece, Motion::turn({20, 20, 0}, 2, 0.5));
    EXPECT_EQ(odd.slabs + odd.stairs + odd.footings, 0);
    EXPECT_EQ(odd.elements.size(), m.elements().size());
    EXPECT_GE(odd.problems.size(), 3u) << "diz o que ficou para trás";
}

TEST(Carry, SteelJointsGoWithTheBarsOfTheirNode) {
    tests::TrussRoof roof;
    roof.build();
    auto& m = roof.m;
    for (const auto& [id, n] : m.nodes()) {
        model::Joint j;
        j.kind = model::JointKind::Truss, j.node = id;
        (void)m.putJoint(j);
    }
    const auto count = m.joints().size();
    ASSERT_GT(count, 0u);
    auto whole = m;
    const auto report = building::paste(whole, model::copyFragment(m, everything(m)), Motion::mirror({40, 0, 0}, {1, 0, 0}));
    EXPECT_EQ(report.joints, static_cast<int>(count));
    EXPECT_EQ(whole.elements().size(), 2 * m.elements().size());
    model::Selection some;
    some.elements = {m.elements().begin()->first};
    EXPECT_TRUE(model::copyFragment(m, some).joints.empty()) << "falta barra no nó: a ligação não é a mesma";
}

TEST(Carry, AWholeBuildingIsCopiedWithoutWaiting) {
    tests::Building b;
    b.x = {0, 5, 10, 15, 20, 25}, b.y = {0, 4, 8, 12, 16}, b.floors = 8;
    b.build();
    const auto bars = b.m.elements().size(), plates = b.m.slabs().size();
    ASSERT_GT(bars, 600u);
    const auto begin = std::chrono::steady_clock::now();
    const auto report = building::paste(b.m, model::copyFragment(b.m, everything(b.m)), Motion::mirror({30, 0, 0}, {1, 0, 0}));
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
    EXPECT_EQ(report.elements.size(), bars);
    EXPECT_EQ(report.slabs, static_cast<int>(plates));
    EXPECT_TRUE(b.m.validate().empty());
    // Conferindo o modelo inteiro a cada barra, eram minutos.
    EXPECT_LT(seconds, 20);
}

TEST(Carry, NodeOnACrossingJoinsEveryBarThatPassesThere) {
    model::StructuralModel m;
    for (const Point3 p : {Point3{0, 0, 0}, Point3{4, 0, 4}, Point3{0, 0, 4}, Point3{4, 0, 0}, Point3{2, -1, 2}, Point3{2, 1, 2}})
        ASSERT_FALSE(m.addNode3d(p, false));
    ASSERT_FALSE(m.addElement(1, 2));
    ASSERT_FALSE(m.addElement(3, 4));
    ASSERT_FALSE(m.addElement(5, 6));
    EXPECT_EQ(m.elementsAt({2, 0, 2}).size(), 3u);
    EXPECT_TRUE(m.addNode3d({2, 0, 2}, false)) << "sem dividir, recusa";
    ASSERT_FALSE(m.addNode3d({2, 0, 2}, true));
    EXPECT_EQ(m.elements().size(), 6u);
    EXPECT_EQ(m.elementsOf(7).size(), 6u);
    EXPECT_TRUE(m.validate().empty());
}

TEST(Snaps, FindMiddleCrossingAndPerpendicular) {
    using view::Snap;
    model::StructuralModel m;
    for (const Point3 p : {Point3{0, 0, 0}, Point3{10, 0, 5}, Point3{0, 0, 5}, Point3{10, 0, 0}, Point3{0, 2, 5}, Point3{10, 2, 0}})
        ASSERT_FALSE(m.addNode3d(p, false));
    ASSERT_FALSE(m.addElement(1, 2));
    ASSERT_FALSE(m.addElement(3, 4));
    ASSERT_FALSE(m.addElement(5, 6));  // paralela à segunda, 2 m atrás: na tela, por cima dela
    view::SnapView look;
    look.screen = [](Point3 p) { return QPointF(p.x * 40, -p.z * 40); };
    look.bar = [](int id) { return id != 3; };
    const auto at = [&](double x, double z, const view::SnapChoice& choice, std::optional<Point3> from = {}) {
        return view::snapOnBars(m, look, QPointF(x * 40 + 3, -z * 40 + 2), 10, choice, from);
    };
    // Meio e interseção no mesmo ponto: vale a interseção.
    auto hit = at(5, 2.5, {});
    ASSERT_TRUE(hit);
    EXPECT_EQ(hit->kind, Snap::Crossing);
    EXPECT_EQ(hit->bar + hit->other, 3);
    EXPECT_EQ(hit->point, (Point3{5, 0, 2.5}));
    const auto without = [](Snap kind) { return view::SnapChoice{true, 255u & ~static_cast<unsigned>(kind)}; };
    hit = at(5, 2.5, without(Snap::Crossing));
    ASSERT_TRUE(hit);
    EXPECT_EQ(hit->kind, Snap::Middle);
    EXPECT_FALSE(at(5, 2.5, {false, 255}));
    EXPECT_FALSE(at(5, 2.5, {true, static_cast<unsigned>(Snap::Node)}));
    // Pé da perpendicular que sai do nó 4 até a barra 1: (8, 4).
    EXPECT_FALSE(at(8, 4, {})) << "só ao desenhar uma barra";
    hit = at(8, 4, {}, Point3{10, 0, 0});
    ASSERT_TRUE(hit);
    EXPECT_EQ(hit->kind, Snap::Perpendicular);
    EXPECT_NEAR(hit->point.x, 8, 1e-9);
    EXPECT_NEAR(hit->point.z, 4, 1e-9);
    // Só cruzam na tela: não é interseção.
    look.bar = [](int id) { return id != 2; };
    hit = at(5, 2.5, {});
    ASSERT_TRUE(hit);
    EXPECT_EQ(hit->kind, Snap::Middle);
    // Alinhamento: a coordenada do nó, se couber na folga.
    look.node = [](int) { return true; };
    const auto line = view::aligned(m, look, {9.95, 0.7, 7}, {0.1, 0.1, 0.1}, {});
    ASSERT_TRUE(line.with[0]);
    EXPECT_FALSE(line.with[1] || line.with[2]);
    EXPECT_EQ(line.point, (Point3{10, 0.7, 7}));
    EXPECT_EQ(*line.with[0], (Point3{10, 0, 5})) << "entre os que servem, o mais perto";
}
