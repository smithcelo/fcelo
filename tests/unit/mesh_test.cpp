#include "core/concrete/Schedule.h"
#include "core/concrete/Takeoff.h"
#include "core/model/Fragment.h"
#include "core/slabs/Floor.h"
#include "core/slabs/SlabDesign.h"
#include "core/slabs/Slabs.h"
#include "core/solver/Expanded.h"
#include "core/solver/Solver.h"
#include "persistence/ProjectSerializer.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>

// Lajes por malha: contorno livre, borda sem viga, balanço e abertura. Conferidas com as tabelas
// de Timoshenko (Theory of Plates and Shells), com vigas e balanços de solução fechada e com o
// equilíbrio.
namespace {
using namespace viga;
using model::NodeId;
using model::PlanPoint;
using model::Slab;
using model::StructuralModel;

constexpr double kLoad = 10e3;  // N/m²

struct Floor {
    StructuralModel m;
    int beam = 0, column = 0;

    Floor(double beamHeight, double poisson, double columnSide, double beamWidth = 0.3) {
        EXPECT_FALSE(m.putMaterial({0, "C25", 25e9, "GPa", 2.6e6, 25e6, 25e3, poisson}));
        EXPECT_FALSE(m.putSection({0, "V", 0, 0, "cm2", "cm4", "rectangle", {beamWidth, beamHeight}, "cm"}, &beam));
        EXPECT_FALSE(m.putSection({0, "P", 0, 0, "cm2", "cm4", "rectangle", {columnSide, columnSide}, "cm"}, &column));
    }
    NodeId node(double x, double y, double z = 3) {
        if (const auto found = m.nodeAtPoint({x, y, z})) return *found;
        NodeId id = 0;
        EXPECT_FALSE(m.addNode3d({x, y, z}, false, &id));
        return id;
    }
    void bar(NodeId a, NodeId b, int section) {
        int id = 0;
        EXPECT_FALSE(m.addElement(a, b, &id));
        EXPECT_FALSE(m.assign({id}, 1, section));
    }
    void pillar(double x, double y) {
        bar(node(x, y, 0), node(x, y), column);
        EXPECT_FALSE(m.setSupport(node(x, y, 0), model::kFixed3d));
    }
    void girder(double x0, double y0, double x1, double y1) { bar(node(x0, y0), node(x1, y1), beam); }
    // Contorno em coordenadas da estrutura; a referência é o nó (x, y).
    std::string slab(double x, double y, const std::vector<PlanPoint>& outline, double h = 0.10, int* id = nullptr,
                     const std::vector<std::vector<PlanPoint>>& openings = {}, double edge = 0) {
        Slab s;
        s.material = 1, s.thickness = h, s.finishes = 0, s.live = kLoad, s.cover = 0.02, s.edgeLoad = edge;
        s.corners = {node(x, y), 0, 0, 0};
        for (const auto& p : outline) s.outline.push_back({p[0] - x, p[1] - y});
        for (const auto& hole : openings) {
            auto& out = s.openings.emplace_back();
            for (const auto& p : hole) out.push_back({p[0] - x, p[1] - y});
        }
        return m.putSlab(s, id).value_or("");
    }
};
std::vector<PlanPoint> box(double x0, double y0, double x1, double y1) { return {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}; }

// Retângulo a × b com pilares esbeltos nos cantos e vigas nos lados pedidos (bits: y0, x1, y1, x0).
Floor plate(double a, double b, int sides) {
    Floor f(4.0, 0.3, 0.05);
    const double x[4] = {0, a, a, 0}, y[4] = {0, 0, b, b};
    for (int k = 0; k < 4; ++k) f.pillar(x[k], y[k]);
    for (int k = 0; k < 4; ++k)
        if (sides >> k & 1) f.girder(x[k], y[k], x[(k + 1) % 4], y[(k + 1) % 4]);
    EXPECT_EQ(f.slab(0, 0, box(0, 0, a, b)), "");
    return f;
}
struct Peak {
    double w = 0, mx = 0, my = 0;  // em q·a⁴/D e q·a²
};
Peak peak(const Floor& f, double a) {
    const auto floor = slabs::solveFloor(f.m, 3, false, {true, 1e-6, false});
    EXPECT_EQ(floor->error, "");
    const auto field = slabs::fieldOf(*floor, 1, 0, 1, false);
    Peak p;
    for (const auto& q : field.points) p.w = std::max(p.w, q.w[0]), p.mx = std::max(p.mx, q.mx[0]), p.my = std::max(p.my, q.my[0]);
    p.w /= kLoad * std::pow(a, 4) / floor->rigidity.at(1);
    p.mx /= kLoad * a * a, p.my /= kLoad * a * a;
    return p;
}
const slabs::SlabDesign& of(const std::vector<slabs::SlabDesign>& all, int id) {
    return *std::find_if(all.begin(), all.end(), [&](const auto& d) { return d.id == id; });
}
double load(const std::vector<model::Load>& loads) {
    double total = 0;
    for (const auto& l : loads)
        if (l.type == model::LoadType::PointForce) total -= l.value;
        else if (l.type == model::LoadType::Distributed)
            for (const auto& s : l.segments) total -= (l.value + l.valueEnd.value_or(l.value)) / 2 * (s.b - s.a);
    return total;
}

TEST(SlabMesh, PlatesMatchTimoshenko) {
    const auto square = peak(plate(4, 4, 15), 4);
    EXPECT_NEAR(square.w, 0.00406, 0.00406 * 0.015);
    EXPECT_NEAR(square.mx, 0.0479, 0.0479 * 0.015);
    EXPECT_NEAR(square.my, 0.0479, 0.0479 * 0.015);
    const auto longer = peak(plate(4, 6, 15), 4);
    EXPECT_NEAR(longer.w, 0.00772, 0.00772 * 0.015);
    EXPECT_NEAR(longer.mx, 0.0812, 0.0812 * 0.015);
    EXPECT_NEAR(longer.my, 0.0498, 0.0498 * 0.015);
}

TEST(SlabMesh, FreeEdgesMatchTimoshenko) {
    // Três lados apoiados e um livre: máximos no meio da borda livre.
    const auto free = peak(plate(4, 4, 1 + 2 + 8), 4);
    EXPECT_NEAR(free.w, 0.01286, 0.01286 * 0.02);
    EXPECT_NEAR(free.mx, 0.112, 0.112 * 0.02);
    // Dois lados opostos apoiados.
    const auto two = peak(plate(4, 4, 2 + 8), 4);
    EXPECT_NEAR(two.w, 0.01509, 0.01509 * 0.025);
    EXPECT_NEAR(two.mx, 0.1318, 0.1318 * 0.02);
}

TEST(SlabMesh, SlabStraightOnColumnsIsSolvedButRefusedForPunching) {
    const auto f = plate(4, 4, 0);
    EXPECT_NEAR(peak(f, 4).w, 0.0255, 0.0255 * 0.03);  // apoiada só nos quatro cantos
    const auto all = slabs::designSlabs(f.m, false);
    ASSERT_TRUE(all[0].meshed);
    EXPECT_TRUE(std::any_of(all[0].failures.begin(), all[0].failures.end(), [](const auto& t) { return t.find("punção") != std::string::npos; }));
}

// Balanço de 1,5 m ao longo de uma viga de 9 m com pilares a cada 3 m.
struct Cantilever {
    static constexpr double c = 1.5, length = 9;
    Floor f;
    int id = 0;
    // stiff: viga e pilares que não giram.
    explicit Cantilever(double h = 0.2, double edge = 0, bool stiff = false) : f(stiff ? 3 : 0.6, 0.2, stiff ? 3 : 0.4, stiff ? 3 : 0.3) {
        for (double x : {0.0, 3.0, 6.0, 9.0}) f.pillar(x, 0);
        for (double x : {0.0, 3.0, 6.0}) f.girder(x, 0, x + 3, 0);
        EXPECT_EQ(f.slab(0, 0, box(0, 0, length, c), h, &id, {}, edge), "");
    }
};

TEST(SlabMesh, CantileverMatchesStatics) {
    const Cantilever s(0.2, 0, true);
    const auto d = slabs::designSlabs(s.f.m, false).front();
    ASSERT_TRUE(d.errors.empty());
    EXPECT_TRUE(d.meshed);
    EXPECT_TRUE(d.cantilever);
    ASSERT_EQ(d.lines.size(), 1u);
    // M = q·c²/2: sobre viga que não gira, a faixa trabalha como balanço cilíndrico.
    const double moment = kLoad * 1.5 * 1.5 / 2;
    EXPECT_NEAR(d.lines[0].moment, moment, moment * 0.04);
    // Vão de referência da flecha: o dobro do balanço (NBR 6118, tabela 13.3).
    EXPECT_NEAR(d.span, 3.0, 1e-9);
    // Flecha elástica na ponta, sobre viga parada: q·c⁴/8EI, quase permanente.
    const double quasi = 0.3 * kLoad, inertia = 25e9 * std::pow(0.2, 3) / 12;
    const double stiff = quasi * std::pow(1.5, 4) / 8 / inertia;
    EXPECT_GT(d.elastic, stiff * 0.93);
    EXPECT_LT(d.elastic, stiff * 1.03);
    // As barras principais ficam em cima e atravessam a viga.
    const auto top = std::find_if(d.steel.begin(), d.steel.end(), [](const auto& t) { return t.face == slabs::SlabFace::Top; });
    ASSERT_NE(top, d.steel.end());
    EXPECT_FALSE(top->alongX);
    EXPECT_NEAR(top->md, 1.4 * d.lines[0].moment, 1);
    EXPECT_GT(top->length, 1.4);
}

TEST(SlabMesh, CantileverMomentGathersAtTheColumnsButTheSumIsStatics) {
    const Cantilever s(0.2);
    const auto floor = slabs::solveFloor(s.f.m, 3, false, {});
    const auto field = slabs::fieldOf(*floor, 1, 1, 1, true);
    double sum = 0, most = 0;
    for (int i = 0; i < field.nx; ++i) {
        const auto &p = field.at(i, 0), &q = field.at(i + 1, 0);
        sum -= (p.my[0] + q.my[0]) / 2 * (q.x - p.x);
        most = std::max(most, -p.my[0]);
    }
    const double mean = kLoad * 1.5 * 1.5 / 2;
    EXPECT_NEAR(sum / 9, mean, mean * 0.01);
    const auto d = slabs::designSlabs(s.f.m, false).front();
    EXPECT_GT(d.lines[0].moment, mean);
    EXPECT_LT(d.lines[0].moment, most);
}

TEST(SlabMesh, ThinCantileversGetTheExtraFactor) {
    const Cantilever s(0.12);
    const auto d = slabs::designSlabs(s.f.m, false).front();
    EXPECT_NEAR(d.gammaN, 1.95 - 0.05 * 12, 1e-9);
    const auto top = std::find_if(d.steel.begin(), d.steel.end(), [](const auto& t) { return t.face == slabs::SlabFace::Top; });
    EXPECT_NEAR(top->md, 1.4 * 1.35 * d.lines[0].moment, 1);
    EXPECT_DOUBLE_EQ(slabs::designSlabs(Cantilever(0.2).f.m, false).front().gammaN, 1);
}

TEST(SlabMesh, CantileverTwistsTheBeamAndReachesTheBase) {
    const Cantilever s(0.2, 2e3);
    const auto r = solver::analyze(s.f.m, solver::Options{});
    ASSERT_TRUE(r.spatial);
    double vertical = 0, overturn = 0;
    for (const auto& x : r.spatial->reactions) vertical += x.value[2], overturn += x.value[3];  // todos em y = 0
    const double weight = kLoad * 9 * 1.5 + 2e3 * (9 + 2 * 1.5);  // borda livre nos três lados
    EXPECT_NEAR(vertical, weight, weight * 1e-6);
    const double moment = kLoad * 9 * 1.5 * 0.75 + 2e3 * 9 * 1.5 + 2 * 2e3 * 1.5 * 0.75;
    EXPECT_NEAR(std::abs(overturn), moment, moment * 1e-4);
    double twist = 0;
    for (const auto& b : r.spatial->members) {
        const auto& t = b.effort[static_cast<int>(solver::Effort::Torsion)];
        twist = std::max({twist, std::abs(t.min), std::abs(t.max)});
    }
    EXPECT_GT(twist, moment / 9 * 1.0);  // cada vão leva a metade de 3 m
}

TEST(SlabMesh, SlabsAreContinuousOverStiffBeams) {
    // Dois vãos de 4 m, longos na outra direção: negativo q·l²/8 e positivo 9·q·l²/128.
    Floor f(4.0, 0.2, 0.05);
    for (double x : {0.0, 4.0, 8.0}) {
        f.pillar(x, 0), f.pillar(x, 16);
        f.girder(x, 0, x, 16);
    }
    f.girder(0, 0, 4, 0), f.girder(4, 0, 8, 0), f.girder(0, 16, 4, 16), f.girder(4, 16, 8, 16);
    EXPECT_EQ(f.slab(0, 0, box(0, 0, 4, 16)), "");
    EXPECT_EQ(f.slab(4, 0, box(4, 0, 8, 16)), "");
    const auto all = slabs::designSlabs(f.m, false, 1.4, 1.4, {true, 1e-6, false});
    const auto& d = all[0];
    double middle = 0;
    for (const auto& l : d.lines)
        if (!l.support.alongX && l.support.continuous()) middle = l.moment;
    EXPECT_NEAR(middle, kLoad * 16 / 8, kLoad * 16 / 8 * 0.03);
    EXPECT_NEAR(d.mxBottom, 9 * kLoad * 16 / 128, 9 * kLoad * 16 / 128 * 0.04);
    // A barra sobre a viga aparece uma vez só, na laje de menor número.
    const auto over = [](const slabs::SlabDesign& s) {
        return std::count_if(s.steel.begin(), s.steel.end(), [&](const auto& t) {
            return t.face == slabs::SlabFace::Top && t.support >= 0 && s.lines[static_cast<std::size_t>(t.support)].support.continuous();
        });
    };
    EXPECT_EQ(over(all[0]), 1);
    EXPECT_EQ(over(all[1]), 0);
}

TEST(SlabMesh, BeamsOfTheFrameAgreeWithTheFloor) {
    // A viga do pórtico, com as cargas da malha, tem o momento que a própria malha deu a ela.
    Floor f(0.5, 0.2, 0.3);
    for (double x : {0.0, 6.0})
        for (double y : {0.0, 5.0}) f.pillar(x, y);
    f.girder(0, 0, 6, 0), f.girder(6, 0, 6, 5), f.girder(6, 5, 0, 5), f.girder(0, 5, 0, 0);
    EXPECT_EQ(f.slab(0, 0, box(0, 0, 6, 5), 0.12), "");
    solver::Options o;
    o.slabMesh = true;
    const auto r = solver::analyze(f.m, o);
    ASSERT_TRUE(r.spatial);
    double up = 0, most = 0;
    for (const auto& x : r.spatial->reactions) up += x.value[2];
    EXPECT_NEAR(up, kLoad * 30, kLoad * 30 * 1e-6);
    for (const auto& b : r.spatial->members)
        if (b.element == 5) most = std::max(std::abs(b.effort[static_cast<int>(solver::Effort::MomentZ)].min), std::abs(b.effort[static_cast<int>(solver::Effort::MomentZ)].max));
    const auto floor = slabs::solveFloor(f.m, 3, false, {true, 1, false});
    const double rigidity = 25e9 * 0.3 * std::pow(0.5, 3) / 12;
    double expected = 0;
    for (std::size_t i = 0; i + 1 < floor->xs.size(); ++i) {
        const double h = floor->xs[i + 1] - floor->xs[i];
        const auto &p = floor->moved[i][slabs::kLive], &q = floor->moved[i + 1][slabs::kLive];
        expected = std::max(expected, std::abs(rigidity * (6 / h / h * (p[0] - q[0]) + (4 * p[1] + 2 * q[1]) / h)));
    }
    EXPECT_NEAR(most, expected, expected * 0.02);
}

TEST(SlabMesh, ShortBeamsKeepTheEquilibrium) {
    // Trechos de viga de 0,6 a 1 m, com dois ou três elementos cada, e pilares só nos cantos.
    Floor f(0.5, 0.2, 0.3);
    const std::vector<double> xs{0, 0.6, 1.4, 4, 5}, ys{0, 0.7, 4};
    for (double x : {0.0, 5.0})
        for (double y : {0.0, 4.0}) f.pillar(x, y);
    for (std::size_t i = 1; i < xs.size(); ++i)
        for (double y : {0.0, 4.0}) f.girder(xs[i - 1], y, xs[i], y);
    for (std::size_t j = 1; j < ys.size(); ++j)
        for (double x : {0.0, 5.0}) f.girder(x, ys[j - 1], x, ys[j]);
    f.girder(0.6, 0, 0.6, 0.7), f.girder(0.6, 0.7, 0.6, 4), f.girder(0, 0.7, 0.6, 0.7);
    EXPECT_EQ(f.slab(0, 0, box(0, 0, 5, 4), 0.12), "");
    const auto floor = slabs::solveFloor(f.m, 3, false, {});
    for (const auto& l : floor->loads) ASSERT_TRUE(std::isfinite(l.value) && std::isfinite(l.valueEnd.value_or(0)));
    EXPECT_NEAR(load(floor->loads), kLoad * 20, kLoad * 20 * 1e-6);
    const auto r = solver::analyze(f.m, solver::Options{});
    ASSERT_TRUE(r.spatial) << (r.errors.empty() ? "" : r.errors.front());
    // Força e momentos em relação à origem.
    double up = 0, aboutX = 0, aboutY = 0;
    for (const auto& x : r.spatial->reactions) {
        const auto p = f.m.point3d(x.node);
        up += x.value[2], aboutX += x.value[3] + p.y * x.value[2], aboutY += x.value[4] - p.x * x.value[2];
    }
    EXPECT_NEAR(up, kLoad * 20, 1);
    EXPECT_NEAR(aboutX, kLoad * 20 * 2, kLoad * 20 * 2 * 0.002);
    EXPECT_NEAR(aboutY, -kLoad * 20 * 2.5, kLoad * 20 * 2.5 * 0.002);
}

TEST(SlabMesh, ShapesAreChecked) {
    Floor f(0.5, 0.2, 0.3);
    for (double x : {0.0, 6.0})
        for (double y : {0.0, 5.0}) f.pillar(x, y);
    f.girder(0, 0, 6, 0), f.girder(6, 0, 6, 5), f.girder(6, 5, 0, 5), f.girder(0, 5, 0, 0);
    const auto refused = [&](const std::vector<PlanPoint>& outline, const std::vector<std::vector<PlanPoint>>& holes = {}) {
        StructuralModel copy = f.m;
        int id = 0;
        const auto text = f.slab(0, 0, outline, 0.12, &id, holes);
        if (!text.empty()) return text;
        const auto problem = slabs::check(f.m, f.m.slabs().at(id));
        f.m = copy;
        return problem;
    };
    EXPECT_EQ(refused(box(0, 0, 6, 5)), "");
    EXPECT_NE(refused({{0, 0}, {6, 0}, {5, 5}, {0, 5}}), "");                         // lado inclinado
    EXPECT_NE(refused({{0, 0}, {6, 0}, {6, 5}}), "");                                 // três cantos
    EXPECT_NE(refused(box(0, 0, 6, 5), {box(5, 1, 7, 2)}), "");                        // abertura para fora
    EXPECT_NE(refused(box(0, 0, 6, 5), {box(1, 1, 3, 3), box(2, 2, 4, 4)}), "");       // aberturas que se cruzam
    int id = 0;
    EXPECT_EQ(f.slab(0, 0, box(0, 0, 6, 5), 0.12, &id), "");
    EXPECT_EQ(f.slab(0, 0, box(1, 1, 3, 3), 0.12, &id), "");
    EXPECT_NE(slabs::check(f.m, f.m.slabs().at(id)), "");  // uma sobre a outra
}

// Vão em L: 8 × 8 m menos o quadrado de 4 m do canto.
Floor corner() {
    Floor f(0.5, 0.2, 0.3);
    for (const auto& [x, y] : std::vector<std::pair<double, double>>{{0, 0}, {8, 0}, {8, 4}, {4, 4}, {4, 8}, {0, 8}}) f.pillar(x, y);
    f.girder(0, 0, 8, 0), f.girder(8, 0, 8, 4), f.girder(8, 4, 4, 4), f.girder(4, 4, 4, 8), f.girder(4, 8, 0, 8), f.girder(0, 8, 0, 0);
    return f;
}

TEST(SlabMesh, LShapedBaysAreFoundAndSolved) {
    auto f = corner();
    EXPECT_TRUE(slabs::bays(f.m).empty());
    const auto found = slabs::irregularBays(f.m);
    ASSERT_EQ(found.size(), 1u);
    EXPECT_NEAR(found[0].area(), 48, 1e-9);
    EXPECT_EQ(found[0].outline.size(), 6u);
    EXPECT_TRUE(found[0].contains(2, 6));
    EXPECT_FALSE(found[0].contains(6, 6));
    int id = 0;
    ASSERT_EQ(f.slab(0, 0, found[0].outline, 0.14, &id), "");
    EXPECT_TRUE(slabs::irregularBays(f.m).empty());
    const auto all = slabs::designSlabs(f.m, false);
    ASSERT_TRUE(all[0].errors.empty());
    EXPECT_TRUE(all[0].meshed);
    EXPECT_NEAR(all[0].reaction, kLoad * 48, 1);
    EXPECT_FALSE(all[0].cantilever);
    // Junto do canto reentrante, as duas vigas de dentro têm momento negativo.
    double inner = 0;
    for (const auto& l : all[0].lines)
        if (std::abs(l.support.at - 4) < 1e-6) inner = std::max(inner, l.moment);
    EXPECT_GT(inner, 0.05 * kLoad * 16);
    // As barras de baixo seguem o contorno: as faixas somam a área.
    for (const auto face : {slabs::SlabFace::BottomX, slabs::SlabFace::BottomY}) {
        double area = 0;
        for (const auto& s : all[0].steel)
            if (s.face == face) area += s.band.lx() * s.band.ly();
        EXPECT_NEAR(area, 48, 1e-6);
    }
    const auto floor = slabs::solveFloor(f.m, 3, false, {});
    EXPECT_NEAR(load(floor->loads), kLoad * 48, kLoad * 48 * 1e-6);
    EXPECT_NEAR(floor->total, kLoad * 48, 1);
}

TEST(SlabMesh, OpeningsTakeLoadAwayAndGetExtraBars) {
    Floor f(0.6, 0.2, 0.3), whole = f;
    for (Floor* g : {&f, &whole}) {
        for (double x : {0.0, 6.0})
            for (double y : {0.0, 6.0}) g->pillar(x, y);
        g->girder(0, 0, 6, 0), g->girder(6, 0, 6, 6), g->girder(6, 6, 0, 6), g->girder(0, 6, 0, 0);
    }
    EXPECT_EQ(f.slab(0, 0, box(0, 0, 6, 6), 0.14, nullptr, {box(2, 2, 3.5, 4)}), "");
    EXPECT_EQ(whole.slab(0, 0, box(0, 0, 6, 6), 0.14), "");
    const auto cut = slabs::designSlabs(f.m, false).front(), full = slabs::designSlabs(whole.m, false).front();
    ASSERT_TRUE(cut.errors.empty());
    EXPECT_NEAR(full.reaction - cut.reaction, kLoad * 3, 1);
    const auto floor = slabs::solveFloor(f.m, 3, false, {});
    EXPECT_NEAR(load(floor->loads), kLoad * 33, kLoad * 33 * 1e-6);
    EXPECT_GT(cut.mxBottom + cut.myBottom, full.mxBottom + full.myBottom);
    // Reforço nas duas direções, no mínimo metade do aço cortado de cada lado.
    double cutX = 0, given = 0;
    for (const auto& s : cut.steel) {
        if (s.face == slabs::SlabFace::BottomX) cutX = s.provided * 2;
        if (s.face == slabs::SlabFace::Opening && s.alongX) { given = s.provided; EXPECT_GT(s.length, 1.5); }
    }
    EXPECT_GE(given, cutX * 0.999);
    EXPECT_EQ(std::count_if(cut.steel.begin(), cut.steel.end(), [](const auto& s) { return s.face == slabs::SlabFace::Opening; }), 2);
}

TEST(SlabMesh, RectangularFloorsKeepTheOldMethodUnlessAsked) {
    Floor f(0.5, 0.2, 0.3);
    for (double x : {0.0, 5.0})
        for (double y : {0.0, 4.0}) f.pillar(x, y);
    f.girder(0, 0, 5, 0), f.girder(5, 0, 5, 4), f.girder(5, 4, 0, 4), f.girder(0, 4, 0, 0);
    Slab s;
    s.material = 1, s.thickness = 0.12, s.live = kLoad, s.corners = {f.node(0, 0), f.node(5, 0), f.node(5, 4), f.node(0, 4)};
    EXPECT_FALSE(f.m.putSlab(s));
    EXPECT_FALSE(slabs::designSlabs(f.m, true).front().meshed);
    EXPECT_EQ(slabs::loaded(f.m, true).meshed, 0);
    EXPECT_TRUE(slabs::designSlabs(f.m, true, 1.4, 1.4, {true}).front().meshed);
    const auto old = slabs::loaded(f.m, true), mesh = slabs::loaded(f.m, true, {true});
    EXPECT_EQ(mesh.meshed, 1);
    EXPECT_NEAR(mesh.total, old.total, old.total * 1e-6);
    // Uma laje em balanço no mesmo piso leva o piso inteiro para a malha.
    EXPECT_EQ(f.slab(5, 0, box(5, 0, 6, 4), 0.12), "");
    for (const auto& d : slabs::designSlabs(f.m, true)) EXPECT_TRUE(d.meshed);
}

TEST(SlabMesh, FilesKeepTheShapeAndOldOnesDoNotChange) {
    auto f = corner();
    persistence::Project project;
    project.model = f.m;
    const auto before = persistence::toJson(project);
    EXPECT_EQ(before.find("\"slabMesh\""), std::string::npos);
    EXPECT_EQ(before.find("\"9.0\""), std::string::npos);
    int id = 0;
    ASSERT_EQ(f.slab(0, 0, {{0, 0}, {8, 0}, {8, 4}, {4, 4}, {4, 8}, {0, 8}}, 0.14, &id, {box(1, 1, 2, 2)}, 1.5e3), "");
    project.model = f.m;
    project.analysis.slabMesh = true;
    const auto text = persistence::toJson(project);
    EXPECT_NE(text.find("\"9.0\""), std::string::npos);
    const auto again = persistence::fromJson(text);
    EXPECT_EQ(again.model.slabs().at(id), f.m.slabs().at(id));
    EXPECT_TRUE(again.analysis.slabMesh);
}

TEST(SlabMesh, MaterialsAndSheetsFollowTheShape) {
    auto f = corner();
    int id = 0;
    ASSERT_EQ(f.slab(0, 0, {{0, 0}, {8, 0}, {8, 4}, {4, 4}, {4, 8}, {0, 8}}, 0.18, &id, {box(1, 1, 2, 2)}), "");
    const auto all = slabs::designSlabs(f.m, false);
    ASSERT_TRUE(all[0].ok()) << all[0].failures.front();
    const auto take = concrete::takeoff(f.m, {}, {}, all);
    EXPECT_NEAR(take.slabVolume, 47 * 0.18, 1e-6);
    // A relação de aço tem as mesmas barras do cálculo, com a faixa de cada uma em planta.
    double mass = 0;
    int around = 0;
    for (const auto& p : take.pieces) {
        ASSERT_TRUE(p.placed);
        mass += p.mass() - p.lapMass();
        around += p.use == concrete::BarUse::SlabOpening;
        EXPECT_GE(p.x0, -1e-6);
        EXPECT_LE(p.x1, 8 + 1e-6);
        EXPECT_GE(p.y0, -1e-6);
        EXPECT_LE(p.y1, 8 + 1e-6);
    }
    EXPECT_NEAR(mass, all[0].steelMass, all[0].steelMass * 0.01);
    EXPECT_EQ(around, 2);
}

TEST(SlabMesh, CopiesTakeTheShapeAlong) {
    auto f = corner();
    int id = 0;
    ASSERT_EQ(f.slab(0, 0, {{0, 0}, {8, 0}, {8, 4}, {4, 4}, {4, 8}, {0, 8}}, 0.14, &id, {box(1, 1, 2, 2)}), "");
    model::Selection all;
    for (const auto& [n, _] : f.m.nodes()) all.nodes.insert(n);
    for (const auto& [e, _] : f.m.elements()) all.elements.insert(e);
    const auto copied = model::copyFragment(f.m, all);
    EXPECT_EQ(copied.floors.size(), 1u);
    const auto report = model::paste(f.m, copied, {0, 0, 3}, 2);
    EXPECT_EQ(report.slabs, 2);
    ASSERT_EQ(f.m.slabs().size(), 3u);
    for (const auto& [n, slab] : f.m.slabs()) {
        EXPECT_EQ(slab.outline, f.m.slabs().at(id).outline);
        EXPECT_EQ(slab.openings, f.m.slabs().at(id).openings);
    }
    // De novo no mesmo lugar: nada a acrescentar.
    EXPECT_EQ(model::paste(f.m, copied, {0, 0, 3}).slabs, 0);
}
}
