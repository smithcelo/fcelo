#include "persistence/ProjectSerializer.h"

#include <gtest/gtest.h>

using namespace viga::model;

namespace {
// N1(0) – N2(4) – N3(10)
StructuralModel beam() {
    StructuralModel m;
    for (double x : {0.0, 4.0, 10.0}) m.addNode(x, false);
    m.addElement(1, 2);
    m.addElement(2, 3);
    return m;
}
}

TEST(Supports, IndependentRestraintsAndRemoval) {
    auto m = beam();
    ASSERT_FALSE(m.setSupport(1, kFixed));
    ASSERT_FALSE(m.setSupport(2, kRoller));
    ASSERT_FALSE(m.setSupport(3, kGuided));
    EXPECT_TRUE(m.supports().at(1).ux && m.supports().at(1).uy && m.supports().at(1).rz);
    EXPECT_FALSE(m.supports().at(2).ux);
    EXPECT_FALSE(m.supports().at(3).ux);
    ASSERT_FALSE(m.setSupport(2, {}));
    EXPECT_EQ(m.supports().count(2), 0u);
    EXPECT_TRUE(m.setSupport(9, kRoller));
}

TEST(Hinges, OnlyBetweenTwoElementsAndWithoutConflicts) {
    auto m = beam();
    EXPECT_TRUE(m.setHinge(1, true));  // extremidade
    ASSERT_FALSE(m.setSupport(2, kFixed));
    EXPECT_TRUE(m.setHinge(2, true));  // engaste no nó
    ASSERT_FALSE(m.setSupport(2, kRoller));
    ASSERT_FALSE(m.setHinge(2, true));
    EXPECT_TRUE(m.setSupport(2, kGuided));
    EXPECT_TRUE(m.addLoad(LoadType::PointMoment, 4, 4, 1000));
    EXPECT_FALSE(m.addLoad(LoadType::PointForce, 4, 4, -1000));
}

TEST(Loads, PlacementOnNodesAndElements) {
    auto m = beam();
    ASSERT_FALSE(m.addLoad(LoadType::PointForce, 4, 4, -5000));
    EXPECT_EQ(m.loads().at(1).node, 2);
    ASSERT_FALSE(m.addLoad(LoadType::PointMoment, 7, 7, 3000));
    EXPECT_EQ(m.loads().at(2).segments, (std::vector<Segment>{{2, 3, 3}}));
    ASSERT_FALSE(m.addLoad(LoadType::Distributed, 9, 1, -2000));  // ordem trocada
    EXPECT_EQ(m.loads().at(3).segments, (std::vector<Segment>{{1, 1, 4}, {2, 0, 5}}));
    EXPECT_EQ(m.loadSpan(3), (std::pair<double, double>{1, 9}));
    EXPECT_TRUE(m.addLoad(LoadType::PointForce, 11, 11, -1));
    EXPECT_TRUE(m.addLoad(LoadType::Distributed, 8, 12, -1));
    EXPECT_TRUE(m.addLoad(LoadType::Distributed, 2, 2, -1));
    EXPECT_TRUE(m.addLoad(LoadType::PointForce, 1, 1, 0));
    EXPECT_EQ(m.loads().size(), 3u);
    ASSERT_FALSE(m.moveLoad(1, 6, 6));
    EXPECT_EQ(m.loads().at(1).node, 0);
    EXPECT_TRUE(m.moveLoad(1, -3, -3));
    EXPECT_EQ(m.loadSpan(1).first, 6);
}

TEST(Loads, SplittingAnElementKeepsPositions) {
    auto m = beam();
    m.addLoad(LoadType::PointForce, 6, 6, -1);
    m.addLoad(LoadType::PointForce, 7, 7, -1);
    m.addLoad(LoadType::PointForce, 9, 9, -1);
    m.addLoad(LoadType::Distributed, 5, 8, -1);
    NodeId created = 0;
    ASSERT_FALSE(m.addNode(7, true, &created));
    EXPECT_EQ(m.loadSpan(1).first, 6);
    EXPECT_EQ(m.loads().at(2).node, created);
    EXPECT_EQ(m.loadSpan(3).first, 9);
    EXPECT_EQ(m.loads().at(4).segments.size(), 2u);
    EXPECT_EQ(m.loadSpan(4), (std::pair<double, double>{5, 8}));
    EXPECT_TRUE(m.diagnose().empty());
}

TEST(Loads, GeometryEditsAreDiagnosed) {
    auto m = beam();
    m.addLoad(LoadType::PointForce, 9, 9, -1);
    m.setHinge(2, true);
    ASSERT_FALSE(m.moveNode(3, 7));
    EXPECT_FALSE(m.loadInside(1));
    EXPECT_EQ(m.diagnose().size(), 1u);
    m.remove({}, {1});
    EXPECT_EQ(m.diagnose().size(), 2u);  // a rótula ficou em uma extremidade
}

TEST(Loads, DeletingRemovesDependents) {
    auto m = beam();
    m.setSupport(3, kRoller);
    m.addLoad(LoadType::PointForce, 10, 10, -1);
    m.addLoad(LoadType::Distributed, 0, 10, -1);
    m.addLoad(LoadType::PointForce, 2, 2, -1);
    m.remove({3}, {});
    EXPECT_TRUE(m.supports().empty());
    EXPECT_EQ(m.loads().count(1), 0u);
    EXPECT_EQ(m.loads().at(2).segments.size(), 1u);
    EXPECT_EQ(m.loads().count(3), 1u);
}

TEST(Loads, SavedAndReopened) {
    viga::persistence::Project p;
    p.model = beam();
    p.model.setSupport(1, kFixed);
    p.model.setSupport(3, kRoller);
    p.model.setHinge(2, true);
    p.model.addLoad(LoadType::Distributed, 0, 10, -10000);
    p.model.addLoad(LoadType::PointMoment, 6, 6, 5000);
    const auto text = viga::persistence::toJson(p);
    EXPECT_EQ(viga::persistence::fromJson(text).model, p.model);
    auto broken = text;
    broken.replace(broken.find("\"point_moment\""), 14, "\"other\"");
    EXPECT_THROW(viga::persistence::fromJson(broken), std::runtime_error);
}

TEST(Loads, PointMomentSignNodeAndFile) {
    viga::persistence::Project p;
    p.model = beam();
    ASSERT_FALSE(p.model.addLoad(LoadType::PointMoment, 4, 4, -7000));  // horário, sobre N2
    EXPECT_EQ(p.model.loads().at(1).node, 2);
    EXPECT_DOUBLE_EQ(p.model.loads().at(1).value, -7000);
    EXPECT_EQ(viga::persistence::fromJson(viga::persistence::toJson(p)).model, p.model);
}

TEST(Loads, PartialDistributedSegmentsAndFile) {
    viga::persistence::Project p;
    p.model = beam();
    ASSERT_FALSE(p.model.addLoad(LoadType::Distributed, 2, 6, -3000));
    EXPECT_EQ(p.model.loads().at(1).segments, (std::vector<Segment>{{1, 2, 4}, {2, 0, 2}}));
    EXPECT_EQ(viga::persistence::fromJson(viga::persistence::toJson(p)).model, p.model);
}
