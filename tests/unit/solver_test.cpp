#include "core/solver/Solver.h"
#include "persistence/ProjectSerializer.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>

using namespace viga::model;
using viga::solver::analyze;
using viga::solver::Results;

namespace {
// Seção 20x40 cm e aço: EI = 200e9 · 0,2·0,4³/12 N·m².
constexpr double kEI = 200e9 * 0.2 * 0.4 * 0.4 * 0.4 / 12;

StructuralModel beam(std::vector<double> xs) {
    StructuralModel m;
    m.addExampleLibrary();
    for (double x : xs) m.addNode(x, false);
    for (int i = 1; i < static_cast<int>(xs.size()); ++i) {
        m.addElement(i, i + 1);
        m.assign({i}, 1, 1);
    }
    return m;
}

Results solve(const StructuralModel& m) {
    const auto a = analyze(m);
    EXPECT_TRUE(a.errors.empty()) << (a.errors.empty() ? "" : a.errors.front());
    return a.results.value_or(Results{});
}

Results reference(const char* name) {
    const auto file = std::filesystem::path(VIGA_TESTS_DIR) / "beams" / name / (std::string(name) + ".viga");
    return solve(viga::persistence::load(file).model);
}

viga::solver::Reaction reaction(const Results& r, NodeId node) {
    for (const auto& x : r.reactions)
        if (x.node == node) return x;
    ADD_FAILURE() << "sem reação em N" << node;
    return {};
}

double deflection(const Results& r, NodeId node) {
    for (const auto& d : r.displacements)
        if (d.node == node) return d.v;
    ADD_FAILURE() << "sem deslocamento em N" << node;
    return 0;
}

// Cortante e momento imediatamente à direita (ou à esquerda, no fim) de x.
double shearAt(const Results& r, double x) {
    for (const auto& p : r.pieces)
        if (x >= p.x0 - 1e-9 && x < p.x1 - 1e-9) return p.shear(x - p.ox);
    return r.pieces.back().shear(x - r.pieces.back().ox);
}
double momentAt(const Results& r, double x) {
    for (const auto& p : r.pieces)
        if (x >= p.x0 - 1e-9 && x < p.x1 - 1e-9) return p.moment(x - p.ox);
    return r.pieces.back().moment(x - r.pieces.back().ox);
}

#define EXPECT_CLOSE(a, b) EXPECT_NEAR(a, b, 1e-6 * std::max(1.0, std::abs(double(b))))
#define EXPECT_DEFLECTION(a, b) EXPECT_NEAR(a, b, 1e-9 * std::abs(b))
}

TEST(Reference, SimplySupportedPointLoad) {
    const auto r = reference("simply_supported_point_load");  // P = 12 kN, L = 6 m
    EXPECT_CLOSE(reaction(r, 1).force, 6000);
    EXPECT_CLOSE(reaction(r, 3).force, 6000);
    EXPECT_CLOSE(r.maxMoment.value, 12000 * 6 / 4.0);
    EXPECT_CLOSE(r.maxMoment.x, 3);
    EXPECT_CLOSE(r.maxShear.value, 6000);
    EXPECT_CLOSE(r.minShear.value, -6000);
    EXPECT_DEFLECTION(deflection(r, 2), -12000 * std::pow(6, 3) / (48 * kEI));
}

TEST(Reference, SimplySupportedUniformLoad) {
    const auto r = reference("simply_supported_uniform_load");  // q = 10 kN/m, L = 8 m
    EXPECT_CLOSE(reaction(r, 1).force, 40000);
    EXPECT_CLOSE(reaction(r, 3).force, 40000);
    EXPECT_CLOSE(r.maxMoment.value, 10000 * 64 / 8.0);
    EXPECT_CLOSE(shearAt(r, 0), 40000);
    EXPECT_CLOSE(momentAt(r, 2), 40000 * 2 - 10000 * 2);
    EXPECT_DEFLECTION(deflection(r, 2), -5 * 10000 * std::pow(8, 4) / (384 * kEI));
}

TEST(Reference, CantileverPointLoad) {
    const auto r = reference("cantilever_point_load");  // P = 20 kN, L = 3 m
    EXPECT_CLOSE(reaction(r, 1).force, 20000);
    EXPECT_CLOSE(reaction(r, 1).moment, 60000);  // anti-horário
    EXPECT_CLOSE(momentAt(r, 0), -60000);
    EXPECT_CLOSE(shearAt(r, 1), 20000);
    EXPECT_DEFLECTION(deflection(r, 2), -20000 * 27 / (3 * kEI));
    EXPECT_DEFLECTION(r.displacements.back().rotationLeft, -20000 * 9 / (2 * kEI));
}

TEST(Reference, CantileverUniformLoad) {
    const auto r = reference("cantilever_uniform_load");  // q = 5 kN/m, L = 4 m
    EXPECT_CLOSE(reaction(r, 1).force, 20000);
    EXPECT_CLOSE(reaction(r, 1).moment, 40000);
    EXPECT_CLOSE(r.minMoment.value, -40000);
    EXPECT_CLOSE(momentAt(r, 2), -5000 * 4 / 2.0);
    EXPECT_DEFLECTION(deflection(r, 2), -5000 * std::pow(4, 4) / (8 * kEI));
}

TEST(Reference, TwoEqualSpans) {
    const auto r = reference("multi_element_beam");  // q = 12 kN/m, dois vãos de 5 m
    EXPECT_CLOSE(reaction(r, 1).force, 3 * 12000 * 5 / 8.0);
    EXPECT_CLOSE(reaction(r, 2).force, 5 * 12000 * 5 / 4.0);
    EXPECT_CLOSE(reaction(r, 3).force, 3 * 12000 * 5 / 8.0);
    EXPECT_CLOSE(r.minMoment.value, -12000 * 25 / 8.0);
    EXPECT_CLOSE(r.minMoment.x, 5);
    EXPECT_CLOSE(r.maxMoment.value, 9 * 12000 * 25 / 128.0);
}

TEST(Reference, InternalHinge) {
    const auto r = reference("internal_hinge");  // engaste, rótula a 2 m, móvel a 6 m
    EXPECT_CLOSE(reaction(r, 1).force, 40000);
    EXPECT_CLOSE(reaction(r, 1).moment, 60000);
    EXPECT_CLOSE(reaction(r, 3).force, 20000);
    EXPECT_CLOSE(momentAt(r, 0), -60000);
    EXPECT_NEAR(momentAt(r, 2), 0, 1e-4);
    EXPECT_CLOSE(r.maxMoment.value, 20000);
    EXPECT_CLOSE(r.maxMoment.x, 4);
    const auto& hinge = r.displacements.at(1);
    EXPECT_GT(std::abs(hinge.rotationLeft - hinge.rotationRight), 1e-6);
}

TEST(Solver, ElementStiffnessMatrix) {
    const auto k = viga::solver::elementStiffness(1000, 2);
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) EXPECT_DOUBLE_EQ(k[4 * i + j], k[4 * j + i]);
    EXPECT_DOUBLE_EQ(k[0], 1500);   // 12EI/L³
    EXPECT_DOUBLE_EQ(k[1], 1500);   // 6EI/L²
    EXPECT_DOUBLE_EQ(k[5], 2000);   // 4EI/L
    EXPECT_DOUBLE_EQ(k[7], 1000);   // 2EI/L
    // Corpo rígido (translação e giro) não gera forças.
    for (int i = 0; i < 4; ++i) {
        EXPECT_NEAR(k[4 * i] + k[4 * i + 2], 0, 1e-9);
        EXPECT_NEAR(k[4 * i + 1] + 2 * k[4 * i + 2] + k[4 * i + 3], 0, 1e-9);
    }
}

TEST(Solver, PartialDistributedLoad) {
    auto m = beam({0, 10});
    m.setSupport(1, kPinned);
    m.setSupport(2, kRoller);
    m.addLoad(LoadType::Distributed, 2, 6, -6000);
    const auto r = solve(m);
    EXPECT_CLOSE(reaction(r, 1).force, 14400);
    EXPECT_CLOSE(reaction(r, 2).force, 9600);
    EXPECT_CLOSE(r.maxMoment.value, 46080);
    EXPECT_CLOSE(r.maxMoment.x, 4.4);
    EXPECT_NEAR(momentAt(r, 10), 0, 1e-5);
}

TEST(Solver, PointForceInsideElement) {
    auto m = beam({0, 10});
    m.setSupport(1, kPinned);
    m.setSupport(2, kRoller);
    m.addLoad(LoadType::PointForce, 4, 4, -10000);
    const auto r = solve(m);
    EXPECT_CLOSE(reaction(r, 1).force, 6000);
    EXPECT_CLOSE(reaction(r, 2).force, 4000);
    EXPECT_CLOSE(shearAt(r, 3.999), 6000);
    EXPECT_CLOSE(shearAt(r, 4), -4000);
    EXPECT_CLOSE(r.maxMoment.value, 24000);
}

TEST(Solver, PointMomentMakesDiagramJump) {
    auto m = beam({0, 10});
    m.setSupport(1, kPinned);
    m.setSupport(2, kRoller);
    m.addLoad(LoadType::PointMoment, 4, 4, 20000);  // anti-horário
    const auto r = solve(m);
    EXPECT_CLOSE(reaction(r, 1).force, 2000);
    EXPECT_CLOSE(reaction(r, 2).force, -2000);
    EXPECT_CLOSE(momentAt(r, 4 - 1e-8), 8000);
    EXPECT_CLOSE(momentAt(r, 4), -12000);
    EXPECT_NEAR(momentAt(r, 10), 0, 1e-5);
}

TEST(Solver, GuidedEqualsFixedWithoutAxialLoads) {
    auto a = beam({0, 5});
    a.addLoad(LoadType::Distributed, 0, 5, -1000);
    auto b = a;
    a.setSupport(1, kFixed), a.setSupport(2, kFixed);
    b.setSupport(1, kFixed), b.setSupport(2, kGuided);
    const auto ra = solve(a), rb = solve(b);
    for (NodeId n : {1, 2}) {
        EXPECT_CLOSE(reaction(ra, n).force, reaction(rb, n).force);
        EXPECT_CLOSE(reaction(ra, n).moment, reaction(rb, n).moment);
    }
    EXPECT_CLOSE(reaction(ra, 1).moment, 1000 * 25 / 12.0);  // qL²/12
}

TEST(Solver, GlobalEquilibrium) {
    auto m = beam({0, 2.5, 4, 9.3, 12});
    m.setSupport(1, kFixed);
    m.setSupport(3, kRoller);
    m.setSupport(5, kRoller);
    m.setHinge(2, true);
    m.addLoad(LoadType::Distributed, 1, 11, -3000);
    m.addLoad(LoadType::PointForce, 6, 6, -7000);
    m.addLoad(LoadType::PointForce, 2.5, 2.5, 4000);
    m.addLoad(LoadType::PointMoment, 10, 10, -5000);
    const auto r = solve(m);
    double force = -30000 - 7000 + 4000;
    double moment = -30000 * 6 - 7000 * 6 + 4000 * 2.5 - 5000;  // em torno de x = 0
    for (const auto& x : r.reactions) {
        force += x.force;
        moment += x.force * m.nodes().at(x.node).x + x.moment;
    }
    EXPECT_NEAR(force, 0, 1e-4);
    EXPECT_NEAR(moment, 0, 1e-3);
    EXPECT_NEAR(shearAt(r, 12), -reaction(r, 5).force, 1e-4);  // fecha o diagrama
    EXPECT_NEAR(momentAt(r, 2.5), 0, 1e-4);  // rótula
}

TEST(Solver, SubdividingElementsDoesNotChangeResults) {
    auto coarse = beam({0, 7, 12});
    coarse.setSupport(1, kFixed);
    coarse.setSupport(2, kRoller);
    coarse.setSupport(3, kPinned);
    coarse.addLoad(LoadType::Distributed, 1, 10, -8000);
    coarse.addLoad(LoadType::PointForce, 3.3, 3.3, -15000);
    coarse.addLoad(LoadType::PointMoment, 9, 9, 6000);
    auto fine = coarse;
    for (int i = 1; i < 48; ++i) fine.addNode(i * 0.25, true);
    ASSERT_GT(fine.elements().size(), 40u);
    const auto a = solve(coarse), b = solve(fine);
    ASSERT_EQ(a.reactions.size(), b.reactions.size());
    for (std::size_t i = 0; i < a.reactions.size(); ++i) {
        EXPECT_NEAR(a.reactions[i].force, b.reactions[i].force, 1e-3);
        EXPECT_NEAR(a.reactions[i].moment, b.reactions[i].moment, 1e-3);
    }
    for (double x : {0.0, 2.0, 3.3, 7.0, 8.9, 9.0, 11.0}) {
        EXPECT_NEAR(shearAt(a, x), shearAt(b, x), 1e-3) << x;
        EXPECT_NEAR(momentAt(a, x), momentAt(b, x), 1e-3) << x;
    }
    EXPECT_NEAR(a.maxMoment.value, b.maxMoment.value, 1e-3);
    EXPECT_NEAR(a.minMoment.value, b.minMoment.value, 1e-3);
}

TEST(Solver, RejectsUnstableStructures) {
    const auto unstable = [](const StructuralModel& m) {
        const auto a = analyze(m);
        return !a.results && !a.errors.empty() && a.errors.front().find("instável") != std::string::npos;
    };
    auto m = beam({0, 4, 8});
    m.addLoad(LoadType::PointForce, 2, 2, -1000);
    EXPECT_TRUE(unstable(m));  // sem apoios
    m.setSupport(1, kPinned);
    EXPECT_TRUE(unstable(m));  // um apoio simples
    m.setSupport(3, kRoller);
    EXPECT_FALSE(unstable(m));
    m.setHinge(2, true);
    EXPECT_TRUE(unstable(m));  // rótula no meio de uma biapoiada
    m.setSupport(1, kFixed);
    EXPECT_FALSE(unstable(m));

    auto cantilever = beam({0, 2, 4});
    cantilever.setSupport(1, kFixed);
    cantilever.setHinge(2, true);
    const auto a = analyze(cantilever);
    ASSERT_FALSE(a.errors.empty());
    EXPECT_NE(a.errors.front().find("E2"), std::string::npos);
    EXPECT_EQ(a.errors.front().find("E1"), std::string::npos);

    StructuralModel apart = beam({0, 2});
    apart.setSupport(1, kFixed);
    apart.addNode(5, false);
    apart.addNode(7, false);
    apart.addElement(3, 4);
    apart.assign({2}, 1, 1);
    EXPECT_TRUE(unstable(apart));  // um trecho solto
}

TEST(Solver, VeryDifferentLengthsAreNotMistakenForMechanism) {
    auto m = beam({0, 0.001, 100});
    m.setSupport(1, kFixed);
    m.addLoad(LoadType::PointForce, 100, 100, -1000);
    const auto r = solve(m);
    EXPECT_NEAR(reaction(r, 1).force, 1000, 0.01);
    EXPECT_NEAR(reaction(r, 1).moment, 100000, 1);
}

TEST(Solver, RefusesIncompleteModels) {
    EXPECT_FALSE(analyze(StructuralModel{}).results);
    auto m = beam({0, 5, 10});
    m.setSupport(1, kFixed);
    auto noSection = m;
    noSection.addNode(12, false);
    noSection.addElement(3, 4);
    const auto a = analyze(noSection);
    ASSERT_EQ(a.errors.size(), 2u);
    EXPECT_NE(a.errors[0].find("material de: E3"), std::string::npos);
    m.addLoad(LoadType::PointForce, 9, 9, -1);
    m.moveNode(3, 8);  // a carga fica fora
    EXPECT_FALSE(analyze(m).results);
}

TEST(Solver, GuideFreeInYIsHalfOfAFixedBeam) {
    // Metade de uma viga biengastada de 6 m: q = 6 kN/m, L = 3 m.
    auto m = beam({0, 3});
    m.setSupport(1, kFixed);
    m.setSupport(2, {true, false, true});
    m.addLoad(LoadType::Distributed, 0, 3, -6000);
    const auto r = solve(m);
    EXPECT_CLOSE(reaction(r, 1).force, 18000);
    EXPECT_CLOSE(reaction(r, 1).moment, 6000 * 9 / 3.0);
    EXPECT_FALSE(reaction(r, 2).hasForce);
    EXPECT_CLOSE(momentAt(r, 3), 6000 * 9 / 6.0);
    EXPECT_DEFLECTION(deflection(r, 2), -6000 * 81 / (24 * kEI));
}

TEST(Solver, RotationOnlySupport) {
    auto m = beam({0, 4});
    m.setSupport(1, kRoller);
    m.setSupport(2, {false, false, true});
    m.addLoad(LoadType::Distributed, 0, 4, -5000);
    const auto r = solve(m);
    EXPECT_CLOSE(reaction(r, 1).force, 20000);
    EXPECT_CLOSE(reaction(r, 2).moment, 5000 * 16 / 2.0);
    EXPECT_FALSE(reaction(r, 2).hasForce);
}
