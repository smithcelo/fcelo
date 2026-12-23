// Vigas em serviço, diafragma rígido, alternância de sobrecarga e rigidez reaproveitada.
#include "core/combinations/Combinations.h"
#include "core/concrete/Design.h"
#include "core/materials/Presets.h"
#include "core/slabs/Slabs.h"
#include "core/solver/Expanded.h"
#include "core/solver/Solver.h"
#include "core/solver/Spatial.h"
#include "persistence/ProjectSerializer.h"

#include <gtest/gtest.h>

#include <cmath>

using namespace viga;
using concrete::Design;

namespace {
int preset(model::StructuralModel& m, const char* piece) {
    int id = 0;
    for (const auto& item : model::presetMaterials())
        if (item.name.find(piece) != std::string::npos) EXPECT_FALSE(m.putMaterial(item, &id));
    return id;
}
int rectangle(model::StructuralModel& m, double b, double h) {
    int id = 0;
    const std::string name = "S " + std::to_string(std::lround(b * 100)) + "x" + std::to_string(std::lround(h * 100));
    EXPECT_FALSE(m.putSection({0, name, 0, 0, "cm2", "cm4", "rectangle", {b, h}, "cm"}, &id));
    return id;
}
// Viga biapoiada (ou balanço) de vão L, C25, com carga distribuída.
model::StructuralModel beam(double L, double b, double h, double q, bool cantilever = false) {
    model::StructuralModel m;
    const int c25 = preset(m, "C25"), section = rectangle(m, b, h);
    EXPECT_FALSE(m.addNodeAt(0, 0, false));
    EXPECT_FALSE(m.addNodeAt(L, 0, false));
    EXPECT_FALSE(m.addElement(1, 2));
    EXPECT_FALSE(m.assign({1}, c25, section));
    EXPECT_FALSE(m.setSupport(1, cantilever ? model::kFixed : model::kPinned));
    if (!cantilever) EXPECT_FALSE(m.setSupport(2, model::kRoller));
    model::Load load{0, model::LoadType::Distributed, -q};
    load.segments = {{1, 0, L}};
    EXPECT_FALSE(m.addLoad(load, {0, 0}, {L, 0}));
    return m;
}
Design designed(const model::StructuralModel& m, const solver::Results& r, concrete::BeamDetail detail = {0, {1}, {}}) {
    concrete::ServiceLoads<solver::Results> service;
    service.quasi = &r;
    service.crack.push_back({&r, 1, "serviço"});
    return concrete::design(m, {{&r, 1.4, "x"}}, detail, service);
}
bool mentions(const std::vector<std::string>& list, const char* piece) {
    for (const auto& text : list)
        if (text.find(piece) != std::string::npos) return true;
    return false;
}

// Prédio de nx x ny vãos, pilares 20x50 num lado e 50x50 no outro (assimétrico).
model::StructuralModel building(int nx, int ny, int nz, double live = 1500) {
    model::StructuralModel m;
    const int c25 = preset(m, "C25"), thin = rectangle(m, 0.2, 0.4), thick = rectangle(m, 0.6, 0.6),
              girder = rectangle(m, 0.15, 0.5);
    const auto node = [&](int i, int j, int k) {
        const model::Point3 p{5.0 * i, 4.0 * j, 3.0 * k};
        if (const auto found = m.nodeAtPoint(p)) return *found;
        int id = 0;
        EXPECT_FALSE(m.addNode3d(p, false, &id));
        return id;
    };
    const auto bar = [&](int a, int b, int section) {
        int id = 0;
        EXPECT_FALSE(m.addElement(a, b, &id));
        EXPECT_FALSE(m.assign({id}, c25, section));
    };
    for (int k = 0; k < nz; ++k) {
        for (int j = 0; j <= ny; ++j)
            for (int i = 0; i <= nx; ++i) {
                const int low = node(i, j, k), high = node(i, j, k + 1);
                bar(low, high, j == 0 ? thick : thin);
            }
        for (int j = 0; j <= ny; ++j)
            for (int i = 0; i < nx; ++i) {
                const int a = node(i, j, k + 1), b = node(i + 1, j, k + 1);
                bar(a, b, girder);
            }
        for (int i = 0; i <= nx; ++i)
            for (int j = 0; j < ny; ++j) {
                const int a = node(i, j, k + 1), b = node(i, j + 1, k + 1);
                bar(a, b, girder);
            }
    }
    for (int j = 0; j <= ny; ++j)
        for (int i = 0; i <= nx; ++i) EXPECT_FALSE(m.setSupport(node(i, j, 0), model::kFixed3d));
    for (const auto& corners : slabs::bays(m)) {
        model::Slab slab;
        slab.corners = corners, slab.material = c25, slab.live = live;
        EXPECT_FALSE(m.putSlab(slab));
    }
    return m;
}
}

TEST(Service, CrackedSectionMatchesTheClosedForm) {
    // Retangular com armadura simples: b·x²/2 = αe·As·(d − x).
    const double b = 0.20, d = 0.45, as = 8e-4, n = 8;
    const auto s = concrete::crackedSection(b, {}, d, as, 0.04, 0, n);
    const double x = n * as / b * (std::sqrt(1 + 2 * b * d / (n * as)) - 1);
    EXPECT_NEAR(s.x, x, 1e-9);
    EXPECT_NEAR(s.inertia, b * x * x * x / 3 + n * as * (d - x) * (d - x), 1e-12);
    // Linha neutra dentro da mesa: a viga T vale como retangular de largura bf.
    const auto t = concrete::crackedSection(0.15, {0.80, 0.12}, d, as, 0.04, 0, n);
    const auto wide = concrete::crackedSection(0.80, {}, d, as, 0.04, 0, n);
    EXPECT_LT(t.x, 0.12);
    EXPECT_NEAR(t.x, wide.x, 1e-9);
    EXPECT_NEAR(t.inertia, wide.inertia, 1e-12);
    // Linha neutra na alma: equilíbrio do momento estático, conta à parte.
    const auto deep = concrete::crackedSection(0.15, {0.40, 0.05}, d, 20e-4, 0.04, 0, 15);
    ASSERT_GT(deep.x, 0.05);
    EXPECT_NEAR(0.15 * deep.x * deep.x / 2 + 0.25 * 0.05 * (deep.x - 0.025), 15 * 20e-4 * (d - deep.x), 1e-9);
    EXPECT_LT(concrete::crackedSection(b, {}, d, as, 0.04, 4e-4, n).x, s.x) << "aço comprimido alivia o concreto";
}

TEST(Service, BransonAndCrackWidthFollowTheNorm) {
    EXPECT_DOUBLE_EQ(concrete::equivalentInertia(10, 2, 5, 6), 10) << "não fissura";
    EXPECT_NEAR(concrete::equivalentInertia(10, 2, 20, 10), 0.125 * 10 + 0.875 * 2, 1e-12);
    // φ16, σs = 280 MPa, ρr = 2%, fct,m = 2,565 MPa (C25).
    const double first = 16.0 / (12.5 * 2.25) * 280 / 210000 * 3 * 280 / 2.565;
    const double second = 16.0 / (12.5 * 2.25) * 280 / 210000 * (4 / 0.02 + 45);
    EXPECT_NEAR(concrete::crackWidth(0.016, 280e6, 0.02, 2.565e6) * 1000, std::min(first, second), 1e-9);
    EXPECT_NEAR(concrete::crackWidth(0.016, 280e6, 0.10, 2.565e6) * 1000,
                16.0 / (12.5 * 2.25) * 280 / 210000 * (4 / 0.10 + 45), 1e-9);
    EXPECT_DOUBLE_EQ(concrete::crackWidth(0.016, 0, 0.02, 2.5e6), 0);
}

// A conta inteira de uma viga biapoiada, refeita passo a passo.
TEST(Service, SimpleBeamDeflectionIsReproducedByHand) {
    const double L = 5, b = 0.15, h = 0.50, q = 15e3;
    const auto m = beam(L, b, h, q);
    const auto a = solver::analyze(m, {});
    ASSERT_TRUE(a.results);
    const Design d = designed(m, *a.results);
    ASSERT_TRUE(d.errors.empty());
    ASSERT_EQ(d.spans.size(), 1u);
    const auto& s = d.spans.front();
    const double ic = b * h * h * h / 12, e = model::concreteSecantModulus(25);
    EXPECT_NEAR(s.elastic, 5 * q * std::pow(L, 4) / (384 * e * ic), 1e-7);
    EXPECT_NEAR(s.moment, q * L * L / 8, 1);
    const double mr = 1.5 * concrete::fctm(25e6) * ic / (h / 2);
    EXPECT_NEAR(s.cracking, mr, 1);
    // Aço no meio do vão, lido das barras.
    double as = 0, first = 0, as2 = 0, first2 = 0;
    for (const auto* bar : d.barsAt(L / 2)) {
        const double one = concrete::barArea(bar->diameter);
        if (bar->face == concrete::Face::Bottom) as += one, first += one * bar->height;
        if (bar->face == concrete::Face::Top) as2 += one, first2 += one * (h - bar->height);
    }
    const double depth = h - first / as, n = 210e9 / e;
    const auto two = concrete::crackedSection(b, {}, depth, as, first2 / as2, as2, n);
    const double k = std::pow(mr / s.moment, 3), ie = k * ic + (1 - k) * two.inertia;
    EXPECT_GT(ic / ie, 1.3) << "a viga está fissurada";
    EXPECT_NEAR(s.inertiaRatio, ic / ie, 1e-6);
    EXPECT_NEAR(s.creep, 1.32 / (1 + 50 * as2 / (b * depth)), 1e-9);
    EXPECT_NEAR(s.total, s.elastic * ic / ie * (1 + s.creep), 1e-9);
    EXPECT_NEAR(s.limit, L / 250, 1e-12);
    // Tensão no aço no meio do vão, com αe do serviço.
    EXPECT_NEAR(d.cracks[0].stress, n * s.moment * (depth - two.x) / two.inertia, 0.02 * d.cracks[0].stress);
    EXPECT_LE(d.cracks[0].width, 0.0003 * (1 + 1e-6));
}

TEST(Service, SlenderBeamPassesInStrengthButFailsInDeflection) {
    const auto m = beam(6, 0.20, 0.40, 14e3);
    const auto a = solver::analyze(m, {});
    const Design without = concrete::design(m, {{&*a.results, 1.4, "x"}}, {0, {1}, {}});
    EXPECT_TRUE(without.ok()) << "só a resistência aprovava";
    EXPECT_LT(a.results->spans.front().deflection, a.results->spans.front().limit) << "e a flecha elástica também";
    const Design d = designed(m, *a.results);
    EXPECT_FALSE(d.ok());
    EXPECT_TRUE(mentions(d.failures, "fissuração e fluência"));
}

TEST(Service, CamberIsLimitedToTheSpanOver350) {
    const auto m = beam(6, 0.20, 0.50, 27.5e3);
    const auto a = solver::analyze(m, {});
    concrete::BeamDetail detail{0, {1}, {}};
    const Design bare = designed(m, *a.results, detail);
    ASSERT_FALSE(bare.ok());
    detail.params.camber = 0.10;
    const Design d = designed(m, *a.results, detail);
    EXPECT_NEAR(d.spans.front().camber, 6.0 / 350, 1e-12);
    EXPECT_NEAR(d.spans.front().total, bare.spans.front().total, 1e-9);
    EXPECT_EQ(d.ok(), d.spans.front().total - 6.0 / 350 <= 6.0 / 250);
}

TEST(Service, CantileverUsesTheSectionAtTheSupport) {
    const auto m = beam(2, 0.15, 0.40, 15e3, true);
    const auto a = solver::analyze(m, {});
    const Design d = designed(m, *a.results);
    ASSERT_EQ(d.spans.size(), 1u);
    EXPECT_TRUE(d.spans.front().cantilever);
    EXPECT_NEAR(d.spans.front().moment, 30e3, 1);
    EXPECT_GT(d.spans.front().total, d.spans.front().elastic * 2);
    EXPECT_GT(d.cracks[1].width, 0) << "fissura em cima, no engaste";
    EXPECT_NEAR(d.cracks[1].x, 0, 0.05);
    EXPECT_LT(d.cracks[1].moment, 0);
}

TEST(Service, CrackLimitAddsSteelOrSaysWhyNot) {
    const auto m = beam(5, 0.20, 0.50, 32e3);
    const auto a = solver::analyze(m, {});
    concrete::BeamDetail detail{0, {1}, {}};
    detail.params.phiBottom = 0.025;  // bitola grossa: fissura larga
    detail.params.crackLimit = 0;
    const Design free = designed(m, *a.results, detail);
    EXPECT_DOUBLE_EQ(free.cracks[0].width, 0);
    detail.params.crackLimit = 0.0002;
    const Design tight = designed(m, *a.results, detail);
    if (tight.crackSteel) {
        EXPECT_LE(tight.cracks[0].width, 0.0002 * (1 + 1e-6));
        EXPECT_GT(tight.steelMass, free.steelMass);
    } else {
        EXPECT_TRUE(mentions(tight.failures, "Fissura de"));
    }
    detail.params.phiBottom = 0.0125;
    const Design fine = designed(m, *a.results, detail);
    EXPECT_TRUE(fine.crackSteel || fine.cracks[0].width <= 0.0002 * (1 + 1e-6) || !fine.failures.empty());
}

TEST(Diaphragm, FloorMovesAsARigidBodyAndEquilibriumHolds) {
    auto m = building(3, 2, 2);
    ASSERT_EQ(slabs::diaphragms(m).size(), 2u);
    ASSERT_EQ(slabs::diaphragms(m)[0].size(), 12u);
    // Força para +X num só pórtico, no topo.
    const int loaded = *m.nodeAtPoint({0, 8, 6});
    model::Load push{0, model::LoadType::PointForce, 50e3};
    push.direction = model::LoadDirection::X;
    ASSERT_FALSE(m.addLoadOnNode(push, loaded));
    solver::Options o;
    const auto loose = solver::analyze(m, o);
    o.diaphragm = true;
    const auto rigid = solver::analyze(m, o);
    ASSERT_TRUE(loose.spatial && rigid.spatial);
    const auto moved = [](const solver::Results3d& r, int node) {
        for (const auto& d : r.displacements)
            if (d.node == node) return d.value;
        return solver::Six{};
    };
    // Dois nós quaisquer do piso: a distância entre eles não muda e o giro é um só.
    const int a = *m.nodeAtPoint({0, 0, 6}), b = *m.nodeAtPoint({15, 8, 6}), c = *m.nodeAtPoint({5, 4, 6});
    const auto ua = moved(*rigid.spatial, a), ub = moved(*rigid.spatial, b), uc = moved(*rigid.spatial, c);
    EXPECT_NEAR(ua[5], ub[5], 1e-12);
    EXPECT_NEAR(ub[0] - ua[0], -ua[5] * 8, 1e-10);
    EXPECT_NEAR(ub[1] - ua[1], ua[5] * 15, 1e-10);
    EXPECT_NEAR(uc[0] - ua[0], -ua[5] * 4, 1e-10);
    EXPECT_GT(std::abs(ua[5]), 1e-7) << "pilares assimétricos: o piso gira";
    // Equilíbrio: as reações somam a força, nos dois casos.
    for (const auto* r : {&*loose.spatial, &*rigid.spatial}) {
        double fx = 0, mz = 0;
        for (const auto& q : r->reactions) {
            const auto p = m.point3d(q.node);
            fx += q.value[0], mz += q.value[5] + p.x * q.value[1] - p.y * q.value[0];
        }
        EXPECT_NEAR(fx, -50e3, 1);
        EXPECT_NEAR(mz, 8 * 50e3, 5) << "momento em torno de Z";
    }
    // O pórtico carregado se move menos: os outros ajudam.
    EXPECT_LT(moved(*rigid.spatial, loaded)[0], 0.8 * moved(*loose.spatial, loaded)[0]);
    // Cargas verticais não mudam quase nada, e a soma é a mesma.
    double down[2] = {0, 0};
    for (const auto& q : loose.spatial->reactions) down[0] += q.value[2];
    for (const auto& q : rigid.spatial->reactions) down[1] += q.value[2];
    EXPECT_NEAR(down[0], down[1], 1);
}

// Conferência com outro modelo: barras de contravento quase indeformáveis no plano do piso.
TEST(Diaphragm, MatchesVeryStiffBracingInThePlaneOfTheFloor) {
    auto m = building(1, 1, 1);
    model::Load push{0, model::LoadType::PointForce, 30e3};
    push.direction = model::LoadDirection::X;
    ASSERT_FALSE(m.addLoadOnNode(push, *m.nodeAtPoint({0, 4, 3})));
    solver::Options o;
    o.diaphragm = true;
    const auto rigid = solver::analyze(m, o);
    ASSERT_TRUE(rigid.spatial);
    auto braced = m;
    for (const auto& [id, slab] : m.slabs()) braced.removeSlab(id);
    // Mesmas cargas verticais nulas: compara só o efeito da força horizontal.
    auto bare = braced;
    int stiff = 0, thin = 0;
    ASSERT_FALSE(braced.putMaterial({0, "rígido", 1e15, "GPa", 0, 0, 0, 0.2}, &stiff));
    ASSERT_FALSE(braced.putSection({0, "fina", 1e-2, 1e-12, "cm2", "cm4", "custom", {}, "cm", 1e-12, 1e-12}, &thin));
    const int n[4] = {*m.nodeAtPoint({0, 0, 3}), *m.nodeAtPoint({5, 0, 3}), *m.nodeAtPoint({5, 4, 3}),
                      *m.nodeAtPoint({0, 4, 3})};
    int brace = 0;
    ASSERT_FALSE(braced.addElement(n[0], n[2], &brace));
    ASSERT_FALSE(braced.assign({brace}, stiff, thin));
    // As quatro vigas do contorno com área enorme fecham o plano.
    solver::SpatialSettings tied;
    tied.diaphragms = {{n[0], n[1], n[2], n[3]}};
    tied.checkStability = false;
    const auto by = solver::analyzeSpatial(bare, tied);
    ASSERT_TRUE(by.results);
    for (const auto& d : by.results->displacements)
        for (const auto& e : rigid.spatial->displacements)
            if (d.node == e.node && std::count(n, n + 4, d.node)) {
                // Com as lajes há também carga vertical, que num piso simétrico em X não o move em X.
                EXPECT_NEAR(d.value[0], e.value[0], 0.05 * std::abs(d.value[0]) + 1e-6);
            }
    // Diagonal rígida: a distância entre os cantos opostos também não muda.
    const auto truss = solver::analyzeSpatial(braced, 1.0);
    ASSERT_TRUE(truss.results);
    solver::Six ua{}, uc{};
    for (const auto& d : truss.results->displacements) {
        if (d.node == n[0]) ua = d.value;
        if (d.node == n[2]) uc = d.value;
    }
    EXPECT_NEAR((uc[0] - ua[0]) * 5 + (uc[1] - ua[1]) * 4, 0, 1e-7);
    solver::Six va{};
    for (const auto& d : by.results->displacements)
        if (d.node == n[0]) va = d.value;
    EXPECT_NEAR(va[0], ua[0], 0.05 * std::abs(ua[0])) << "dois modelos do mesmo piso";
}

TEST(Diaphragm, SecondOrderAndVibrationUseIt) {
    auto m = building(2, 1, 3);
    solver::Options o;
    o.type = solver::AnalysisType::PDelta;
    o.diaphragm = true;
    const auto r = solver::analyze(m, o);
    ASSERT_TRUE(r.spatial) << (r.errors.empty() ? "" : r.errors.front());
    const int a = *m.nodeAtPoint({0, 0, 9}), b = *m.nodeAtPoint({10, 0, 9});
    double ua = 0, ub = 1;
    for (const auto& d : r.spatial->displacements) {
        if (d.node == a) ua = d.value[0];
        if (d.node == b) ub = d.value[0];
    }
    EXPECT_NEAR(ua, ub, 1e-10);
    solver::VibrationSettings v;
    const auto free = solver::vibrate(m, v);
    v.diaphragm = true;
    const auto tied = solver::vibrate(m, v);
    ASSERT_FALSE(tied.modes.empty());
    EXPECT_NEAR(tied.totalMass, free.totalMass, 1e-6);
    EXPECT_GE(tied.modes[0].frequency, free.modes[0].frequency * (1 - 1e-9)) << "vínculo a mais só enrijece";
}

TEST(Combinations, SharedStiffnessGivesTheSameNumbers) {
    auto m = building(2, 1, 2);
    model::Load wind{0, model::LoadType::PointForce, 8e3};
    wind.direction = model::LoadDirection::Depth;
    wind.action = model::Action::WindYPlus;
    ASSERT_FALSE(m.addLoadOnNode(wind, *m.nodeAtPoint({0, 0, 6})));
    solver::Options o;
    o.selfWeight = true;
    o.diaphragm = true;
    o.combinations.enabled = true;
    const auto all = solver::analyzeCombinations(m, o);
    ASSERT_TRUE(all.failures.empty());
    // Cada combinação refeita sozinha, sem reaproveitar nada.
    const auto expanded = solver::expand(m, o);
    for (std::size_t i = 0; i < all.list.size(); ++i) {
        auto own = expanded;
        own.model.scaleLoads(all.list[i].factors);
        const auto one = solver::solveExpanded(own, o);
        ASSERT_TRUE(one.spatial && all.analyses[i].spatial);
        for (std::size_t k = 0; k < one.spatial->members.size(); ++k)
            for (std::size_t e = 0; e < 6; ++e)
                EXPECT_NEAR(one.spatial->members[k].effort[e].max, all.analyses[i].spatial->members[k].effort[e].max, 1e-3);
    }
}

TEST(Combinations, AlternatingLiveLoadRaisesTheSpanMoment) {
    // Viga contínua de três vãos iguais, só acidental: o vão do meio e os extremos.
    model::StructuralModel m;
    const int c25 = preset(m, "C25"), section = rectangle(m, 0.2, 0.5);
    const double L = 6, q = 10e3;
    for (int i = 0; i <= 3; ++i) ASSERT_FALSE(m.addNodeAt(L * i, 0, false));
    for (int i = 1; i <= 3; ++i) {
        ASSERT_FALSE(m.addElement(i, i + 1));
        ASSERT_FALSE(m.assign({i}, c25, section));
    }
    ASSERT_FALSE(m.setSupport(1, model::kPinned));
    for (int i = 2; i <= 4; ++i) ASSERT_FALSE(m.setSupport(i, model::kRoller));
    for (int i = 0; i < 3; ++i) {
        model::Load load{0, model::LoadType::Distributed, -q};
        load.action = model::Action::Live;
        ASSERT_FALSE(m.addLoad(load, {L * i, 0}, {L * (i + 1), 0}));
    }
    solver::Options o;
    o.combinations.enabled = true;
    const auto plain = solver::analyzeCombinations(m, o);
    o.combinations.alternate = true;
    const auto all = solver::analyzeCombinations(m, o);
    ASSERT_EQ(all.patterns.size(), 4u);  // dois alternados e três de vizinhos, um deles repetido
    const auto high = [](const solver::Combined& c, int bar) {
        return c.envelope.bars[static_cast<std::size_t>(bar)].max[static_cast<std::size_t>(solver::Effort::MomentZ)].value;
    };
    const auto low = [](const solver::Combined& c, int bar) {
        return c.envelope.bars[static_cast<std::size_t>(bar)].min[static_cast<std::size_t>(solver::Effort::MomentZ)].value;
    };
    const double w = 1.4 * q * L * L;
    // Tabelas de vigas contínuas de três vãos: 0,080 e 0,101 no extremo; 0,025 e 0,075
    // no meio; −0,100 e −0,117 sobre o apoio.
    EXPECT_NEAR(high(plain, 0), 0.080 * w, 0.001 * w);
    EXPECT_NEAR(high(all, 0), 0.101 * w, 0.001 * w);
    EXPECT_NEAR(high(plain, 1), 0.025 * w, 0.001 * w);
    EXPECT_NEAR(high(all, 1), 0.075 * w, 0.001 * w);
    EXPECT_NEAR(low(plain, 1), -0.100 * w, 0.001 * w);
    EXPECT_NEAR(low(all, 1), -0.117 * w, 0.001 * w);
}

TEST(Combinations, SlabPatternsAndTheReminderOfTheNorm) {
    auto m = building(3, 1, 2, 1500);
    EXPECT_TRUE(solver::needAlternation(m, true).empty());
    solver::Options o;
    o.selfWeight = true;
    o.combinations.enabled = true;
    auto heavy = m;
    for (auto [id, slab] : m.slabs()) {
        slab.live = 6000;
        ASSERT_FALSE(heavy.putSlab(slab));
    }
    EXPECT_EQ(solver::needAlternation(heavy, true).size(), heavy.slabs().size());
    const auto warned = solver::analyzeCombinations(heavy, o);
    EXPECT_TRUE(mentions(warned.characteristic.spatial->notes, "14.6.6.3"));
    o.combinations.alternate = true;
    const auto all = solver::analyzeCombinations(heavy, o);
    EXPECT_FALSE(mentions(all.characteristic.spatial->notes, "14.6.6.3"));
    ASSERT_GE(all.patterns.size(), 4u);
    // Xadrez: metade das lajes de cada arranjo, e os dois juntos cobrem tudo.
    const auto &a = all.patterns[0].unloaded, &b = all.patterns[1].unloaded;
    std::set<int> both = a;
    both.insert(b.begin(), b.end());
    EXPECT_EQ(both.size(), a.size() + b.size());
    bool more = false;
    const auto base = solver::analyzeCombinations(heavy, [&] { auto x = o; x.combinations.alternate = false; return x; }());
    for (std::size_t i = 0; i < base.envelope.bars.size(); ++i) {
        const auto k = static_cast<std::size_t>(solver::Effort::MomentZ);
        EXPECT_GE(all.envelope.bars[i].max[k].value, base.envelope.bars[i].max[k].value - 1);
        more = more || all.envelope.bars[i].max[k].value > 1.05 * base.envelope.bars[i].max[k].value + 100;
    }
    EXPECT_TRUE(more);
    // As opções vão e voltam pelo arquivo; arquivos antigos ficam como eram.
    persistence::Project p;
    p.model = m;
    p.analysis = o;
    p.analysis.diaphragm = true;
    const auto back = persistence::fromJson(persistence::toJson(p));
    EXPECT_TRUE(back.analysis == p.analysis);
    const auto old = persistence::load(std::string(VIGA_TESTS_DIR) + "/integration/exemplo_3d.viga");
    EXPECT_FALSE(old.analysis.diaphragm);
    EXPECT_FALSE(old.analysis.combinations.alternate);
}
