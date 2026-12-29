// Pilares do térreo ao topo, fachada e pavimento-tipo.
#include "core/building/Columns.h"
#include "core/building/Facade.h"
#include "core/building/Floors.h"
#include "core/solver/Joints.h"
#include "helpers/Building.h"
#include "persistence/ProjectSerializer.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>

using namespace viga;
using namespace viga::building;
using model::StructuralModel;
using tests::Building;

namespace {
const ColumnLine& lineAt(const std::vector<ColumnLine>& all, double x, double y) {
    for (const auto& l : all)
        if (std::abs(l.x - x) < 1e-9 && std::abs(l.y - y) < 1e-9) return l;
    ADD_FAILURE() << "sem pilar em " << x << "; " << y;
    return all.front();
}
std::string sectionOf(const StructuralModel& m, int bar) { return m.sections().at(m.elements().at(bar).section).name; }
// Trechos de baixo para cima.
std::vector<std::string> sections(const StructuralModel& m, double x, double y) {
    std::vector<std::string> out;
    const auto all = columnLines(m);
    for (const auto& s : lineAt(all, x, y).stretches) out.push_back(sectionOf(m, s.bars.front()));
    return out;
}
void set(StructuralModel& m, const std::vector<int>& bars, int section) {
    auto next = m;
    ASSERT_FALSE(next.assign(bars, std::nullopt, section));
    settleColumns(m, next);
    m = next;
}
void sync(StructuralModel& m, const std::function<void(StructuralModel&)>& change, int floors = -1) {
    auto next = m;
    change(next);
    const auto done = syncFloors(m, next);
    EXPECT_TRUE(done.problems.empty()) << done.problems.front();
    if (floors >= 0) EXPECT_EQ(done.floors, floors);
    EXPECT_TRUE(next.validate().empty());
    m = next;
}
}

TEST(ColumnLines, FollowTheUsersTableFromTheGroundToTheTop) {
    // Térreo e play 40 × 60; no 1º pavimento 30 × 60, que vale até o 5º; no 6º 30 × 40, até o topo.
    Building b;
    b.x = {0, 5}, b.y = {0, 4}, b.floors = 9, b.columnB = 0.4, b.columnH = 0.6;
    auto& m = b.build();
    const auto all = columnLines(m);
    ASSERT_EQ(all.size(), 4u);
    const auto& line = lineAt(all, 0, 0);
    ASSERT_EQ(line.stretches.size(), 9u);
    EXPECT_NEAR(line.stretches[2].z0, 6, 1e-9);
    EXPECT_NEAR(line.stretches[2].z1, 9, 1e-9);
    // Vincular não muda seção nenhuma.
    const auto before = m;
    EXPECT_EQ(linkEqual(m, line), 8);
    for (const auto& [id, e] : m.elements()) EXPECT_EQ(e.section, before.elements().at(id).section);
    EXPECT_TRUE(m.sameAnalysis(before)) << "e não pede novo cálculo";
    const int s3060 = b.section(0.3, 0.6), s3040 = b.section(0.3, 0.4), s2560 = b.section(0.25, 0.6);
    set(m, {b.column.at({0, 0, 3})}, s3060);
    EXPECT_EQ(sections(m, 0, 0), (std::vector<std::string>{"40x60", "40x60", "30x60", "30x60", "30x60", "30x60", "30x60", "30x60", "30x60"}));
    set(m, {b.column.at({0, 0, 8})}, s3040);
    const std::vector<std::string> asked{"40x60", "40x60", "30x60", "30x60", "30x60", "30x60", "30x60", "30x40", "30x40"};
    EXPECT_EQ(sections(m, 0, 0), asked);
    // Mexer no meio não passa do trecho que tem seção própria.
    set(m, {b.column.at({0, 0, 3})}, s2560);
    EXPECT_EQ(sections(m, 0, 0), (std::vector<std::string>{"40x60", "40x60", "25x60", "25x60", "25x60", "25x60", "25x60", "30x40", "30x40"}));
    // Os outros pilares não foram tocados.
    EXPECT_EQ(sections(m, 5, 4), std::vector<std::string>(9, "40x60"));
}

TEST(ColumnLines, SplittingAddingAFloorAndRemovingTheBaseKeepTheLink) {
    Building b;
    b.x = {0, 5}, b.y = {0, 4}, b.floors = 3;
    auto& m = b.build();
    linkEqual(m, lineAt(columnLines(m), 0, 0));
    // Nó no meio do 2º trecho: continua um trecho só, e a metade de cima segue a de baixo.
    auto next = m;
    ASSERT_FALSE(next.addNode3d({0, 0, 4.5}, true));
    settleColumns(m, next);
    m = next;
    EXPECT_EQ(lineAt(columnLines(m), 0, 0).stretches.size(), 3u);
    const int s = b.section(0.3, 0.7);
    set(m, {b.column.at({0, 0, 2})}, s);
    const auto split = columnLines(m);  // com nome: a linha aponta para dentro dela
    for (int bar : lineAt(split, 0, 0).bars) EXPECT_EQ(sectionOf(m, bar), bar == b.column.at({0, 0, 1}) ? "20x40" : "30x70");
    // Mais um andar, ainda sem seção: fica com a do trecho de baixo.
    next = m;
    int node = 0, bar = 0;
    ASSERT_FALSE(next.addNode3d({0, 0, 12}, false, &node));
    ASSERT_FALSE(next.addElement(b.node.at({0, 0, 3}), node, &bar));
    settleColumns(m, next);
    m = next;
    EXPECT_EQ(sectionOf(m, bar), "30x70");
    EXPECT_TRUE(m.elements().at(bar).follow);
    // Sem o térreo, o de cima vira a base e mantém a seção.
    next = m;
    next.remove({}, {b.column.at({0, 0, 1})});
    settleColumns(m, next);
    EXPECT_FALSE(next.elements().at(b.column.at({0, 0, 2})).follow);
    EXPECT_EQ(sectionOf(next, b.column.at({0, 0, 2})), "30x70");
}

TEST(ColumnLines, ReadySolutionsNeverDragOtherStretches) {
    Building b;
    b.x = {0, 5}, b.y = {0, 4};
    auto& m = b.build();
    linkEqual(m, lineAt(columnLines(m), 0, 0));
    const int big = b.section(0.3, 0.6);
    auto next = m;
    ASSERT_FALSE(next.assign({b.column.at({0, 0, 1})}, std::nullopt, big));
    const auto done = settleColumns(m, next, false);
    EXPECT_EQ(done.changed, 0);
    EXPECT_EQ(sections(next, 0, 0), (std::vector<std::string>{"30x60", "20x40", "20x40"}));
    EXPECT_FALSE(next.elements().at(b.column.at({0, 0, 2})).follow);
    EXPECT_TRUE(next.elements().at(b.column.at({0, 0, 3})).follow);
}

TEST(ColumnLines, TheNineAlignmentsPutTheRightFaceInTheSamePlane) {
    for (const double roll : {0.0, std::numbers::pi / 2})
        for (int px : {-1, 0, 1})
            for (int py : {-1, 0, 1}) {
                Building b;
                b.x = {0, 5}, b.y = {0, 4}, b.floors = 3, b.columnB = 0.3, b.columnH = 0.6;
                auto& m = b.build();
                for (int k : {1, 2, 3}) ASSERT_FALSE(m.setRoll(b.column.at({0, 0, k}), roll));
                ASSERT_FALSE(m.assign({b.column.at({0, 0, 2})}, std::nullopt, b.section(0.2, 0.6)));
                ASSERT_FALSE(m.assign({b.column.at({0, 0, 3})}, std::nullopt, b.section(0.2, 0.4)));
                const auto all = columnLines(m);
                const auto& line = lineAt(all, 0, 0);
                ASSERT_FALSE(align(m, line, facesFromPlan(m, line, {px, py})));
                EXPECT_EQ(planFromFaces(m, line, alignment(m, line)), (std::array{px, py}));
                const auto shifts = solver::columnShifts(m);
                // Faces de cada trecho em planta, a partir do que o cálculo usa.
                const auto box = [&](int k) {
                    const int bar = b.column.at({0, 0, k});
                    const auto s = *sidesOf(m, line, bar);
                    const bool turned = planFromFaces(m, line, {1, 0})[0] == 0;
                    const auto move = shifts.count(bar) ? shifts.at(bar) : std::array{0.0, 0.0};
                    const double hx = s[turned ? 1 : 0] / 2, hy = s[turned ? 0 : 1] / 2;
                    return std::array{move[0] - hx, move[0] + hx, move[1] - hy, move[1] + hy};
                };
                const auto base = box(1);
                for (int k : {2, 3}) {
                    const auto up = box(k);
                    if (px) EXPECT_NEAR(up[px > 0 ? 1 : 0], base[px > 0 ? 1 : 0], 1e-12) << px << py << k;
                    else EXPECT_NEAR(up[0] + up[1], base[0] + base[1], 1e-12);
                    if (py) EXPECT_NEAR(up[py > 0 ? 3 : 2], base[py > 0 ? 3 : 2], 1e-12) << px << py << k;
                    else EXPECT_NEAR(up[2] + up[3], base[2] + base[3], 1e-12);
                }
                // 20 sobre 30 pelo centro: sobram 5 cm de cada lado.
                if (!px && !py) {
                    const bool turned = planFromFaces(m, line, {1, 0})[0] == 0;
                    EXPECT_NEAR(box(2)[turned ? 2 : 0] - base[turned ? 2 : 0], 0.05, 1e-12);
                }
            }
}

TEST(Facade, TellsCornersEdgesAndInsideColumns) {
    Building b;
    auto& m = b.build();
    const auto lines = columnLines(m);
    const auto at = positions(m, lines);
    ASSERT_EQ(lines.size(), 12u);
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const int px = lines[i].x == 0 ? -1 : lines[i].x == 15 ? 1 : 0, py = lines[i].y == 0 ? -1 : lines[i].y == 8 ? 1 : 0;
        EXPECT_EQ(at[i].plan, (std::array{px, py})) << lines[i].x << "; " << lines[i].y;
        EXPECT_EQ(at[i].place, px && py ? Place::Corner : px || py ? Place::Edge : Place::Inside);
        EXPECT_TRUE(at[i].doubts.empty()) << (at[i].doubts.empty() ? "" : at[i].doubts.front());
        EXPECT_EQ(planFromFaces(m, lines[i], at[i].faces), at[i].plan);
    }
    // Sem as lajes desenhadas, valem os vãos fechados pelas vigas.
    Building bare;
    bare.slabs = false;
    const auto& n = bare.build();
    const auto rough = positions(n, columnLines(n));
    for (std::size_t i = 0; i < rough.size(); ++i) EXPECT_EQ(rough[i].plan, at[i].plan);
}

TEST(Facade, SeesLShapesElevatorsBalconiesAndSetbacks) {
    // Prédio em L: falta o vão do canto de cima à direita; o pilar da quina fica com o canto de fora.
    Building l;
    l.stops[{3, 2}] = 0;
    auto& m = l.build();
    auto lines = columnLines(m);
    const auto of = [&](const StructuralModel& model, double x, double y) {
        const auto all = columnLines(model);
        const auto at = positions(model, all);
        return at[static_cast<std::size_t>(&lineAt(all, x, y) - all.data())];
    };
    EXPECT_EQ(of(m, 10, 4).place, Place::InnerCorner);
    EXPECT_EQ(of(m, 10, 4).plan, (std::array{1, 1}));
    EXPECT_EQ(of(m, 10, 8).place, Place::Corner);

    // Poço de elevador no vão do meio: os quatro pilares dele alinham pela face do poço.
    Building e;
    e.x = {0, 5, 7, 12}, e.y = {0, 4, 6, 10};
    e.holes = {{1, 1, 0}};
    auto& n = e.build();
    model::Elevator lift;
    lift.corners = {e.node.at({1, 1, 3}), e.node.at({2, 1, 3}), e.node.at({2, 2, 3}), e.node.at({1, 2, 3})};
    ASSERT_FALSE(n.putElevator(lift));
    EXPECT_EQ(of(n, 5, 4).place, Place::Shaft);
    EXPECT_EQ(of(n, 5, 4).plan, (std::array{1, 1}));
    EXPECT_EQ(of(n, 7, 6).plan, (std::array{-1, -1}));
    EXPECT_EQ(of(n, 0, 4).place, Place::Edge);

    // Sem elevador, o vão sem laje conta como piso, com aviso.
    Building v;
    v.x = e.x, v.y = e.y, v.holes = e.holes;
    const auto hollow = of(v.build(), 5, 4);
    EXPECT_EQ(hollow.place, Place::Inside);
    EXPECT_FALSE(hollow.doubts.empty());

    // Sacada de 1,5 m para fora da fachada de y = 0, sem pilar na ponta.
    Building s;
    auto& k = s.build();
    model::Slab out;
    out.corners = {s.node.at({1, 0, 2}), 0, 0, 0};
    out.material = s.concrete, out.thickness = 0.12;
    out.outline = {{0, -1.5}, {5, -1.5}, {5, 0}, {0, 0}};
    ASSERT_FALSE(k.putSlab(out));
    const auto balcony = of(k, 5, 0);
    EXPECT_EQ(balcony.plan, (std::array{0, -1}));
    EXPECT_EQ(balcony.place, Place::Edge);

    // Recuo: em cima, o prédio perde a fileira da direita. O pilar de x = 10 é interno embaixo e
    // fachada em cima: vale o que acontece em mais pisos, com o aviso.
    Building r;
    r.floors = 5;
    for (int j : {0, 1, 2}) r.stops[{3, j}] = 2;
    const auto set = of(r.build(), 10, 4);
    EXPECT_EQ(set.place, Place::Edge);
    EXPECT_EQ(set.plan, (std::array{1, 0}));
    EXPECT_FALSE(set.doubts.empty());
}

TEST(FloorTypes, AChangeInAnyFloorGoesToTheOthers) {
    Building b;
    b.floors = 5;
    auto& m = b.build();
    ASSERT_FALSE(m.putFloorType({0, "Tipo", {6, 9, 12}}));
    const auto same = [&] {
        for (double z : {9.0, 12.0}) EXPECT_FALSE(difference(m, 6, z).any()) << z;
    };
    same();
    const auto first = m;
    // Seção de uma viga, no piso do meio; o térreo e a cobertura não mudam.
    const int s = b.section(0.2, 0.7);
    sync(m, [&](auto& n) { ASSERT_FALSE(n.assign({b.alongX.at({1, 1, 3})}, std::nullopt, s)); }, 2);
    for (int k : {2, 3, 4}) EXPECT_EQ(sectionOf(m, b.alongX.at({1, 1, k})), "20x70");
    for (int k : {1, 5}) EXPECT_EQ(sectionOf(m, b.alongX.at({1, 1, k})), "20x50");
    same();
    // Carga nova, na viga e no nó.
    sync(m, [&](auto& n) {
        model::Load q{0, model::LoadType::Distributed, -7e3};
        ASSERT_FALSE(n.addLoadOnElement(q, b.alongY.at({0, 0, 2}), 0.5, 3));
        ASSERT_FALSE(n.addLoadOnNode({0, model::LoadType::PointForce, -20e3}, b.node.at({1, 1, 2})));
    }, 2);
    EXPECT_EQ(m.loads().size(), 6u);
    same();
    // Laje mais grossa e outra que sai.
    sync(m, [&](auto& n) {
        auto slab = n.slabs().at(b.plate.at({0, 0, 4}));
        slab.thickness = 0.16;
        ASSERT_FALSE(n.putSlab(slab));
        n.removeSlab(b.plate.at({2, 1, 4}));
    }, 2);
    for (int k : {2, 3}) {
        EXPECT_DOUBLE_EQ(m.slabs().at(b.plate.at({0, 0, k})).thickness, 0.16);
        EXPECT_FALSE(m.slabs().count(b.plate.at({2, 1, k})));
    }
    EXPECT_DOUBLE_EQ(m.slabs().at(b.plate.at({0, 0, 5})).thickness, 0.12);
    same();
    // Viga nova no meio de um vão: divide as duas em que se apoia, também nos outros pisos.
    sync(m, [&](auto& n) {
        int a = 0, c = 0, made = 0;
        ASSERT_FALSE(n.addNode3d({2.5, 0, 6}, true, &a));
        ASSERT_FALSE(n.addNode3d({2.5, 4, 6}, true, &c));
        ASSERT_FALSE(n.addElement(a, c, &made));
        ASSERT_FALSE(n.assign({made}, b.concrete, s));
    }, 2);
    same();
    EXPECT_TRUE(m.nodeAtPoint({2.5, 4, 12}));
    EXPECT_FALSE(m.nodeAtPoint({2.5, 4, 15}));
    EXPECT_EQ(m.elements().size(), first.elements().size() + 9);
    // As duas vigas que se apoiavam numa excluída continuam; a excluída sai de todos.
    sync(m, [&](auto& n) { n.remove({}, {b.alongX.at({2, 2, 3})}); }, 2);
    for (int k : {2, 3, 4}) EXPECT_FALSE(m.elements().count(b.alongX.at({2, 2, k})));
    EXPECT_TRUE(m.elements().count(b.alongX.at({2, 2, 1})));
    same();
    // Nó arrastado leva os pares, e as vigas são as mesmas (mesmos números).
    const int moved = *m.nodeAtPoint({2.5, 4, 9});
    const auto bars = m.elementsOf(*m.nodeAtPoint({2.5, 4, 12}));
    sync(m, [&](auto& n) { ASSERT_FALSE(n.moveNode3d(moved, {2.8, 4, 9})); });
    EXPECT_EQ(m.elementsOf(*m.nodeAtPoint({2.8, 4, 12})), bars);
    same();
    // Pilares e apoios não entram.
    for (const auto& [id, e] : first.elements())
        if (first.vertical(id)) EXPECT_EQ(m.elements().at(id), e);
    EXPECT_EQ(m.supports(), first.supports());
}

TEST(FloorTypes, ChangesInSeveralFloorsAddUpAndTheLargerSectionWins) {
    Building b;
    b.floors = 3;
    auto& m = b.build();
    ASSERT_FALSE(m.putFloorType({0, "Tipo", {3, 6, 9}}));
    const int s60 = b.section(0.2, 0.6), s80 = b.section(0.2, 0.8);
    sync(m, [&](auto& n) {
        ASSERT_FALSE(n.assign({b.alongX.at({0, 0, 1})}, std::nullopt, s60));
        ASSERT_FALSE(n.assign({b.alongX.at({1, 0, 2})}, std::nullopt, s80));
        ASSERT_FALSE(n.assign({b.alongY.at({0, 0, 1})}, std::nullopt, s60));
        ASSERT_FALSE(n.assign({b.alongY.at({0, 0, 2})}, std::nullopt, s80));
        ASSERT_FALSE(n.assign({b.alongY.at({0, 0, 3})}, std::nullopt, s60));
        // A mesma carga posta nos três de uma vez continua uma só em cada.
        for (int k : {1, 2, 3}) ASSERT_FALSE(n.addLoadOnElement({0, model::LoadType::Distributed, -5e3}, b.alongX.at({2, 0, k}), 0, 5));
    });
    for (int k : {1, 2, 3}) {
        EXPECT_EQ(sectionOf(m, b.alongX.at({0, 0, k})), "20x60");
        EXPECT_EQ(sectionOf(m, b.alongX.at({1, 0, k})), "20x80");
        EXPECT_EQ(sectionOf(m, b.alongY.at({0, 0, k})), "20x80");
    }
    EXPECT_EQ(m.loads().size(), 3u);
}

TEST(FloorTypes, CopyingAFloorTellsWhatChangesAndWindStaysOut) {
    Building b;
    b.floors = 3;
    auto& m = b.build();
    ASSERT_FALSE(m.assign({b.alongX.at({0, 0, 2})}, std::nullopt, b.section(0.2, 0.7)));
    m.removeSlab(b.plate.at({0, 0, 3}));
    model::Load wind{0, model::LoadType::PointForce, 5e3};
    wind.direction = model::LoadDirection::X, wind.action = model::Action::WindXPlus, wind.origin = model::LoadOrigin::Wind;
    ASSERT_FALSE(m.addLoadOnNode(wind, b.node.at({0, 0, 3})));
    const auto told = difference(m, 6, 9);
    EXPECT_EQ(told.beamsChanged, 1);
    EXPECT_EQ(told.slabsAdded, 1);
    EXPECT_EQ(told.beamsAdded + told.beamsRemoved + told.slabsRemoved + told.loadsAdded + told.loadsRemoved, 0) << "o vento é de cada piso";
    std::vector<std::string> problems;
    const auto kept = m.slabs().at(b.plate.at({1, 0, 3}));
    copyFloor(m, 6, 9, problems);
    EXPECT_TRUE(problems.empty());
    EXPECT_FALSE(difference(m, 6, 9).any());
    EXPECT_EQ(m.loads().size(), 1u);
    EXPECT_EQ(m.slabs().at(b.plate.at({1, 0, 3})), kept) << "o que já era igual não é refeito";
    EXPECT_EQ(floors(m).size(), 3u);
    EXPECT_EQ(floors(m)[1].beams, 17);
}

TEST(FloorTypes, AnEmptiedFloorLeavesTheTypeInsteadOfEmptyingTheOthers) {
    Building b;
    b.floors = 4;
    auto& m = b.build();
    ASSERT_FALSE(m.putFloorType({0, "Tipo", {6, 9, 12}}));
    const auto drop = [&](int k) {
        return [&b, k](StructuralModel& n) {
            std::vector<int> nodes;
            for (const auto& [key, id] : b.node)
                if (std::get<2>(key) == k) nodes.push_back(id);
            n.remove(nodes, {});
        };
    };
    sync(m, drop(4), 0);
    ASSERT_EQ(m.floorTypes().size(), 1u);
    EXPECT_EQ(m.floorTypes().begin()->second.levels, (std::vector<double>{6, 9}));
    EXPECT_EQ(floors(m).size(), 3u);
    EXPECT_EQ(floors(m)[2].beams, 17);
    sync(m, drop(3), 0);
    EXPECT_TRUE(m.floorTypes().empty());
    EXPECT_EQ(floors(m)[1].beams, 17);
}

TEST(FloorTypes, LinksAndTypesAreSavedAndOldFilesStayTheSame) {
    Building b;
    persistence::Project p;
    p.model = b.build();
    const auto plain = persistence::toJson(p);
    EXPECT_EQ(plain.find("floorTypes"), std::string::npos);
    EXPECT_EQ(plain.find("follow"), std::string::npos);
    for (const auto& line : columnLines(p.model)) linkEqual(p.model, line);
    ASSERT_FALSE(p.model.putFloorType({0, "Tipo A", {9, 6}, false}));
    const auto text = persistence::toJson(p);
    const auto back = persistence::fromJson(text);
    EXPECT_EQ(back.model, p.model);
    EXPECT_FALSE(back.model.floorTypes().at(1).sameSteel);
    EXPECT_EQ(back.model.floorTypes().at(1).levels, (std::vector<double>{6, 9}));
    const auto version = [](const std::string& t) { return t.substr(t.find("formatVersion"), 24); };
    EXPECT_EQ(version(text), version(plain));
    // Regras do tipo.
    auto m = p.model;
    EXPECT_TRUE(m.putFloorType({0, "Outro", {6, 3}})) << "um piso só fica num tipo";
    EXPECT_TRUE(m.putFloorType({0, "Outro", {3}}));
    auto broken = text;
    broken.replace(broken.find("\"levels\""), 8, "\"levelz\"");
    EXPECT_THROW(persistence::fromJson(broken), std::runtime_error);
}
