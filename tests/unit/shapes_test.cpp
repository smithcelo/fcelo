#include "core/sections/Shapes.h"
#include "persistence/ProjectSerializer.h"

#include <gtest/gtest.h>

#include <numbers>

using viga::sections::compute;

namespace {
// Valores esperados em mm² e mm⁴, medidas em mm.
void expectShape(const char* id, std::vector<double> mm, double area, double inertia) {
    for (double& v : mm) v /= 1000;
    const auto p = compute(id, mm);
    ASSERT_TRUE(p) << id;
    EXPECT_NEAR(p->area * 1e6, area, area * 1e-9) << id;
    EXPECT_NEAR(p->inertia * 1e12, inertia, inertia * 1e-9) << id;
}
}

TEST(Shapes, SolidSections) {
    const double pi = std::numbers::pi;
    expectShape("rectangle", {200, 400}, 80000, 200.0 * 400 * 400 * 400 / 12);
    expectShape("square", {100}, 10000, 1e8 / 12);
    expectShape("circle", {100}, pi * 2500, pi * 1e8 / 64);
}

TEST(Shapes, Tubes) {
    const double pi = std::numbers::pi;
    expectShape("circular_tube", {100, 10}, pi * (10000 - 6400) / 4, pi * (1e8 - 40960000) / 64);
    expectShape("rectangular_tube", {100, 200, 10}, 20000 - 80 * 180, (100 * 8e6 - 80.0 * 180 * 180 * 180) / 12);
}

TEST(Shapes, OpenProfiles) {
    for (const char* id : {"i", "h", "u"}) expectShape(id, {300, 150, 8, 12}, 5808, 88709184);
    // Cantoneira 100 x 100 x 10, conferida por I_base - A·y².
    expectShape("l", {100, 100, 10}, 1900, 10090000.0 / 3 - 54500.0 * 54500 / 1900);
}

TEST(Shapes, RejectImpossibleDimensions) {
    EXPECT_FALSE(compute("rectangle", {0.2}));
    EXPECT_FALSE(compute("rectangle", {0.2, -0.4}));
    EXPECT_FALSE(compute("circular_tube", {0.1, 0.05}));
    EXPECT_FALSE(compute("rectangular_tube", {0.1, 0.2, 0.06}));
    EXPECT_FALSE(compute("i", {0.02, 0.1, 0.005, 0.01}));
    EXPECT_FALSE(compute("l", {0.1, 0.1, 0.1}));
    EXPECT_FALSE(compute("custom", {}));
}

TEST(Shapes, SavedInProjectFile) {
    viga::persistence::Project p;
    p.model.addExampleLibrary();
    ASSERT_FALSE(p.model.putSection({0, "T", 0, 0, "cm2", "cm4", "circular_tube", {0.1, 0.01}, "mm"}));
    const std::string text = viga::persistence::toJson(p);
    EXPECT_EQ(viga::persistence::fromJson(text).model, p.model);
    // Um A que não bate com as medidas é recusado.
    auto broken = text;
    broken.replace(broken.find("\"area\": ") + 8, 3, "9.0");
    EXPECT_THROW(viga::persistence::fromJson(broken), std::runtime_error);
}
