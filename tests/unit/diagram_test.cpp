#include "core/solver/Solver.h"
#include "persistence/ProjectSerializer.h"

#include <gtest/gtest.h>

#include <filesystem>

using viga::solver::keyPoints;

namespace {
viga::persistence::Project reference(const char* name) {
    return viga::persistence::load(std::filesystem::path(VIGA_TESTS_DIR) / "beams" / name / (std::string(name) + ".viga"));
}
void expectPoints(const std::vector<viga::solver::KeyPoint>& got,
                  const std::vector<std::pair<double, double>>& kN) {
    ASSERT_EQ(got.size(), kN.size());
    for (std::size_t i = 0; i < kN.size(); ++i) {
        EXPECT_NEAR(got[i].x, kN[i].first, 1e-9) << i;
        EXPECT_NEAR(got[i].value, kN[i].second * 1000, 1e-3) << i;
    }
}
}

TEST(Diagram, ShearValuesAtEndsAndJumps) {
    // O nó do meio sem apoio nem carga não recebe valor.
    const auto uniform = viga::solver::analyze(reference("simply_supported_uniform_load").model);
    expectPoints(keyPoints(*uniform.results, false), {{0, 40}, {8, -40}});
    const auto point = viga::solver::analyze(reference("simply_supported_point_load").model);
    expectPoints(keyPoints(*point.results, false), {{0, 6}, {3, 6}, {3, -6}, {6, -6}});
}

TEST(Diagram, MomentValuesIncludeLocalExtremes) {
    const auto uniform = viga::solver::analyze(reference("simply_supported_uniform_load").model);
    expectPoints(keyPoints(*uniform.results, true), {{4, 80}});
    const auto spans = viga::solver::analyze(reference("multi_element_beam").model);
    expectPoints(keyPoints(*spans.results, true), {{1.875, 21.09375}, {5, -37.5}, {8.125, 21.09375}});
}

TEST(Diagram, MomentJumpHasBothSides) {
    auto p = reference("simply_supported_point_load");
    p.model.remove({}, {}, {1});
    ASSERT_FALSE(p.model.addLoad(viga::model::LoadType::PointMoment, 4, 4, 12000));
    const auto a = viga::solver::analyze(p.model);
    const auto points = keyPoints(*a.results, true);
    expectPoints(points, {{4, 8}, {4, -4}});
    EXPECT_EQ(points[0].side, -1);
    EXPECT_EQ(points[1].side, 1);
}
