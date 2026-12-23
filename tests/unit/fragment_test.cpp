// Copiar e colar: o que vai junto, onde cai e o que não se repete.
#include "core/model/Fragment.h"

#include <gtest/gtest.h>

namespace model = viga::model;
using model::Load;
using model::LoadType;
using model::Point3;

namespace {
// Um andar: dois pilares engastados de 3 m e uma viga de 5 m em cima, carregada.
model::StructuralModel storey() {
    model::StructuralModel m;
    m.addExampleLibrary();
    for (const Point3 p : {Point3{0, 0, 0}, Point3{0, 0, 3}, Point3{5, 0, 3}, Point3{5, 0, 0}})
        EXPECT_FALSE(m.addNode3d(p, false));
    for (const auto& [a, b] : {std::pair{1, 2}, std::pair{2, 3}, std::pair{4, 3}}) EXPECT_FALSE(m.addElement(a, b));
    EXPECT_FALSE(m.assign({1, 2, 3}, 2, 1));
    EXPECT_FALSE(m.setSupport(1, model::kFixed));
    EXPECT_FALSE(m.setSupport(4, model::kFixed));
    Load load{0, LoadType::Distributed, -10e3};
    EXPECT_FALSE(m.addLoadOnElement(load, 2, 0, 5));
    return m;
}

model::Selection all(const model::StructuralModel& m) {
    model::Selection s;
    for (const auto& [id, n] : m.nodes()) s.nodes.insert(id);
    for (const auto& [id, e] : m.elements()) s.elements.insert(id);
    for (const auto& [id, support] : m.supports()) s.supports.insert(id);
    return s;
}
}

TEST(Fragment, StacksStoreysWithoutDuplicatingNodesOrSupports) {
    auto m = storey();
    const auto copied = model::copyFragment(m, all(m));
    EXPECT_EQ(copied.base(), (Point3{0, 0, 0}));
    const auto report = model::paste(m, copied, {0, 0, 3}, 2);
    EXPECT_EQ(m.nodes().size(), 8u);       // 4 + 2 por andar
    EXPECT_EQ(m.elements().size(), 9u);    // 3 por andar
    EXPECT_EQ(m.supports().size(), 2u);    // só os da base
    EXPECT_EQ(m.loads().size(), 3u);
    EXPECT_EQ(report.mergedNodes, 4);
    EXPECT_EQ(report.skippedSupports, 4);
    EXPECT_TRUE(m.validate().empty());
    for (const auto& [id, e] : m.elements()) EXPECT_EQ(e.section, 1) << id;
}

TEST(Fragment, DoesNotRepeatExistingBarsOrTheirLoads) {
    auto m = storey();
    const auto copied = model::copyFragment(m, all(m));
    const auto report = model::paste(m, copied, {0, 0, 0});
    EXPECT_FALSE(report.changed());
    EXPECT_EQ(report.skippedBars, 3);
    EXPECT_EQ(m.loads().size(), 1u);
}

TEST(Fragment, TranslatesInPlanKeepingPropertiesAndSupports) {
    auto m = storey();
    EXPECT_FALSE(m.setReleases(2, model::kReleaseMoment, 0));
    const auto report = model::paste(m, model::copyFragment(m, all(m)), {0, 4, 0});
    EXPECT_EQ(report.elements.size(), 3u);
    EXPECT_EQ(report.supports, 2);
    EXPECT_EQ(m.supports().size(), 4u);
    const auto beam = m.element3d({2.5, 4, 3});
    ASSERT_TRUE(beam);
    EXPECT_EQ(m.elements().at(*beam).releaseStart, model::kReleaseMoment);
    EXPECT_TRUE(m.spatial());
}

TEST(Fragment, CopiesOnlyWhatIsSelected) {
    auto m = storey();
    model::Selection beam;
    beam.elements = {2};
    const auto copied = model::copyFragment(m, beam);
    EXPECT_EQ(copied.bars.size(), 1u);
    EXPECT_EQ(copied.supportCount(), 0);
    EXPECT_EQ(copied.loads.size(), 1u);
    const auto report = model::paste(m, copied, {0, 0, 2}, 1, {false, true});
    EXPECT_EQ(report.elements.size(), 1u);
    EXPECT_TRUE(report.loads.empty());
}

TEST(Fragment, PastesASupportAloneOnAnExistingNode) {
    auto m = storey();
    model::Selection support;
    support.supports = {1};
    const auto copied = model::copyFragment(m, support);
    EXPECT_EQ(copied.base(), (Point3{0, 0, 0}));
    const auto report = model::paste(m, copied, {5, 0, 3});  // sobre o nó 3
    EXPECT_EQ(report.supports, 1);
    EXPECT_TRUE(m.supports().count(3));
}

TEST(Fragment, SplitsATrapezoidalLoadWhenOnlyPartIsCopied) {
    model::StructuralModel m;
    m.addExampleLibrary();
    for (double x : {0.0, 2.0, 6.0}) EXPECT_FALSE(m.addNode3d({x, 0, 0}, false));
    EXPECT_FALSE(m.addElement(1, 2));
    EXPECT_FALSE(m.addElement(2, 3));
    Load load{0, LoadType::Distributed, -6e3};
    load.valueEnd = -12e3;
    EXPECT_FALSE(m.addLoad3d(load, {0, 0, 0}, {6, 0, 0}));
    model::Selection second;
    second.elements = {2};
    const auto report = model::paste(m, model::copyFragment(m, second), {0, 0, 3});
    ASSERT_EQ(report.loads.size(), 1u);
    const auto& made = m.loads().at(*report.loads.begin());
    EXPECT_NEAR(made.value, -8e3, 1e-6);
    EXPECT_NEAR(made.endValue(), -12e3, 1e-6);
}
