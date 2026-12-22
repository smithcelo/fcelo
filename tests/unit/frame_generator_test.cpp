// Etapa D: gerador de pórticos e resultados por pavimento.
#include "core/model/Frame.h"
#include "persistence/ProjectSerializer.h"
#include "core/solver/Solver.h"

#include <gtest/gtest.h>

#include <chrono>
#include <cmath>

using namespace viga::model;
using viga::solver::AnalysisType;
using viga::solver::Options;

namespace {
FrameSpec spec(std::vector<double> spans, std::vector<double> heights) {
    FrameSpec out;
    out.spans = std::move(spans);
    out.heights = std::move(heights);
    out.material = out.columnSection = out.beamSection = 1;
    out.beamLoad = 20e3;
    out.floorForce = 10e3;
    return out;
}
StructuralModel library() {
    StructuralModel m;
    m.addExampleLibrary();
    return m;
}
viga::solver::Results solve(const StructuralModel& m, AnalysisType type) {
    const auto a = viga::solver::analyze(m, Options{type});
    EXPECT_TRUE(a.errors.empty()) << (a.errors.empty() ? "" : a.errors.front());
    return a.results.value_or(viga::solver::Results{});
}
}

TEST(FrameGenerator, BuildsColumnsBeamsSupportsAndLoads) {
    auto m = library();
    ASSERT_FALSE(m.addNodeAt(100, 0, false));  // a estrutura anterior é substituída
    const auto error = buildFrame(m, spec({5, 4}, {3.5, 3, 3}));
    ASSERT_FALSE(error) << error.value_or("");
    EXPECT_EQ(m.nodes().size(), 12u);
    EXPECT_EQ(m.elements().size(), 15u);
    EXPECT_EQ(m.supports().size(), 3u);
    EXPECT_EQ(m.loads().size(), 6u);
    EXPECT_EQ(m.materials().size(), 3u);
    EXPECT_TRUE(m.validate().empty());
    EXPECT_TRUE(m.diagnose().empty());
    const auto r = solve(m, AnalysisType::Linear);
    double up = 0, across = 0;
    for (const auto& reaction : r.reactions) up += reaction.force, across += reaction.forceX;
    EXPECT_NEAR(up, 3 * 20e3 * 9, 1);
    EXPECT_NEAR(across, -3 * 10e3, 1);
    ASSERT_EQ(r.storeys.size(), 3u);
    EXPECT_DOUBLE_EQ(r.storeys[0].height, 3.5);
    double previous = 0, sum = 0;
    for (const auto& storey : r.storeys) {
        EXPECT_GT(storey.displacement, previous);
        sum += storey.drift;
        previous = storey.displacement;
    }
    EXPECT_NEAR(sum, r.storeys.back().displacement, 1e-12);
}

TEST(FrameGenerator, RefusesBadRequestsAndKeepsModel) {
    auto m = library();
    ASSERT_FALSE(m.addNodeAt(1, 0, false));
    const auto before = m;
    for (const auto& bad : {spec({}, {3}), spec({5}, {}), spec({5}, {0}), spec({-1}, {3}),
                            spec(std::vector<double>(21, 5), {3}), spec({5}, std::vector<double>(31, 3))}) {
        EXPECT_TRUE(buildFrame(m, bad));
        EXPECT_EQ(m, before);
    }
    auto missing = spec({5}, {3});
    missing.beamSection = 99;
    EXPECT_TRUE(buildFrame(m, missing));
}

TEST(FrameGenerator, LargeFrameStillGivesBucklingAndSecondOrder) {
    auto small = library();
    ASSERT_FALSE(buildFrame(small, spec({5, 5}, {3, 3})));
    auto large = library();
    ASSERT_FALSE(buildFrame(large, spec(std::vector<double>(10, 5), std::vector<double>(20, 3))));
    for (const auto* m : {&small, &large}) {
        const auto start = std::chrono::steady_clock::now();
        const auto buckled = solve(*m, AnalysisType::Buckling);
        ASSERT_EQ(buckled.modes.size(), 6u);
        for (std::size_t i = 1; i < buckled.modes.size(); ++i)
            EXPECT_GE(buckled.modes[i].factor, buckled.modes[i - 1].factor);
        const auto second = solve(*m, AnalysisType::PDelta);
        EXPECT_GT(second.storeys.back().displacement, 0);
        EXPECT_LT(std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(), 30);
        std::printf("    %zu elementos: fator %.4f em %.2f s\n", m->elements().size(), buckled.modes[0].factor,
                    std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
    }
}

TEST(StageCD, FileKeepsAnalysisAndSprings) {
    viga::persistence::Project p;
    p.model = library();
    ASSERT_FALSE(buildFrame(p.model, spec({5}, {3, 3})));
    ASSERT_FALSE(p.model.setSpring(1, true, 2e7));
    ASSERT_FALSE(p.model.setSpring(3, false, 5e6));
    p.analysis = {AnalysisType::PDelta, 0.005, 0.008, 40};
    const auto back = viga::persistence::fromJson(viga::persistence::toJson(p));
    EXPECT_EQ(back.model, p.model);
    EXPECT_EQ(back.analysis, p.analysis);
}
