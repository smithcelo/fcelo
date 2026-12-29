#include "core/concrete/Formulas.h"
#include "core/concrete/Takeoff.h"
#include "core/drawing/Sheets.h"
#include "core/model/Fragment.h"
#include "core/solver/Solver.h"
#include "core/solver/Spatial.h"
#include "core/stairs/StairDesign.h"
#include "persistence/ProjectSerializer.h"

#include <gtest/gtest.h>

#include <cmath>

// Escadas e elevadores: contas à mão, elementos finitos de placa independentes (programa à
// parte, em Python) e as duas escadas de um projeto público da Prefeitura de São Paulo (creche
// padrão CEI 10 salas, 2019), com as medidas e o aço lidos das pranchas.
namespace {
using namespace viga;
using model::NodeId;
using model::Stair;
using model::StairShape;
using model::StructuralModel;

int concreteIn(StructuralModel& m) {
    int id = 0;
    EXPECT_FALSE(m.putMaterial({0, "C30", 26.8384e9, "GPa", 2.9e6, 30e6, 25e3, 0.2}, &id));
    return id;
}
NodeId node(StructuralModel& m, double x, double y, double z) {
    if (const auto found = m.nodeAtPoint({x, y, z})) return *found;
    NodeId id = 0;
    const auto refused = m.addNode3d({x, y, z}, true, &id);
    EXPECT_FALSE(refused) << *refused;
    return id;
}
int bar(StructuralModel& m, model::Point3 a, model::Point3 b) {
    int id = 0;
    const auto refused = m.addElement(node(m, a.x, a.y, a.z), node(m, b.x, b.y, b.z), &id);
    EXPECT_FALSE(refused) << *refused;
    return id;
}
int put(StructuralModel& m, Stair s) {
    int id = 0;
    const auto refused = m.putStair(s, &id);
    EXPECT_FALSE(refused) << *refused;
    return id;
}
double poured(const StructuralModel& m, model::Action action) {
    double out = 0;
    for (const auto& [id, l] : m.loads()) {
        if (l.action != action) continue;
        if (l.type == model::LoadType::PointForce) out -= l.value;
        else for (const auto& s : l.segments) out -= l.value * (s.b - s.a);
    }
    return out;
}

// Escada 1: o 2º lance vai do patamar à viga; h = 22 cm. Escada 2: é o 1º; h = 15 cm.
struct School {
    StructuralModel m;
    Stair s;
    School(bool first, double shift = 0) {
        s.shape = StairShape::LShape, s.rise = 3.40, s.risers1 = 9, s.risers2 = 10, s.tread = 0.28;
        s.width1 = first ? 2.95 : 1.27, s.width2 = first ? 3.01 : 1.33;
        s.carrier = first ? 2 : 1, s.thickness = first ? 0.22 : 0.15;
        s.finishes = 1000, s.live = 3000, s.material = concreteIn(m);
        const double fold = 8 * 0.28, far = fold + s.width2, zl = 3.40 * 9 / 19, top = s.width1 + 9 * 0.28;
        s.node = node(m, 0, 0, 0);
        bar(m, {0, 0, 0}, {0, s.width1, 0});
        if (first) bar(m, {fold, 0, zl}, {far, 0, zl});
        else bar(m, {far + shift, 0, zl}, {far + shift, s.width1, zl});
        bar(m, {fold, top, 3.40}, {far, top, 3.40});
        s.id = put(m, s);
    }
    stairs::StairDesign design() const { return stairs::designStair(m, m.stairs().at(s.id), true); }
};

// Reta de um lance: 16 espelhos de 18 cm, pisos de 28 cm, vão de 4,20 m em planta.
struct Straight {
    StructuralModel m;
    Stair s;
    explicit Straight(int direction = 0) {
        s.rise = 2.88, s.risers1 = 16, s.tread = 0.28, s.width1 = 1.2, s.thickness = 0.16, s.live = 2500, s.direction = direction;
        s.material = concreteIn(m), s.node = node(m, 0, 0, 0);
        const double c[4] = {1, 0, -1, 0}, k[4] = {0, 1, 0, -1};
        const double dx = c[direction], dy = k[direction];
        bar(m, {0, 0, 0}, {-dy * 1.2, dx * 1.2, 0});
        bar(m, {dx * 4.2, dy * 4.2, 2.88}, {dx * 4.2 - dy * 1.2, dy * 4.2 + dx * 1.2, 2.88});
        s.id = put(m, s);
    }
    stairs::StairDesign design() const { return stairs::designStair(m, m.stairs().at(s.id), true); }
};

TEST(Stairs, StraightFlightMatchesHandCalculation) {
    const Straight t;
    const auto d = t.design();
    ASSERT_TRUE(d.errors.empty()) << d.errors.front();
    const double cosine = 0.28 / std::hypot(0.18, 0.28);
    const double dead = 25e3 * (0.16 / cosine + 0.09) + 1000, live = 2500, l = 4.2;
    const auto& r = d.strips.at(0);
    EXPECT_NEAR(r.span, l, 1e-9);
    EXPECT_NEAR(r.reactions.first.dead, dead * l / 2, 1e-6 * dead);
    EXPECT_NEAR(r.reactions.second.live, live * l / 2, 1e-6 * live);
    EXPECT_NEAR(r.dead, dead * l * l / 8, 1e-3 * dead);
    EXPECT_NEAR(r.md, 1.4 * (dead + live) * l * l / 8, 1e-3 * dead);
    EXPECT_NEAR(r.vd, 1.4 * (dead + live) * l / 2, 1e-3 * dead);
    // 5 q l^4 / 384 EI, com a barra inclinada 1/cos mais longa que a planta.
    const double q = dead + 0.4 * live, ei = 26.8384e9 * std::pow(0.16, 3) / 12;
    EXPECT_NEAR(r.elastic, 5 * q * std::pow(l, 4) / (384 * ei * cosine), 1e-3 * r.elastic);
    // Aço pela tabela de flexão simples: As = Md / (fyd (d - 0,4 x)).
    const double fcd = 30e6 / 1.4, x = r.d * (1 - std::sqrt(1 - 2 * r.md / (0.85 * fcd * r.d * r.d))) / 0.8;
    EXPECT_NEAR(r.required, std::max(r.md / (500e6 / 1.15 * (r.d - 0.4 * x)), 0.0015 * 0.16), 1e-6);
    EXPECT_NEAR(d.volume, 1.2 * l * (0.16 / cosine + 0.09), 1e-9);
    EXPECT_TRUE(d.ok());
}

TEST(Stairs, EveryDirectionAndTurnGivesTheSameResult) {
    const auto reference = Straight(0).design();
    for (int k = 1; k < 4; ++k) {
        const auto d = Straight(k).design();
        ASSERT_TRUE(d.errors.empty()) << d.errors.front();
        EXPECT_NEAR(d.strips[0].md, reference.strips[0].md, 1e-6);
        EXPECT_NEAR(d.steelMass, reference.steelMass, 1e-9);
    }
    // Em L e em U, para os dois lados, encaixadas no mesmo vão.
    for (StairShape shape : {StairShape::LShape, StairShape::UShape}) {
        std::optional<double> mass;
        for (bool left : {true, false})
            for (int side = 0; side < 4; ++side) {
                StructuralModel m;
                const int c30 = concreteIn(m);
                for (double x : {0.0, 4.4})
                    for (double y : {0.0, 4.4}) bar(m, {x, y, 0}, {x, y, 3.06});
                for (double z : {0.0, 3.06}) {
                    bar(m, {0, 0, z}, {4.4, 0, z}), bar(m, {0, 4.4, z}, {4.4, 4.4, z});
                    bar(m, {0, 0, z}, {0, 4.4, z}), bar(m, {4.4, 0, z}, {4.4, 4.4, z});
                }
                const auto bays = stairs::bays(m);
                ASSERT_EQ(bays.size(), 1u);
                Stair s;
                s.shape = shape, s.left = left, s.material = c30, s.thickness = 0.18;
                auto refused = stairs::fit(m, bays[0], side, s);
                ASSERT_FALSE(refused) << *refused;
                ASSERT_TRUE(stairs::needsLandingBeam(m, s));
                refused = stairs::addLandingBeam(m, s);
                ASSERT_FALSE(refused) << *refused;
                s.id = put(m, s);
                const auto d = stairs::designStair(m, m.stairs().at(s.id), true);
                ASSERT_TRUE(d.errors.empty()) << d.errors.front();
                if (!mass) mass = d.steelMass;
                EXPECT_NEAR(d.steelMass, *mass, 1e-9) << side << left;
                // Tudo dentro do vão.
                for (const auto& p : d.plan.panels) {
                    EXPECT_GT(std::min(p.x0, p.y0), -1e-6);
                    EXPECT_LT(std::max(p.x1, p.y1), 4.4 + 1e-6);
                }
            }
    }
}

TEST(Stairs, LoadsReachTheBeamsInFull) {
    const Straight t;
    const auto f = stairs::pour(t.m, true);
    ASSERT_TRUE(f.errors.empty());
    const auto d = t.design();
    EXPECT_NEAR(poured(f.model, model::Action::Permanent), d.volume * 25e3 + 1000 * 1.2 * 4.2, 1e-3);
    EXPECT_NEAR(poured(f.model, model::Action::Live), 2500 * 1.2 * 4.2, 1e-3);
    EXPECT_NEAR(f.stairWeight, d.volume * 25e3, 1e-3);
    EXPECT_NEAR(stairs::pour(t.m, false).stairWeight, 0, 1e-9);
    // No solo, só a viga de cima recebe.
    auto m = t.m;
    auto ground = t.s;
    ground.ground = true;
    ASSERT_FALSE(m.putStair(ground));
    const auto g = stairs::pour(m, true);
    EXPECT_NEAR(g.stairs, f.stairs / 2, 1e-3);
    EXPECT_NEAR(g.stairGround, f.stairs / 2, 1e-3);
    // Na L, a soma passa um pouco do peso (faixas a favor da segurança), nunca fica abaixo.
    for (bool first : {true, false}) {
        const School school(first);
        const auto& s = school.s;
        const auto all = stairs::pour(school.m, true);
        const double exact = school.design().volume * 25e3 +
                             4000 * (s.width1 * 8 * 0.28 + s.width2 * 9 * 0.28 + s.width1 * s.width2);
        EXPECT_GE(all.stairs, exact - 1);
        EXPECT_LE(all.stairs, 1.15 * exact);
    }
}

// Placa de Kirchhoff com elemento de 12 graus (programa à parte), 12 kN/m² nos lances e 9 no
// patamar: média do momento por metro na faixa de 1 m mais carregada (ou meia largura) e
// reações totais nas três vigas. A malha de 3 cm muda esses valores em menos de 1%.
TEST(Stairs, LShapeStaysOnTheSafeSideOfFiniteElements) {
    struct Case {
        double w2, w1, run1, run2;                     // o 1º lance é o principal
        double main, other, landing, start, arrival;   // elementos finitos
    };
    const Case cases[] = {{2.95, 3.01, 2.52, 2.24, 35.0, 19.3, 113.6, 85.9, 50.8}, {1.33, 1.27, 2.24, 2.52, 17.8, 8.1, 45.0, 26.1, 18.4},
                          {1.20, 1.20, 2.24, 2.24, 15.7, 6.6, 39.2, 23.3, 15.0},   {1.20, 1.20, 1.40, 3.08, 14.8, 10.1, 37.5, 21.3, 18.7},
                          {1.20, 1.20, 3.08, 1.40, 18.7, 7.9, 39.1, 25.4, 12.9},   {1.50, 1.20, 2.24, 2.24, 18.2, 7.4, 44.1, 25.0, 19.7},
                          {1.20, 1.80, 2.24, 2.24, 15.9, 6.7, 49.8, 35.2, 15.1},   {2.00, 2.00, 2.24, 2.24, 22.7, 9.5, 68.1, 46.6, 28.8},
                          {2.00, 1.20, 2.52, 1.96, 21.9, 9.0, 50.5, 27.5, 26.9},   {1.20, 2.40, 2.52, 1.96, 18.3, 6.1, 62.7, 49.8, 14.3},
                          {3.00, 3.00, 1.40, 1.40, 20.9, 12.0, 77.1, 65.1, 39.6}};
    for (const auto& c : cases) {
        // A mesma geometria com as cargas dadas em cada trecho, por metro quadrado de planta.
        StructuralModel m;
        Stair s;
        s.shape = StairShape::LShape, s.width1 = c.w1, s.width2 = c.w2, s.tread = 0.28, s.carrier = 1;
        s.risers1 = static_cast<int>(std::lround(c.run1 / 0.28)) + 1, s.risers2 = static_cast<int>(std::lround(c.run2 / 0.28)) + 1;
        s.rise = 0.18 * (s.risers1 + s.risers2), s.material = concreteIn(m), s.node = node(m, 0, 0, 0);
        // Sem peso próprio, o lance e o patamar têm a mesma carga: o peso faz a diferença de 3.
        const double cosine = 0.28 / std::hypot(0.18, 0.28);
        double h = 0.10, gamma = 25e3;  // γ (h/cos + 0,09 − h) = 3 kN/m²
        gamma = 3e3 / (h / cosine + 0.09 - h);
        auto material = m.materials().at(s.material);
        material.unitWeight = gamma;
        ASSERT_FALSE(m.putMaterial(material));
        s.thickness = h, s.live = 3000, s.finishes = 9e3 - 3000 - gamma * h;
        ASSERT_FALSE(m.putStair(s));
        const auto plan = stairs::layout(m, m.stairs().at(1), true, false);
        ASSERT_TRUE(plan.error.empty());
        const auto& main = plan.strips[0];
        const auto& other = plan.strips[1];
        ASSERT_NEAR(other.parts[1].load.total(), 12e3, 1e-6);
        ASSERT_NEAR(other.parts[0].load.total(), 9e3, 1e-6);
        const std::string where = std::to_string(c.w2) + " " + std::to_string(c.w1) + " " + std::to_string(c.run1);
        const double m1 = stairs::solve(main.statical(), 1, 1).most / 1000, m2 = stairs::solve(other.statical(), 1, 1).most / 1000;
        EXPECT_GE(m1, c.main) << where;
        EXPECT_GE(m2, 0.95 * c.other) << where;
        const auto [start, landing] = stairs::reactions(main);
        const auto [rest, arrival] = stairs::reactions(other);
        EXPECT_GE(landing.total() * c.w1 / 1000, 0.99 * c.landing) << where;
        EXPECT_GE(start.total() * c.w1 / 1000, c.start) << where;
        EXPECT_GE(arrival.total() * c.w2 / 1000, 0.96 * c.arrival) << where;
    }
}

TEST(Stairs, PublicSchoolStairsPassWithTheirOwnSteel) {
    for (bool first : {true, false}) {
        const School school(first);
        const auto d = school.design();
        EXPECT_TRUE(d.ok()) << d.failures.front();
        // A espessura do projeto basta, e a menor que o programa aceita fica perto dela.
        const auto least = stairs::leastThickness(school.m, school.m.stairs().at(school.s.id), true);
        ASSERT_TRUE(least);
        EXPECT_LE(*least, school.s.thickness + 1e-9);
        EXPECT_GE(*least, school.s.thickness - 0.03);
        // As cargas são as adotadas aqui (a prancha não as traz): empate com 2% de folga.
        // Aço das pranchas: φ16 c/12,5 e φ10 c/15 na escada 1; φ12,5 c/10 e φ10 c/10 na 2.
        concrete::Params p;
        p.fck = 30e6;
        const double phi[2][2] = {{0.010, 0.016}, {0.0125, 0.010}}, spacing[2][2] = {{0.15, 0.125}, {0.10, 0.10}};
        for (std::size_t i = 0; i < 2; ++i) {
            const double dia = phi[first ? 0 : 1][i], s = spacing[first ? 0 : 1][i];
            const double depth = school.s.thickness - 0.025 - 0.016 - dia / 2;
            EXPECT_GE(concrete::resistingMoment(p, 1.0, depth, concrete::barArea(dia) / s), 0.98 * d.strips[i].md) << first << i;
        }
    }
}

TEST(Stairs, BarsStayInsideTheConcreteAndCrossAtTheLanding) {
    for (bool first : {true, false}) {
        const School school(first);
        const auto d = school.design();
        int crossing = 0;
        for (const auto& b : d.bars) {
            crossing += b.use == stairs::StairBarUse::Crossing;
            if (b.path.empty()) continue;
            const auto shape = stairs::outline(d.plan, d.plan.strips[static_cast<std::size_t>(b.strip)], school.s.thickness);
            const auto height = [](const std::vector<stairs::Point2>& line, double x) {
                for (std::size_t i = 1; i < line.size(); ++i)
                    if (line[i].x > line[i - 1].x + 1e-9 && x <= line[i].x + 1e-9)
                        return line[i - 1].z + (line[i].z - line[i - 1].z) * (x - line[i - 1].x) / (line[i].x - line[i - 1].x);
                return line.back().z;
            };
            const double end = shape.bottom.back().x;
            for (std::size_t i = 1; i < b.path.size(); ++i)
                for (int k = 0; k <= 10; ++k) {
                    const double x = b.path[i - 1].x + (b.path[i].x - b.path[i - 1].x) * k / 10,
                                 z = b.path[i - 1].z + (b.path[i].z - b.path[i - 1].z) * k / 10;
                    if (x < 0 || x > end) continue;  // dentro da viga
                    EXPECT_GE(z, height(shape.bottom, x) + 0.024) << first << " x=" << x;
                    EXPECT_LE(z, height(shape.top, x) - 0.010) << first << " x=" << x;
                }
        }
        // Só o lance que chega ao patamar de baixo para cima cruza as barras.
        EXPECT_EQ(crossing, 1);
    }
}

TEST(Stairs, RefusesWhatDoesNotHold) {
    // Fina demais: não atende, e diz por quê.
    Straight t;
    t.s.thickness = 0.08;
    ASSERT_FALSE(t.m.putStair(t.s));
    auto d = t.design();
    EXPECT_FALSE(d.ok());
    ASSERT_FALSE(d.failures.empty());
    // Sem a viga do patamar no lugar: o cálculo da estrutura é recusado, com a mais próxima.
    const School off(false, 0.13);
    d = off.design();
    ASSERT_FALSE(d.errors.empty());
    EXPECT_NE(d.errors.front().find("falta viga no patamar"), std::string::npos);
    EXPECT_NE(d.errors.front().find("a 13 cm em planta"), std::string::npos) << d.errors.front();
    const auto refused = solver::analyze(off.m, {});
    ASSERT_FALSE(refused.errors.empty());
    EXPECT_NE(refused.errors.front().find("ESC1"), std::string::npos);
    // Medidas sem sentido nem entram no modelo.
    auto m = t.m;
    auto wrong = t.s;
    wrong.risers1 = 1;
    EXPECT_TRUE(m.putStair(wrong));
    wrong = t.s, wrong.shape = StairShape::UShape, wrong.risers2 = 0;
    EXPECT_TRUE(m.putStair(wrong));
    wrong = t.s, wrong.material = 999;
    EXPECT_TRUE(m.putStair(wrong));
}

// Prédio de um vão, dois pisos, com vigas nos quatro lados.
struct Tower {
    StructuralModel m;
    std::array<NodeId, 4> top{}, middle{};
    int concrete = 0;
    Tower() {
        concrete = concreteIn(m);
        model::Section section{0, "20x40", 0.08, 0.2 * 0.4 * 0.4 * 0.4 / 12};
        section.shape = "rectangle", section.dimensions = {0.2, 0.4};
        section.inertiaWeak = 0.4 * 0.2 * 0.2 * 0.2 / 12, section.torsion = 7.3e-4;
        int own = 0;
        EXPECT_FALSE(m.putSection(section, &own));
        const double at[4][2] = {{0, 0}, {3, 0}, {3, 5}, {0, 5}};
        for (int k = 0; k < 4; ++k) bar(m, {at[k][0], at[k][1], -1.5}, {at[k][0], at[k][1], 0});
        for (double z : {0.0, 3.06}) {
            for (int k = 0; k < 4; ++k) {
                if (z < 5) bar(m, {at[k][0], at[k][1], z}, {at[k][0], at[k][1], z + 3.06});
                bar(m, {at[k][0], at[k][1], z}, {at[(k + 1) % 4][0], at[(k + 1) % 4][1], z});
            }
        }
        for (int k = 0; k < 4; ++k) bar(m, {at[k][0], at[k][1], 6.12}, {at[(k + 1) % 4][0], at[(k + 1) % 4][1], 6.12});
        std::vector<int> all;
        for (const auto& [id, e] : m.elements()) all.push_back(id);
        EXPECT_FALSE(m.assign(all, concrete, own));
        for (std::size_t k = 0; k < 4; ++k) {
            model::Support fixed;
            fixed.ux = fixed.uy = fixed.rz = fixed.ud = fixed.rx = fixed.rv = true;
            EXPECT_FALSE(m.setSupport(*m.nodeAtPoint({at[k][0], at[k][1], -1.5}), fixed));
            top[k] = *m.nodeAtPoint({at[k][0], at[k][1], 6.12}), middle[k] = *m.nodeAtPoint({at[k][0], at[k][1], 3.06});
        }
    }
    Stair u() {
        Stair s;
        s.shape = StairShape::UShape, s.material = concrete, s.thickness = 0.15;
        return s;
    }
};

TEST(Stairs, WholeBuildingBalancesTheStairAndTheElevator) {
    Tower t;
    const auto vertical = [](const solver::Analysis& a) {
        double out = 0;
        for (const auto& r : a.spatial->reactions) out += r.value[2];
        return out;
    };
    solver::Options options;
    options.selfWeight = true;
    const auto before = solver::analyze(t.m, options);
    ASSERT_TRUE(before.spatial) << (before.errors.empty() ? "" : before.errors.front());
    auto stair = t.u();
    const auto bays = stairs::bays(t.m);
    ASSERT_EQ(bays.size(), 2u);
    ASSERT_FALSE(stairs::fit(t.m, bays[0], 0, stair));
    auto with = t.m;
    ASSERT_FALSE(stairs::addLandingBeam(with, stair));
    const auto bare = solver::analyze(with, options);
    put(with, stair);
    model::Elevator e;
    e.corners = t.top, e.machine = 5e3, e.suspended = 20e3, e.capacity = 6e3, e.impact = 2, e.bearing = 2;
    ASSERT_FALSE(with.putElevator(e));
    const auto after = solver::analyze(with, options);
    ASSERT_TRUE(after.spatial) << (after.errors.empty() ? "" : after.errors.front());
    const auto floors = stairs::pour(with, true);
    EXPECT_NEAR(floors.elevators, 5e3 + 2 * 26e3, 1e-6);
    // O que sobe nos apoios é o que foi lançado.
    EXPECT_NEAR(vertical(after) - vertical(bare), floors.stairs + floors.elevators, 1.0);
    EXPECT_GT(vertical(bare), vertical(before));
    // Massa das frequências: também com a escada.
    EXPECT_TRUE(solver::vibrate(with, solver::VibrationSettings{}).errors.empty());
    // As cargas da escada têm permanente e acidental separadas, para as combinações.
    EXPECT_GT(poured(floors.model, model::Action::Live), 0);
    EXPECT_NEAR(poured(floors.model, model::Action::Live), 2 * 6e3 + 3000 * (3.0 * stair.landing + 2 * stair.width1 * (5 - stair.landing)), 5.0);
}

TEST(Elevators, LoadsGoToTheChosenBeams) {
    Tower t;
    model::Elevator e;
    e.corners = t.top, e.machine = 8e3, e.suspended = 15e3, e.capacity = 6e3, e.impact = 1.5;
    for (int bearing : {0, 1, 2}) {
        auto m = t.m;
        e.bearing = bearing;
        ASSERT_FALSE(m.putElevator(e));
        const auto f = stairs::pour(m, false);
        ASSERT_TRUE(f.errors.empty());
        EXPECT_NEAR(poured(f.model, model::Action::Permanent), 8e3 + 1.5 * 15e3, 1e-6);
        EXPECT_NEAR(poured(f.model, model::Action::Live), 1.5 * 6e3, 1e-6);
        EXPECT_EQ(f.model.loads().size(), bearing ? 4u : 8u);
        for (const auto& [id, l] : f.model.loads()) {
            ASSERT_EQ(l.segments.size(), 1u);
            EXPECT_NEAR(l.segments[0].a, m.length(l.segments[0].element) / 2, 1e-9);
            const auto along = m.point3d(m.elements().at(l.segments[0].element).end).x - m.point3d(m.elements().at(l.segments[0].element).start).x;
            if (bearing == 1) EXPECT_GT(along, 1);
            if (bearing == 2) EXPECT_LT(std::abs(along), 1e-9);
        }
    }
    // Laje num piso do meio tampa o poço; no de cima, é a laje do elevador.
    model::Slab slab;
    slab.material = t.concrete, slab.corners = t.top;
    ASSERT_FALSE(t.m.putSlab(slab));
    ASSERT_FALSE(t.m.putElevator(e));
    EXPECT_TRUE(stairs::checkElevators(t.m).at(0).ok());
    slab.corners = t.middle;
    ASSERT_FALSE(t.m.putSlab(slab));
    EXPECT_FALSE(stairs::checkElevators(t.m).at(0).ok());
    // Sem uma viga em volta, a estrutura não é calculada calada.
    auto open = Tower().m;
    model::Elevator same = e;
    ASSERT_FALSE(open.putElevator(same));
    const Tower whole;  // com nome: um temporário não vive até o fim do laço
    for (const auto& [id, bar] : whole.m.elements())
        if (open.level(id) && open.point3d(bar.start).z > 6) {
            open.remove({}, {id});
            break;
        }
    const auto refused = solver::analyze(open, {});
    ASSERT_FALSE(refused.errors.empty());
    EXPECT_NE(refused.errors.front().find("EL1"), std::string::npos);
}

TEST(Stairs, FileCopyAndDeletionKeepThem) {
    Tower t;
    auto stair = t.u();
    ASSERT_FALSE(stairs::fit(t.m, stairs::bays(t.m)[0], 0, stair));
    ASSERT_FALSE(stairs::addLandingBeam(t.m, stair));
    put(t.m, stair);
    model::Elevator e;
    e.corners = t.top, e.machine = 5e3, e.capacity = 6e3, e.bearing = 1, e.height = 4;
    ASSERT_FALSE(t.m.putElevator(e));
    persistence::Project p;
    p.model = t.m;
    const auto text = persistence::toJson(p);
    EXPECT_NE(text.find("\"8.0\""), std::string::npos);
    auto back = persistence::fromJson(text);
    EXPECT_TRUE(back.model == t.m);
    back.model.removeStair(1), back.model.removeElevator(1);
    const auto without = persistence::fromJson(persistence::toJson(back));
    EXPECT_TRUE(without.model.stairs().empty());
    EXPECT_TRUE(without.model.elevators().empty());

    // Copiar o prédio leva a escada e o elevador.
    model::Selection all;
    for (const auto& [id, b] : t.m.elements()) all.elements.insert(id);
    const auto fragment = model::copyFragment(t.m, all);
    auto twin = t.m;
    const auto report = model::paste(twin, fragment, {10, 0, 0});
    EXPECT_EQ(report.stairs, 1);
    EXPECT_EQ(report.elevators, 1);
    ASSERT_EQ(twin.stairs().size(), 2u);
    const auto designs = stairs::designStairs(twin, true);
    EXPECT_NEAR(designs[0].steelMass, designs[1].steelMass, 1e-9);
    // Sem o nó, a escada não fica solta.
    t.m.remove({t.m.stairs().at(1).node}, {});
    EXPECT_TRUE(t.m.stairs().empty());
    EXPECT_TRUE(t.m.elevators().size() == 1);
    t.m.remove({t.top[0]}, {});
    EXPECT_TRUE(t.m.elevators().empty());
}

// Falha anterior a esta versão: excluir todas as lajes de um arquivo aberto e salvar trazia
// as lajes de volta.
TEST(Stairs, DeletedSlabsDoNotComeBackFromTheFile) {
    Tower t;
    model::Slab slab;
    slab.material = t.concrete, slab.corners = t.top;
    ASSERT_FALSE(t.m.putSlab(slab));
    persistence::Project p;
    p.model = t.m;
    auto opened = persistence::fromJson(persistence::toJson(p));
    ASSERT_EQ(opened.model.slabs().size(), 1u);
    opened.model.removeSlab(1);
    EXPECT_TRUE(persistence::fromJson(persistence::toJson(opened)).model.slabs().empty());
}

TEST(Stairs, QuantitiesAndSheetsAgree) {
    const School school(true);
    const auto designs = stairs::designStairs(school.m, true);
    const auto t = concrete::takeoff(school.m, {}, {}, {}, {}, designs);
    EXPECT_NEAR(t.stairVolume, designs[0].volume, 1e-12);
    EXPECT_NEAR(t.steelMass, designs[0].steelMass, 1e-9);
    EXPECT_EQ(t.pieces.size(), designs[0].bars.size());
    double sum = 0;
    for (const auto& piece : t.pieces) sum += piece.mass();
    EXPECT_NEAR(sum, t.stairSteelMass, 1e-9);
    drawing::SheetData data;
    const std::map<int, concrete::Design> beams;
    const std::map<int, concrete::ColumnDesign> columns;
    const std::vector<slabs::SlabDesign> slabs;
    const std::map<int, foundations::FootingDesign> footings;
    data.model = &school.m, data.beams = &beams, data.columns = &columns, data.slabs = &slabs, data.footings = &footings;
    data.stairs = &designs, data.pieces = &t.pieces;
    const auto sheets = drawing::reinforcementSheets(data);
    ASSERT_EQ(sheets.size(), 1u);
    EXPECT_NE(sheets[0].title.find("ESCADAS"), std::string::npos);
    // Cada posição aparece escrita, com o corte dela.
    for (const auto& piece : t.pieces) {
        const std::string wanted = "N" + std::to_string(piece.number) + " " + std::to_string(piece.quantity) + " φ";
        const std::string cut = "C=" + std::to_string(static_cast<int>(std::ceil(piece.length * 100 - 1e-6)));
        bool found = false;
        for (const auto& text : sheets[0].drawing.texts)
            found = found || (text.text.find(wanted) != std::string::npos && text.text.find(cut) != std::string::npos);
        EXPECT_TRUE(found) << wanted << cut;
    }
    // A que não atende fica fora do aço.
    auto weak = school.m;
    auto thin = school.s;
    thin.thickness = 0.10;
    ASSERT_FALSE(weak.putStair(thin));
    const auto failed = concrete::takeoff(weak, {}, {}, {}, {}, stairs::designStairs(weak, true));
    EXPECT_EQ(failed.stairsFailing.size(), 1u);
    EXPECT_TRUE(failed.pieces.empty());
}
}
