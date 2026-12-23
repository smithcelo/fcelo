// Pórtico espacial: fórmulas fechadas, equilíbrio e comparação com o 2D.
#include "core/model/StructuralModel.h"
#include "core/sections/Shapes.h"
#include "core/solver/Solver.h"
#include "core/solver/Spatial.h"
#include "persistence/ProjectSerializer.h"

#include <gtest/gtest.h>

#include <cmath>
#include <filesystem>
#include <numbers>

namespace model = viga::model;
namespace solver = viga::solver;
using model::Load;
using model::LoadDirection;
using model::LoadType;
using model::MomentAxis;
using model::Point3;
using solver::Effort;

namespace {
constexpr double E = 25e9, nu = 0.2, b = 0.2, h = 0.4, P = 10e3, L = 4;
const double G = E / (2 * (1 + nu));
const double strong = b * h * h * h / 12, weak = h * b * b * b / 12;
const double J = viga::sections::rectangleTorsion(b, h);

// Barras entre pontos consecutivos, seção 20x40 de concreto, engaste no 1º nó.
model::StructuralModel chain(const std::vector<Point3>& points) {
    model::StructuralModel m;
    m.addExampleLibrary();
    for (const Point3& p : points) EXPECT_FALSE(m.addNode3d(p, false));
    for (int i = 1; i < static_cast<int>(points.size()); ++i) {
        EXPECT_FALSE(m.addElement(i, i + 1));
        EXPECT_FALSE(m.assign({i}, 2, 1));
    }
    EXPECT_FALSE(m.setSupport(1, model::kFixed3d));
    return m;
}

void onNode(model::StructuralModel& m, int node, LoadType type, double value,
            LoadDirection direction = LoadDirection::Y, MomentAxis axis = MomentAxis::Front) {
    Load load{0, type, value};
    load.direction = direction, load.axis = axis;
    const auto error = m.addLoadOnNode(load, node);
    EXPECT_FALSE(error) << *error;
}

solver::Results3d solve(const model::StructuralModel& m) {
    const auto analysis = solver::analyzeSpatial(m);
    EXPECT_TRUE(analysis.results) << (analysis.errors.empty() ? "" : analysis.errors.front());
    return analysis.results.value_or(solver::Results3d{});
}

solver::Six displacement(const solver::Results3d& r, int node) {
    for (const auto& d : r.displacements)
        if (d.node == node) return d.value;
    ADD_FAILURE() << "sem deslocamento no nó " << node;
    return {};
}

void near(double value, double expected, double reference = 0) {
    EXPECT_NEAR(value, expected, 1e-7 * std::max(std::abs(expected), std::abs(reference)) + 1e-12);
}

TEST(Spatial, CantileverBendsAboutBothAxesWithTheRightInertia) {
    auto m = chain({{0, 0, 0}, {L, 0, 0}});
    onNode(m, 2, LoadType::PointForce, -P);
    onNode(m, 2, LoadType::PointForce, P, LoadDirection::Depth);
    const auto r = solve(m);
    const auto tip = displacement(r, 2);
    near(tip[2], -P * L * L * L / (3 * E * strong));
    near(tip[1], P * L * L * L / (3 * E * weak));
    ASSERT_EQ(r.reactions.size(), 1u);
    const auto& base = r.reactions.front().value;
    near(base[2], P);       // FZ
    near(base[1], -P);      // FY
    near(base[4], P * L);   // MY, anti-horário de frente, como no 2D
    near(base[5], -P * L);  // MZ, regra da mão direita
    near(r.members.front().effort[static_cast<int>(Effort::MomentZ)].min, -P * L);
    near(r.members.front().effort[static_cast<int>(Effort::ShearY)].max, P);
}

TEST(Spatial, TorsionOfACantilever) {
    auto m = chain({{0, 0, 0}, {L, 0, 0}});
    onNode(m, 2, LoadType::PointMoment, P, LoadDirection::Y, MomentAxis::X);
    const auto r = solve(m);
    near(displacement(r, 2)[3], P * L / (G * J));
    near(r.reactions.front().value[3], -P);
    near(r.members.front().effort[static_cast<int>(Effort::Torsion)].max, P);
}

TEST(Spatial, BalconyWithACornerTwistsTheFirstBeam) {
    // Viga de 3 m em X engastada e, na ponta, viga de 2 m em Y com a carga.
    const double a = 3, c = 2;
    auto m = chain({{0, 0, 0}, {a, 0, 0}, {a, c, 0}});
    onNode(m, 3, LoadType::PointForce, -P);
    const auto r = solve(m);
    const double sag = P * (a * a * a + c * c * c) / (3 * E * strong) + P * c * c * a / (G * J);
    near(displacement(r, 3)[2], -sag);
    near(std::abs(r.members.front().effort[static_cast<int>(Effort::Torsion)].min), P * c);
    near(r.reactions.front().value[3], P * c);  // MX
    near(r.reactions.front().value[4], P * a);  // MY
}

TEST(Spatial, DistributedLoadSidewaysUsesTheSideInertia) {
    auto m = chain({{0, 0, 0}, {L, 0, 0}});
    EXPECT_FALSE(m.setSupport(1, {true, true, false, true, true, false}));
    EXPECT_FALSE(m.setSupport(2, {false, true, false, true, false, false}));
    Load load{0, LoadType::Distributed, P};
    load.direction = LoadDirection::Depth;
    ASSERT_FALSE(m.addLoadOnElement(load, 1, 0, L));
    const auto r = solve(m);
    ASSERT_EQ(r.pieces.size(), 1u);
    near(r.pieces[0].moved(L / 2)[2] * solver::localAxes(m, 1).z.y, 5 * P * L * L * L * L / (384 * E * weak));
    near(std::abs(r.members[0].effort[static_cast<int>(Effort::MomentY)].max -
                  r.members[0].effort[static_cast<int>(Effort::MomentY)].min),
         P * L * L / 8);
}

// Barra inclinada no espaço, com a seção girada e cargas de todos os tipos: na
// ponta livre os esforços somem e o deslocamento integrado é o do nó.
TEST(Spatial, FreeEndCarriesNothingAndMatchesTheNode) {
    auto m = chain({{0, 0, 0}, {3, 2, 1}});
    ASSERT_FALSE(m.setRoll(1, 0.4));
    const double length = m.length(1);
    const auto add = [&](LoadType type, double value, double end, double a, double z, LoadDirection direction,
                         MomentAxis axis, double offset) {
        Load load{0, type, value};
        load.direction = direction, load.axis = axis, load.offset = offset;
        if (type == LoadType::Distributed) load.valueEnd = end;
        const auto error = m.addLoadOnElement(load, 1, a, z);
        EXPECT_FALSE(error) << *error;
    };
    add(LoadType::PointForce, P, 0, 1, 1, LoadDirection::Depth, MomentAxis::Front, 0.3);
    add(LoadType::PointForce, -P, 0, 1.5, 1.5, LoadDirection::Local, MomentAxis::Front, 0);
    add(LoadType::PointForce, 2 * P, 0, 2, 2, LoadDirection::X, MomentAxis::Front, 0.2);
    add(LoadType::PointMoment, P, 0, 0.7, 0.7, LoadDirection::Y, MomentAxis::Front, 0);
    add(LoadType::PointMoment, -P, 0, 2.2, 2.2, LoadDirection::Y, MomentAxis::X, 0);
    add(LoadType::PointMoment, P / 2, 0, 1.1, 1.1, LoadDirection::Y, MomentAxis::Z, 0);
    add(LoadType::Distributed, -P, -3 * P, 0.5, 2.5, LoadDirection::Y, MomentAxis::Front, 0);
    add(LoadType::Distributed, P, P / 2, 1.0, 3.0, LoadDirection::Depth, MomentAxis::Front, 0);
    add(LoadType::Distributed, P / 3, P, 0, length, LoadDirection::X, MomentAxis::Front, 0);
    const auto r = solve(m);
    const auto& last = r.pieces.back();
    for (int i = 0; i < solver::kEfforts; ++i)
        EXPECT_NEAR(last.at(static_cast<Effort>(i), length), 0, 1e-6 * P) << "esforço " << i;
    const auto axes = solver::localAxes(m, 1);
    const auto moved = last.moved(length);
    const auto node = displacement(r, 2);
    const Point3 local[3] = {axes.x, axes.y, axes.z};
    double global[3] = {0, 0, 0};
    for (int i = 0; i < 3; ++i)
        global[0] += moved[i] * local[i].x, global[1] += moved[i] * local[i].y, global[2] += moved[i] * local[i].z;
    for (int i = 0; i < 3; ++i) EXPECT_NEAR(global[i], node[i], 1e-9 * r.maxDisplacement) << "eixo " << i;
    // Equilíbrio global de forças e de momentos em torno do engaste.
    double force[3] = {0, 0, 0};
    for (const auto& [id, load] : m.loads()) {
        const auto [from, to] = m.loadEnds3d(id);
        const double span = std::sqrt(std::pow(to.x - from.x, 2) + std::pow(to.y - from.y, 2) +
                                      std::pow(to.z - from.z, 2));
        if (load.type == LoadType::PointMoment) continue;
        const double total = load.type == LoadType::Distributed ? (load.value + load.endValue()) / 2 * span : load.value;
        if (load.direction == LoadDirection::X) force[0] += total;
        if (load.direction == LoadDirection::Depth) force[1] += total;
        if (load.direction == LoadDirection::Y) force[2] += total;
        if (load.direction == LoadDirection::Local)
            force[0] += total * axes.y.x, force[1] += total * axes.y.y, force[2] += total * axes.y.z;
    }
    for (int i = 0; i < 3; ++i) EXPECT_NEAR(r.reactions.front().value[i], -force[i], 1e-6 * P) << "eixo " << i;
}

TEST(Spatial, TurningTheSectionSwapsTheStiffness) {
    auto m = chain({{0, 0, 0}, {L, 0, 0}});
    onNode(m, 2, LoadType::PointForce, -P);
    ASSERT_FALSE(m.setRoll(1, std::numbers::pi / 2));
    near(displacement(solve(m), 2)[2], -P * L * L * L / (3 * E * weak));
}

TEST(Spatial, ColumnSectionHeightFollowsX) {
    // Como no desenho 2D: a altura da seção do pilar fica na direção X.
    auto m = chain({{0, 0, 0}, {0, 0, 3}});
    onNode(m, 2, LoadType::PointForce, P, LoadDirection::X);
    onNode(m, 2, LoadType::PointForce, P, LoadDirection::Depth);
    const auto tip = displacement(solve(m), 2);
    near(tip[0], P * 27 / (3 * E * strong));
    near(tip[1], P * 27 / (3 * E * weak));
}

TEST(Spatial, MechanismsAreNamed) {
    auto m = chain({{0, 0, 0}, {L, 0, 0}});
    onNode(m, 2, LoadType::PointForce, -P);
    // Apoios só do desenho plano: nada segura Y nem o giro em torno da barra.
    ASSERT_FALSE(m.setSupport(1, model::kFixed));
    auto analysis = solver::analyzeSpatial(m);
    ASSERT_FALSE(analysis.results);
    EXPECT_NE(analysis.errors.front().find("V1"), std::string::npos) << analysis.errors.front();
    // Viga biapoiada sem travar o giro em torno dela.
    ASSERT_FALSE(m.setSupport(1, model::kPinned3d));
    ASSERT_FALSE(m.setSupport(2, {false, true, false, true, false, false}));
    analysis = solver::analyzeSpatial(m);
    ASSERT_FALSE(analysis.results);
    EXPECT_NE(analysis.errors.front().find("girar em torno do próprio eixo"), std::string::npos)
        << analysis.errors.front();
    ASSERT_FALSE(m.setSupport(1, {true, true, false, true, true, false}));
    EXPECT_TRUE(solver::analyzeSpatial(m).results);
}

TEST(Spatial, HingedJointsAndSpringsStillSolve) {
    // Mesa: quatro pilares engastados e quatro vigas articuladas nas pontas.
    model::StructuralModel m;
    m.addExampleLibrary();
    for (const Point3& p : std::vector<Point3>{{0, 0, 0}, {4, 0, 0}, {4, 3, 0}, {0, 3, 0},
                                               {0, 0, 3}, {4, 0, 3}, {4, 3, 3}, {0, 3, 3}})
        ASSERT_FALSE(m.addNode3d(p, false));
    for (int i = 1; i <= 4; ++i) ASSERT_FALSE(m.addElement(i, i + 4));
    for (const auto& [a, c] : {std::pair{5, 6}, {6, 7}, {7, 8}, {8, 5}}) ASSERT_FALSE(m.addElement(a, c));
    ASSERT_FALSE(m.assign({1, 2, 3, 4, 5, 6, 7, 8}, 2, 1));
    for (int i = 1; i <= 4; ++i) ASSERT_FALSE(m.setSupport(i, model::kFixed3d));
    for (int i = 5; i <= 8; ++i) ASSERT_FALSE(m.setReleases(i, model::kReleaseMoment, model::kReleaseMoment));
    Load load{0, LoadType::Distributed, -P};
    for (int i = 5; i <= 8; ++i) ASSERT_FALSE(m.addLoadOnElement(load, i, 0, m.length(i)));
    const auto r = solve(m);
    double up = 0;
    for (const auto& reaction : r.reactions) up += reaction.value[2];
    near(up, P * 14);
    for (const auto& member : r.members) {
        if (member.element < 5) continue;
        const auto& mz = member.effort[static_cast<int>(Effort::MomentZ)];
        near(mz.max, P * std::pow(m.length(member.element), 2) / 8);
        near(mz.min, 0, mz.max);
    }
    // Com rótula de nó (todas as barras soltas ali) também resolve.
    for (int i = 5; i <= 8; ++i) ASSERT_FALSE(m.setReleases(i, 0, 0));
    for (int i = 5; i <= 8; ++i) ASSERT_FALSE(m.setHinge(i, true));
    near([&] {
        double sum = 0;
        for (const auto& reaction : solve(m).reactions) sum += reaction.value[2];
        return sum;
    }(), P * 14);
    // Mola: entre engastada e articulada.
    for (int i = 5; i <= 8; ++i) ASSERT_FALSE(m.setHinge(i, false));
    ASSERT_FALSE(m.setSpring(5, true, 5e6));
    ASSERT_FALSE(m.setSpring(5, false, 5e6));
    const auto sprung = solve(m);
    const auto& mz = sprung.members[4].effort[static_cast<int>(Effort::MomentZ)];
    EXPECT_LT(mz.min, -1);
    EXPECT_GT(mz.min, -P * 16 / 12);
}

TEST(Spatial, MissingTorsionPropertiesAreReported) {
    auto m = chain({{0, 0, 0}, {L, 0, 0}});
    auto custom = m.sections().at(1);
    custom.shape = "custom";
    custom.dimensions.clear();
    ASSERT_FALSE(m.putSection(custom));
    auto analysis = solver::analyzeSpatial(m);
    ASSERT_FALSE(analysis.results);
    EXPECT_NE(analysis.errors.front().find("constante de torção"), std::string::npos);
    custom.inertiaWeak = weak, custom.torsion = J;
    ASSERT_FALSE(m.putSection(custom));
    EXPECT_TRUE(solver::analyzeSpatial(m).results);
}

TEST(Spatial, AnalyzeChoosesTheSpatialSolverAndAddsSelfWeight) {
    auto m = chain({{0, 0, 0}, {L, 0, 0}});
    onNode(m, 2, LoadType::PointForce, P, LoadDirection::Depth);  // plano, mas com carga fora dele
    solver::Options options;
    options.selfWeight = true;
    auto analysis = solver::analyze(m, options);
    ASSERT_TRUE(analysis.spatial);
    EXPECT_FALSE(analysis.results);
    const double weight = 25e3 * b * h * L;
    near(analysis.spatial->selfWeight, weight);
    near(analysis.spatial->reactions.front().value[2], weight);
    options.type = solver::AnalysisType::LargeDisplacement;
    analysis = solver::analyze(m, options);
    EXPECT_FALSE(analysis.spatial);
    ASSERT_FALSE(analysis.errors.empty());
    EXPECT_NE(analysis.errors.front().find("P-Delta"), std::string::npos);
}

// Os projetos planos dos exemplos, resolvidos também no espaço, dão os mesmos
// números: reações, deslocamentos e esforços ao longo das barras.
TEST(Spatial, PlaneProjectsGiveTheSameNumbersAsThe2dSolver) {
    int compared = 0;
    for (const char* name : {"exemplo.viga", "exemplo_cargas.viga", "exemplo_portico.viga", "exemplo_predio.viga",
                             "exemplo_viga_concreto.viga"}) {
        SCOPED_TRACE(name);
        auto m = viga::persistence::load(std::filesystem::path(VIGA_TESTS_DIR) / "integration" / name).model;
        const auto plane = solver::analyze(m);
        if (!plane.results) continue;
        bool sideways = false;
        for (const auto& [node, s] : m.supports()) sideways = sideways || s.ux;
        if (!sideways) ASSERT_FALSE(m.setSupport(m.supports().begin()->first, model::kPinned));
        const auto reference = solver::analyze(m);
        ASSERT_TRUE(reference.results);
        for (const auto& [node, s] : std::map(m.supports())) {
            auto full = s;
            full.ud = full.rx = full.rv = true;
            ASSERT_FALSE(m.setSupport(node, full));
        }
        const auto space = solve(m);
        ++compared;
        double size = 1;
        for (const auto& r : reference.results->reactions)
            size = std::max({size, std::abs(r.force), std::abs(r.forceX), std::abs(r.moment)});
        for (const auto& r : reference.results->reactions)
            for (const auto& other : space.reactions) {
                if (other.node != r.node) continue;
                EXPECT_NEAR(other.value[0], r.forceX, 1e-7 * size);
                EXPECT_NEAR(other.value[2], r.force, 1e-7 * size);
                EXPECT_NEAR(other.value[4], r.moment, 1e-7 * size);
            }
        for (const auto& d : reference.results->displacements) {
            const auto other = displacement(space, d.node);
            EXPECT_NEAR(other[0], d.u, 1e-9);
            EXPECT_NEAR(other[2], d.v, 1e-9);
        }
        for (const auto& piece : reference.results->pieces) {
            const double s = (piece.s0 + piece.s1) / 2;
            for (const auto& other : space.pieces) {
                if (other.element != piece.element || s < other.s0 || s > other.s1) continue;
                EXPECT_NEAR(other.at(Effort::Axial, s), piece.axial(s), 1e-7 * size);
                EXPECT_NEAR(other.at(Effort::ShearY, s), piece.shear(s), 1e-7 * size);
                EXPECT_NEAR(other.at(Effort::MomentZ, s), piece.moment(s), 1e-7 * size);
                EXPECT_NEAR(other.moved(s)[1], piece.deflection(s), 1e-9);
                break;
            }
        }
    }
    EXPECT_GE(compared, 4);
}
}

TEST(Spatial, ExtremesAreReportedWithTheirPosition) {
    // Biengastada com carga uniforme: -qL²/12 nas pontas e +qL²/24 no meio.
    auto m = chain({{0, 0, 0}, {L, 0, 0}});
    ASSERT_FALSE(m.setSupport(2, model::kFixed3d));
    ASSERT_FALSE(m.addLoadOnElement({0, LoadType::Distributed, -P}, 1, 0, L));
    const auto r = solve(m);
    ASSERT_EQ(r.members.size(), 1u);
    const auto& moment = r.members[0].effort[static_cast<int>(Effort::MomentZ)];
    near(moment.max, P * L * L / 24);
    near(moment.min, -P * L * L / 12);
    near(moment.atMax, L / 2);
    EXPECT_TRUE(std::abs(moment.atMin) < 1e-6 || std::abs(moment.atMin - L) < 1e-6) << moment.atMin;
    const auto& shear = r.members[0].effort[static_cast<int>(Effort::ShearY)];
    near(shear.atMax, 0, L);
    near(shear.atMin, L);
}
