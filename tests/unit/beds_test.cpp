// Prédio e fundação juntos: radier e sapata corrida como corpo elástico ligado aos pilares.
#include "core/foundations/Beds.h"
#include "core/foundations/Elastic.h"
#include "core/foundations/FootingDesign.h"
#include "core/solver/Solver.h"
#include "core/solver/Spatial.h"
#include "helpers/Building.h"

#include <gtest/gtest.h>

#include <cmath>

using namespace viga;
using foundations::elastic::Column;
using model::StructuralModel;
using tests::Building;

namespace {
double lift(const solver::Results3d& r, int node, int k = 2) {
    for (const auto& d : r.displacements)
        if (d.node == node) return d.value[static_cast<std::size_t>(k)];
    ADD_FAILURE() << "sem o nó " << node;
    return 0;
}
double reaction(const solver::Results3d& r, int node, int k = 2) {
    for (const auto& q : r.reactions)
        if (q.node == node) return q.value[static_cast<std::size_t>(k)];
    ADD_FAILURE() << "sem apoio no nó " << node;
    return 0;
}
solver::Options together(bool on = true) {
    solver::Options o;
    o.soilShared = on;
    return o;
}
// Dois pilares soltos de 3 m sobre um radier de 8 × 6 m, tão rígido quanto se queira.
StructuralModel twoPosts(double e, double h, double kv) {
    StructuralModel m;
    model::Material c;
    c.name = "C", c.e = e, c.poisson = 0.2, c.strengthCompression = 30e6;
    EXPECT_FALSE(m.putMaterial(c));
    EXPECT_FALSE(m.putSection({0, "P", 0, 0, "cm2", "cm4", "square", {0.4}, "cm"}));
    for (double x : {0.0, 4.0}) {
        int low = 0, high = 0, bar = 0;
        EXPECT_FALSE(m.addNode3d({x, 0, 0}, false, &low));
        EXPECT_FALSE(m.addNode3d({x, 0, 3}, false, &high));
        EXPECT_FALSE(m.addElement(low, high, &bar));
        EXPECT_FALSE(m.assign({bar}, 1, 1));
        EXPECT_FALSE(m.setSupport(low, model::kFixed3d));
    }
    model::Footing f;
    f.node = 1, f.others = {3}, f.material = 1, f.kind = model::FootingKind::Raft;
    f.a = 8, f.b = 6, f.h = h, f.depth = 6, f.subgrade = kv, f.shift = 2.5, f.shiftY = 0.5, f.gap = 0.1;
    EXPECT_FALSE(m.putFooting(f));
    return m;
}
void push(StructuralModel& m, int node, double value, model::LoadDirection direction) {
    model::Load load{0, model::LoadType::PointForce, value};
    load.direction = direction;
    ASSERT_FALSE(m.addLoadOnNode(load, node));
}
// O radier do prédio de teste, com a borda a 50 cm dos eixos de fora.
void raft(Building& b, double h, double kv) {
    model::Footing f;
    f.node = b.node.at({0, 0, 0}), f.material = b.concrete, f.kind = model::FootingKind::Raft;
    for (const auto& [key, id] : b.node)
        if (std::get<2>(key) == 0 && id != f.node) f.others.push_back(id);
    f.a = b.x.back() + 1, f.b = b.y.back() + 1, f.shift = b.x.back() / 2, f.shiftY = b.y.back() / 2;
    f.h = h, f.subgrade = kv, f.gap = 0.1;
    ASSERT_FALSE(b.m.putFooting(f));
}
}

TEST(Beds, BeamFlexibilityMatchesHetenyi) {
    // Viga infinita: w = Pλ/(2k)·e^(−λx)(cos λx + sen λx); o giro de um momento, M·λ³/k·e^(−λx)(cos λx − sen λx).
    const double ei = 60e6, line = 30e6, lambda = std::pow(line / 4 / ei, 0.25);
    std::vector<double> ts;
    for (int i = 0; i <= 3000; ++i) ts.push_back(-15 + 0.01 * i);
    for (double x : {0.0, 1.0, 2.5}) {
        const std::vector<Column> columns{{0, 0, 0.01, 0}, {x + (x == 0 ? 0.5 : 0), 0, 0.01, 0}};
        const double at = columns[1].x, u = lambda * at;
        const auto f = foundations::elastic::beamFlexibility(ts, ei, line, columns);
        ASSERT_EQ(f.size(), 16u);
        EXPECT_NEAR(f[0], lambda / 2 / line, 0.002 * f[0]);
        EXPECT_NEAR(f[2], lambda / 2 / line * std::exp(-u) * (std::cos(u) + std::sin(u)), 0.003 * f[0]);
        EXPECT_NEAR(f[5], std::pow(lambda, 3) / line, 0.01 * f[5]);
        EXPECT_NEAR(f[7], std::pow(lambda, 3) / line * std::exp(-u) * (std::cos(u) - std::sin(u)), 0.01 * f[5]);
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c) EXPECT_DOUBLE_EQ(f[static_cast<std::size_t>(4 * r + c)], f[static_cast<std::size_t>(4 * c + r)]);
    }
    // Torção: θ = T/(2√(GJ·t))·e^(−√(t/GJ)·x).
    const double gj = 8e6, turn = 2e6, decay = std::sqrt(turn / gj);
    const auto t = foundations::elastic::twistFlexibility(ts, gj, turn, {{0, 0, 0.01, 0}, {1.5, 0, 0.01, 0}});
    EXPECT_NEAR(t[0], 1 / (2 * std::sqrt(gj * turn)), 0.01 * t[0]);
    EXPECT_NEAR(t[1], std::exp(-decay * 1.5) / (2 * std::sqrt(gj * turn)), 0.01 * t[0]);
}

TEST(Beds, AStiffRaftMovesAsARigidBase) {
    const double kv = 20e6, a = 8, b = 6, cx = 2.5, cy = 0.5, p = 900e3, h = 40e3, height = 3;
    const auto base = twoPosts(1e13, 3, kv);
    const double area = kv * a * b, ix = kv * b * a * a * a / 12, iy = kv * a * b * b * b / 12;
    auto m = base;
    // Com a profundidade: a estrutura é plana, mas o radier gira nas duas direções.
    const auto solve = [](const StructuralModel& one) {
        solver::SpatialSettings s;
        s.beds = std::make_shared<const std::vector<foundations::Bed>>(foundations::bedsOf(one));
        return solver::analyzeSpatial(one, s).results;
    };
    push(m, 2, -p, model::LoadDirection::Y);
    auto r = solve(m);
    ASSERT_TRUE(r);
    // A mola em cada nó da malha aumenta a inércia do solo em 2/n²: até 1,4% nesta placa.
    // Recalque de corpo rígido sob a força no primeiro pilar, que está em (−2,5; −0,5) do centro.
    const auto w = [&](double x, double y) { return p / area + p * (0 - cx) * (x - cx) / ix + p * (0 - cy) * (y - cy) / iy; };
    EXPECT_NEAR(lift(*r, 1), -w(0, 0), 0.006 * w(0, 0));
    EXPECT_NEAR(lift(*r, 3), -w(4, 0), 0.006 * w(0, 0));
    EXPECT_NEAR(reaction(*r, 1), p, 1e-3 * p);
    EXPECT_NEAR(reaction(*r, 3), 0, 1e-3 * p) << "o pilar solto só acompanha";
    // Força horizontal no topo, nas duas direções: a base toda gira, e o outro pé sobe ou desce.
    m = base;
    push(m, 2, h, model::LoadDirection::X);
    r = solve(m);
    ASSERT_TRUE(r);
    const double turn = h * height / ix;
    EXPECT_NEAR(lift(*r, 3), -turn * (4 - cx), 0.03 * turn);
    EXPECT_NEAR(lift(*r, 1), turn * cx, 0.03 * turn);
    EXPECT_NEAR(std::abs(lift(*r, 3, 4)), turn, 0.03 * turn);
    EXPECT_NEAR(lift(*r, 4, 0), turn * height, 0.01 * turn * height) << "o topo do outro pilar anda junto";
    m = base;
    push(m, 2, h, model::LoadDirection::Depth);
    r = solve(m);
    ASSERT_TRUE(r);
    const double side = h * height / iy;
    EXPECT_NEAR(lift(*r, 1), side * cy, 0.01 * side);
    EXPECT_NEAR(lift(*r, 3), side * cy, 0.01 * side);
    EXPECT_NEAR(lift(*r, 4, 1), side * height, 0.015 * side * height);
}

TEST(Beds, TheBuildingSettlesAsTheRaftDesignSays) {
    // O recalque de cada pilar no cálculo do prédio é o que a placa do projeto dá com as reações dele.
    Building b;
    b.floors = 4;
    b.build();
    raft(b, 0.5, 25e6);
    auto o = together();
    o.selfWeight = true;
    const auto free = solver::analyze(b.m, o).spatial, stiff = solver::analyze(b.m, {.selfWeight = true, .soilShared = false}).spatial;
    ASSERT_TRUE(free && stiff);
    const auto& f = b.m.footings().begin()->second;
    foundations::Loads loads;
    const auto cases = [&](int node) {
        const auto v = foundations::reactionAt(*free, node);
        return std::vector<foundations::Case>{{"caso", v}};
    };
    loads.soil = loads.ultimate = cases(f.node);
    for (int node : f.others) loads.others.push_back({cases(node), cases(node), 0.0125});
    const auto design = foundations::designFooting(b.m, f, loads);
    ASSERT_EQ(design.sunk.size(), 12u);
    const auto plan = foundations::layoutOf(b.m, f);
    double total = 0, before = 0, most = 0, least = 1;
    for (std::size_t q = 0; q < plan.pillars.size(); ++q) {
        const int node = plan.pillars[q].node;
        EXPECT_NEAR(-lift(*free, node), design.sunk[q], 0.02 * design.sunk[q]) << "pilar " << q;
        total += reaction(*free, node), before += reaction(*stiff, node);
        most = std::max(most, design.sunk[q]), least = std::min(least, design.sunk[q]);
    }
    EXPECT_NEAR(total, before, 1e-6 * total) << "a carga toda chega ao solo";
    EXPECT_GT(most, 1.05 * least);
    // O pilar que afunda mais passa carga para os que afundam menos.
    const auto deepest = static_cast<std::size_t>(std::max_element(design.sunk.begin(), design.sunk.end()) - design.sunk.begin());
    const int middle = plan.pillars[deepest].node;
    EXPECT_LT(reaction(*free, middle), 0.99 * reaction(*stiff, middle));
    double gained = 0;  // as reações andam para onde o solo cede menos
    for (std::size_t q = 0; q < plan.pillars.size(); ++q)
        gained += (reaction(*free, plan.pillars[q].node) - reaction(*stiff, plan.pillars[q].node)) * design.sunk[q];
    EXPECT_LT(gained, 0);
    // Solo muito duro: volta aos apoios que não cedem.
    auto rock = b.m;
    auto hard = f;
    hard.subgrade = 1e10;
    ASSERT_FALSE(rock.putFooting(hard));
    const auto firm = solver::analyze(rock, o).spatial;
    ASSERT_TRUE(firm);
    EXPECT_NEAR(reaction(*firm, middle), reaction(*stiff, middle), 0.01 * reaction(*stiff, middle));
}

TEST(Beds, FlatProjectsGiveTheSameAsTheSpatialSolver) {
    // Pórtico plano sobre sapata corrida: os dois solvers, e as análises de segunda ordem.
    StructuralModel m;
    model::Material c;
    c.name = "C", c.e = 25e9, c.poisson = 0.2, c.strengthCompression = 25e6;
    ASSERT_FALSE(m.putMaterial(c));
    ASSERT_FALSE(m.putSection({0, "P", 0, 0, "cm2", "cm4", "square", {0.3}, "cm"}));
    ASSERT_FALSE(m.putSection({0, "V", 0, 0, "cm2", "cm4", "rectangle", {0.2, 0.5}, "cm"}));
    for (int i = 0; i < 3; ++i) {
        ASSERT_FALSE(m.addNodeAt(5.0 * i, 0, false));
        ASSERT_FALSE(m.addNodeAt(5.0 * i, 3, false));
        ASSERT_FALSE(m.addElement(2 * i + 1, 2 * i + 2));
        ASSERT_FALSE(m.setSupport(2 * i + 1, i == 2 ? model::kPinned : model::kFixed));
    }
    ASSERT_FALSE(m.addElement(2, 4));
    ASSERT_FALSE(m.addElement(4, 6));
    ASSERT_FALSE(m.assign({1, 2, 3}, 1, 1));
    ASSERT_FALSE(m.assign({4, 5}, 1, 2));
    ASSERT_FALSE(m.addLoad({0, model::LoadType::Distributed, -40e3}, {0, 3}, {10, 3}));
    model::Load wind{0, model::LoadType::PointForce, 15e3};
    wind.direction = model::LoadDirection::X;
    ASSERT_FALSE(m.addLoadOnNode(wind, 2));
    model::Footing f;
    f.node = 1, f.others = {3, 5}, f.material = 1, f.kind = model::FootingKind::Strip;
    f.a = 11, f.b = 1.2, f.h = 0.4, f.beamWidth = 0.3, f.beamHeight = 0.6, f.shift = 5, f.subgrade = 30e6, f.gap = 0.1;
    ASSERT_FALSE(m.putFooting(f));
    const auto beds = foundations::bedsOf(m);
    ASSERT_EQ(beds.size(), 1u);
    const auto flat = solver::analyze(m, together()).results, rigid = solver::analyze(m, together(false)).results;
    ASSERT_TRUE(flat && rigid);
    solver::SpatialSettings set;
    set.planar = true, set.beds = std::make_shared<const std::vector<foundations::Bed>>(beds);
    const auto deep = solver::analyzeSpatial(m, set).results;
    ASSERT_TRUE(deep);
    double sum = 0;
    for (const auto& q : flat->reactions) {
        EXPECT_NEAR(q.force, reaction(*deep, q.node), 1) << q.node;
        EXPECT_NEAR(q.moment, reaction(*deep, q.node, 4), 1) << q.node;
        sum += q.force;
    }
    EXPECT_NEAR(sum, 400e3, 1);
    const auto sunk = [](const solver::Results& r, int node) {
        for (const auto& d : r.displacements)
            if (d.node == node) return d.v;
        return 0.0;
    };
    for (int node : {1, 3, 5}) {
        EXPECT_NEAR(sunk(*flat, node), lift(*deep, node), 1e-9);
        EXPECT_LT(sunk(*flat, node), -1e-3);
        EXPECT_EQ(sunk(*rigid, node), 0);
    }
    for (const auto type : {solver::AnalysisType::PDelta, solver::AnalysisType::LargeDisplacement}) {
        auto o = together();
        o.type = type;
        const auto r = solver::analyze(m, o).results;
        ASSERT_TRUE(r) << int(type);
        double all = 0;
        for (const auto& q : r->reactions) all += q.force;
        EXPECT_NEAR(all, 400e3, 50);
        for (int node : {1, 3, 5}) EXPECT_NEAR(sunk(*r, node), sunk(*flat, node), 0.05 * std::abs(sunk(*flat, node)));
    }
}
