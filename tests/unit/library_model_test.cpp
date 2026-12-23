#include "core/units/Number.h"
#include "persistence/ProjectSerializer.h"

#include <gtest/gtest.h>

using namespace viga;
using model::StructuralModel;

namespace {
// Dois elementos, com a biblioteca de exemplo.
StructuralModel beam() {
    StructuralModel m;
    m.addExampleLibrary();
    for (double x : {0.0, 4.0, 10.0}) m.addNode(x, false);
    m.addElement(1, 2);
    m.addElement(2, 3);
    m.assign({1, 2}, 1, 1);
    return m;
}
}

TEST(Library, MaterialRules) {
    auto m = beam();
    const auto before = m;
    EXPECT_TRUE(m.putMaterial({0, "  ", 1e9}));
    EXPECT_TRUE(m.putMaterial({0, "x", 0}));
    EXPECT_TRUE(m.putMaterial({0, "x", -1}));
    EXPECT_TRUE(m.putMaterial({0, m.materials().at(1).name, 1e9}));
    EXPECT_TRUE(m.removeMaterial(1));  // em uso
    EXPECT_EQ(m, before);
    EXPECT_FALSE(m.removeMaterial(2));
    EXPECT_EQ(m.materialUse(1), 2);
}

TEST(Library, SectionRules) {
    auto m = beam();
    const auto& s = m.sections().at(1);
    EXPECT_NEAR(s.area, 0.08, 1e-15);
    EXPECT_NEAR(s.inertia, 1.0666666666666667e-3, 1e-15);
    EXPECT_TRUE(m.putSection({0, "a", 0, 1}));
    EXPECT_TRUE(m.putSection({0, "a", 1, 0}));
    EXPECT_TRUE(m.removeSection(1));
    ASSERT_FALSE(m.putSection({0, "a", 1, 1}));
    EXPECT_FALSE(m.removeSection(2));
}

TEST(Library, UnitFactors) {
    EXPECT_DOUBLE_EQ(units::unitFactor("GPa"), 1e9);
    EXPECT_DOUBLE_EQ(units::unitFactor("MPa"), 1e6);
    EXPECT_DOUBLE_EQ(units::unitFactor("cm2"), 1e-4);
    EXPECT_DOUBLE_EQ(units::unitFactor("mm4"), 1e-12);
    EXPECT_DOUBLE_EQ(units::unitFactor("cm4"), 1e-8);
    EXPECT_EQ(units::unitFactor("psi"), 0);
}

TEST(Library, AssignChangesOnlyChosenProperty) {
    auto m = beam();
    ASSERT_FALSE(m.assign({2}, 3, std::nullopt));
    EXPECT_EQ(m.elements().at(2).material, 3);
    EXPECT_EQ(m.elements().at(2).section, 1);
    EXPECT_EQ(m.elements().at(1).material, 1);
    EXPECT_TRUE(m.assign({1, 2}, 99, std::nullopt));
    ASSERT_FALSE(m.addNode(7, true));  // divide E2
    EXPECT_EQ(m.elements().at(3).material, 3);
    EXPECT_TRUE(m.validate().empty());
}

TEST(Library, ProjectFileKeepsProperties) {
    persistence::Project p;
    p.model = beam();
    p.model.assign({2}, 2, std::nullopt);
    const auto again = persistence::fromJson(persistence::toJson(p));
    EXPECT_EQ(again.model, p.model);
}

TEST(Library, OpensVersionOneZero) {
    const auto p = persistence::load(std::filesystem::path(VIGA_TESTS_DIR) / "integration" / "exemplo.viga");
    EXPECT_EQ(p.model.materials().size(), 3u);
    for (const auto& [id, e] : p.model.elements()) {
        EXPECT_EQ(e.material, 0);
        EXPECT_EQ(e.section, 0);
    }
    EXPECT_NE(persistence::toJson(p).find("\"formatVersion\": \"3.2\""), std::string::npos);
}
