// Orientação dos apoios: automática, giro de 90° e gravação no projeto.
#include "core/model/StructuralModel.h"
#include "persistence/ProjectSerializer.h"

#include <gtest/gtest.h>

using namespace viga::model;

namespace {
// Pórtico: pilar esquerdo (N1-N2), viga (N2-N3) e um balanço horizontal à direita.
StructuralModel portal() {
    StructuralModel m;
    EXPECT_FALSE(m.addNodeAt(0, 0, false));
    EXPECT_FALSE(m.addNodeAt(0, 3, false));
    EXPECT_FALSE(m.addNodeAt(5, 3, false));
    EXPECT_FALSE(m.addElement(1, 2));
    EXPECT_FALSE(m.addElement(2, 3));
    return m;
}
StructuralModel bar(Point a, Point b) {
    StructuralModel m;
    EXPECT_FALSE(m.addNodeAt(a.x, a.y, false));
    EXPECT_FALSE(m.addNodeAt(b.x, b.y, false));
    EXPECT_FALSE(m.addElement(1, 2));
    return m;
}
Facing facing(StructuralModel m, NodeId node, Support s) {
    EXPECT_FALSE(m.setSupport(node, s));
    return m.supportFacing(node);
}
}

TEST(SupportFacing, AutomaticPointsAwayFromBars) {
    const auto beam = bar({0, 0}, {5, 0});
    EXPECT_EQ(facing(beam, 1, kFixed), Facing::Left);
    EXPECT_EQ(facing(beam, 2, kFixed), Facing::Right);
    EXPECT_EQ(facing(beam, 1, kPinned), Facing::Down);
    EXPECT_EQ(facing(beam, 2, kRoller), Facing::Down);
    EXPECT_EQ(facing(beam, 1, {true, false, false}), Facing::Left);
    EXPECT_EQ(facing(beam, 2, {true, false, false}), Facing::Right);
    // Pilar: na base para baixo, no topo para cima.
    const auto column = bar({0, 0}, {0, 3});
    for (const Support s : {kFixed, kPinned, kRoller}) {
        EXPECT_EQ(facing(column, 1, s), Facing::Down);
        EXPECT_EQ(facing(column, 2, s), Facing::Up);
    }
    // Canto do pórtico: há barras para baixo e para a direita.
    EXPECT_EQ(facing(portal(), 2, kPinned), Facing::Up);
    EXPECT_EQ(facing(portal(), 2, {true, false, false}), Facing::Left);
}

TEST(SupportFacing, RotationTurnsSymbolAndSingleRestraint) {
    auto m = bar({0, 0}, {0, 3});
    ASSERT_FALSE(m.setSupport(2, kRoller));  // topo do pilar: para cima, trava Y
    const Facing order[] = {Facing::Right, Facing::Down, Facing::Left, Facing::Up};
    for (int i = 0; i < 4; ++i) {
        ASSERT_FALSE(m.rotateSupport(2));
        EXPECT_EQ(m.supportFacing(2), order[i]);
        const bool sideways = order[i] == Facing::Right || order[i] == Facing::Left;
        EXPECT_EQ(m.supports().at(2), (Support{sideways, !sideways, false}));
    }
    // Engaste e articulado giram só o desenho.
    for (const Support s : {kFixed, kPinned}) {
        ASSERT_FALSE(m.setSupport(1, s));
        ASSERT_FALSE(m.rotateSupport(1));
        EXPECT_EQ(m.supportFacing(1), Facing::Left);
        EXPECT_EQ(m.supports().at(1), s);
    }
    // Repetir os mesmos travamentos conserva o giro; outros voltam ao automático.
    ASSERT_FALSE(m.setSupport(1, kPinned));
    EXPECT_EQ(m.supportFacing(1), Facing::Left);
    ASSERT_FALSE(m.setSupport(1, kFixed));
    EXPECT_EQ(m.supportFacing(1), Facing::Down);
    // Só rotação é simétrico; sem apoio, recusa; excluir o nó esquece o giro.
    ASSERT_FALSE(m.setSupport(1, {false, false, true}));
    ASSERT_FALSE(m.rotateSupport(1));
    EXPECT_TRUE(m.chosenFacings().count(1) == 0);
    ASSERT_FALSE(m.setSupport(1, {}));
    EXPECT_TRUE(m.rotateSupport(1));
    ASSERT_FALSE(m.rotateSupport(2));
    m.remove({2}, {});
    EXPECT_TRUE(m.chosenFacings().empty());
}

TEST(SupportFacing, ProjectFileKeepsOrientation) {
    viga::persistence::Project p;
    p.model = bar({0, 0}, {4, 0});
    ASSERT_FALSE(p.model.setSupport(1, kFixed));
    ASSERT_FALSE(p.model.setSupport(2, kRoller));
    ASSERT_FALSE(p.model.rotateSupport(1));
    const auto text = viga::persistence::toJson(p);
    EXPECT_NE(text.find("\"facing\": \"up\""), std::string::npos);
    EXPECT_EQ(viga::persistence::fromJson(text).model, p.model);
    // Orientação que contradiz o travamento é arquivo inválido.
    auto broken = text;
    broken.replace(broken.find("\"facing\": \"up\""), 14, "\"facing\": \"to\"");
    EXPECT_THROW(viga::persistence::fromJson(broken), std::exception);
    EXPECT_FALSE(p.model.insertFacing(2, Facing::Left));
}
