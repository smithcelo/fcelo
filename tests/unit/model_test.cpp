#include "core/model/StructuralModel.h"
#include "core/model/Fragment.h"
#include "core/units/Number.h"
#include "persistence/ProjectSerializer.h"
#include "visualization/Camera.h"
#include "visualization/SnapGrid.h"

#include <gtest/gtest.h>

#include <filesystem>

using namespace viga;
using model::StructuralModel;

namespace {
StructuralModel beam(std::initializer_list<double> xs) {
    StructuralModel m;
    for (double x : xs) EXPECT_FALSE(m.addNode(x, false));
    return m;
}
}

TEST(Model, NodesAreUniqueAndOnAxis) {
    auto m = beam({0, 5});
    EXPECT_TRUE(m.addNode(5.0000001, false));  // dentro da tolerância
    EXPECT_TRUE(m.addNode(1e9, false));
    EXPECT_EQ(m.nodes().size(), 2u);
    EXPECT_EQ(m.nodes().at(2).y, 0.0);
    EXPECT_TRUE(m.validate().empty());
}

TEST(Model, ElementsAreOrientedAndNeverOverlap) {
    auto m = beam({6, 0, 3});  // N1=6, N2=0, N3=3
    EXPECT_TRUE(m.addElement(1, 1));
    EXPECT_TRUE(m.addElement(2, 1));   // passaria por cima de N3
    ASSERT_FALSE(m.addElement(3, 2));  // informado da direita para a esquerda
    EXPECT_EQ(m.elements().at(1).start, 2);
    EXPECT_EQ(m.elements().at(1).end, 3);
    EXPECT_TRUE(m.addElement(2, 3));   // duplicado
    ASSERT_FALSE(m.addElement(3, 1));
    EXPECT_DOUBLE_EQ(m.length(1), 3);
    EXPECT_DOUBLE_EQ(m.length(2), 3);
}

TEST(Model, NodeOnElementSplitsOnlyWhenAsked) {
    auto m = beam({0, 10});
    ASSERT_FALSE(m.addElement(1, 2));
    EXPECT_TRUE(m.addNode(4, false));
    EXPECT_EQ(m.nodes().size(), 2u);
    ASSERT_FALSE(m.addNode(4, true));
    ASSERT_EQ(m.elements().size(), 2u);
    EXPECT_DOUBLE_EQ(m.length(1), 4);
    EXPECT_DOUBLE_EQ(m.length(2), 6);
    EXPECT_TRUE(m.validate().empty());
}

TEST(Model, MovingKeepsTopology) {
    auto m = beam({0, 3, 6});
    ASSERT_FALSE(m.addElement(1, 2));
    ASSERT_FALSE(m.addElement(2, 3));
    const auto before = m;
    EXPECT_TRUE(m.moveNode(2, 6));   // coincidiria com N3
    EXPECT_TRUE(m.moveNode(2, 8));   // inverteria um elemento sobre o outro
    EXPECT_EQ(m, before);
    ASSERT_FALSE(m.moveNode(2, 4.5));
    EXPECT_DOUBLE_EQ(m.length(1), 4.5);
}

TEST(Model, RemovingNodeRemovesItsElements) {
    auto m = beam({0, 3, 6});
    ASSERT_FALSE(m.addElement(1, 2));
    ASSERT_FALSE(m.addElement(2, 3));
    m.remove({}, {1});
    EXPECT_EQ(m.nodes().size(), 3u);
    EXPECT_EQ(m.elements().size(), 1u);
    m.remove({2}, {});
    EXPECT_EQ(m.nodes().size(), 2u);
    EXPECT_TRUE(m.elements().empty());
}

TEST(Snap, RoundsToGridWhenEnabled) {
    view::SnapGrid s;
    EXPECT_DOUBLE_EQ(s.apply(2.4), 2);
    EXPECT_DOUBLE_EQ(s.apply(2.6), 3);
    EXPECT_DOUBLE_EQ(s.apply(-0.2), 0);
    s.spacing = 0.25;
    EXPECT_DOUBLE_EQ(s.apply(2.6), 2.5);
    s.enabled = false;
    EXPECT_DOUBLE_EQ(s.apply(2.613), 2.613);
}

TEST(Number, AcceptsCommaOrPoint) {
    EXPECT_DOUBLE_EQ(*units::parseDecimal("0,5"), 0.5);
    EXPECT_DOUBLE_EQ(*units::parseDecimal(" -2.25 "), -2.25);
    for (const char* bad : {"", "abc", "1.234,5", "2m", "1,2,3", "inf"})
        EXPECT_FALSE(units::parseDecimal(bad)) << bad;
    EXPECT_EQ(units::formatDecimal(2.5), "2,5");
    EXPECT_EQ(units::formatDecimal(-0.0), "0");
}

TEST(Camera, ScreenAndWorldAreInverse) {
    view::Camera c;
    c.setViewport({800, 600});
    c.fit(0, 10);
    EXPECT_DOUBLE_EQ(c.scale(), 64);
    EXPECT_NEAR(c.toScreen({0, 0}).x(), 80, 1e-9);
    EXPECT_NEAR(c.toScreen({10, 0}).x(), 720, 1e-9);
    const QPointF cursor(123, 45), before = c.toWorld(cursor);
    c.zoomAt(cursor, 2.5);
    EXPECT_NEAR(c.toWorld(cursor).x(), before.x(), 1e-9);
    EXPECT_NEAR(c.toWorld(cursor).y(), before.y(), 1e-9);
    const QPointF onScreen = c.toScreen({3, 1});
    c.pan({10, -7});
    EXPECT_NEAR(c.toScreen({3, 1}).x(), onScreen.x() + 10, 1e-9);
    EXPECT_NEAR(c.toScreen({3, 1}).y(), onScreen.y() - 7, 1e-9);
}

TEST(Model, BeamsAreNamedVAndColumnsP) {
    viga::model::StructuralModel m;
    for (const auto& at : {viga::model::Point3{0, 0, 0}, {0, 0, 3}, {4, 0, 3}, {4, 0, 0}, {4, 3, 3}, {8, 0, 6}})
        ASSERT_FALSE(m.addNode3d(at, false));
    ASSERT_FALSE(m.addElement(1, 2));  // pilar
    ASSERT_FALSE(m.addElement(2, 3));  // viga
    ASSERT_FALSE(m.addElement(4, 3));  // pilar
    ASSERT_FALSE(m.addElement(3, 5));  // viga em profundidade
    ASSERT_FALSE(m.addElement(3, 6));  // inclinada
    EXPECT_EQ(m.elementNames({1, 2, 3, 4, 5}), "P1, V1, P2, V2, E1");
    m.remove({}, {1});
    EXPECT_EQ(m.elementName(3), "P1");
}

TEST(Model, GroupsFollowSplitCopyAndTheFile) {
    viga::persistence::Project p;
    auto& m = p.model;
    m.addNode3d({0, 0, 0}, false);
    m.addNode3d({6, 0, 0}, false);
    ASSERT_FALSE(m.addElement(1, 2));
    int group = 0;
    ASSERT_FALSE(m.putGroup(0, "Vigas externas", &group));
    EXPECT_TRUE(m.putGroup(0, "Vigas externas"));
    EXPECT_TRUE(m.putGroup(0, " "));
    EXPECT_TRUE(m.setGroup({1}, 99));
    ASSERT_FALSE(m.setGroup({1}, group));
    // As duas partes de uma barra dividida continuam no grupo.
    ASSERT_FALSE(m.addNode3d({2, 0, 0}, true));
    ASSERT_EQ(m.elements().size(), 2u);
    for (const auto& [id, e] : m.elements()) EXPECT_EQ(e.group, group);
    // Só os grupos mudaram: o cálculo continua valendo.
    auto other = m;
    other.removeGroup(group);
    EXPECT_FALSE(other == m);
    EXPECT_TRUE(other.sameAnalysis(m));
    EXPECT_EQ(other.elements().begin()->second.group, 0);
    other.setRoll(1, 0.5);
    EXPECT_FALSE(other.sameAnalysis(m));
    // Cópia colada fica no mesmo grupo.
    const auto fragment = viga::model::copyFragment(m, {{}, {1, 2}, {}, {}});
    const auto pasted = viga::model::paste(m, fragment, {0, 0, 3});
    ASSERT_EQ(pasted.elements.size(), 2u);
    for (const auto& [id, e] : m.elements()) EXPECT_EQ(e.group, group);
    // A mesma barra em vários grupos; sair de um não mexe nos outros.
    int second = 0, third = 0;
    ASSERT_FALSE(m.putGroup(0, "Fachada", &second));
    ASSERT_FALSE(m.putGroup(0, "Revisar", &third));
    ASSERT_FALSE(m.joinGroup({1}, third));
    ASSERT_FALSE(m.joinGroup({1}, second));
    ASSERT_FALSE(m.joinGroup({1}, second)) << "entrar duas vezes não repete";
    EXPECT_EQ(groupsOf(m.elements().at(1)), (std::vector<int>{group, second, third}));
    EXPECT_TRUE(other.sameAnalysis(other) && m.sameAnalysis(m));
    auto fewer = m;
    ASSERT_FALSE(fewer.joinGroup({1}, group, false));
    EXPECT_EQ(groupsOf(fewer.elements().at(1)), (std::vector<int>{second, third}));
    fewer.removeGroup(third);
    EXPECT_EQ(groupsOf(fewer.elements().at(1)), std::vector<int>{second});
    EXPECT_TRUE(fewer.sameAnalysis(m));
    EXPECT_TRUE(m.joinGroup({1}, 99));
    // Ida e volta pelo arquivo.
    const auto file = std::filesystem::temp_directory_path() / "sigma_grupos.viga";
    viga::persistence::save(file, p);
    EXPECT_TRUE(viga::persistence::load(file).model == m);
    std::filesystem::remove(file);
}
