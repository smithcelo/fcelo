// Beiral, telhado de uma água e pilares de oitão: geometria, tabela do vento, vento por baixo do beiral e paredes por pilar.
#include "core/actions/ShedWind.h"
#include "core/building/TrussRoof.h"
#include "core/combinations/Combinations.h"
#include "core/joints/JointDesign.h"
#include "core/solver/Solver.h"
#include "core/steel/Fabrication.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

using namespace viga;
using building::TrussRoofPlan;
using model::Action;
using model::LoadDirection;
using Shape = TrussRoofPlan::Shape;
using Under = TrussRoofPlan::Under;

namespace {
struct Built {
    model::StructuralModel m;
    building::TrussRoofBars bars;
    explicit Built(const TrussRoofPlan& p) { EXPECT_EQ(building::buildTrussRoof(m, p, &bars), ""); }
};
actions::WindSettings blowing(double below, double inside = 0, bool peaks = true) {
    actions::WindSettings w;
    w.shed.on = true, w.shed.below = below, w.shed.peaks = peaks;
    w.shed.openings = actions::ShedSettings::Openings::Given, w.shed.given = {inside, inside};
    return w;
}
const actions::ShedCase& caseOf(const actions::ShedWind& w, std::size_t direction) {
    for (const auto& c : w.cases)
        if (c.direction == direction) return c;
    throw std::runtime_error("sentido");
}
Action actionOf(std::size_t direction, std::size_t variant) { return static_cast<Action>(static_cast<std::size_t>(Action::WindXPlus) + direction + 4 * variant); }
// Soma das cargas de uma ação, só nas barras pedidas; sem lista, em tudo, com as dos nós.
double sum(const model::StructuralModel& m, Action action, LoadDirection direction, const std::vector<int>* only = nullptr) {
    double out = 0;
    for (const auto& [id, l] : m.loads()) {
        if (l.action != action || l.direction != direction) continue;
        if (l.type == model::LoadType::PointForce) out += only ? 0 : l.value;
        else
            for (const auto& s : l.segments)
                if (!only || std::count(only->begin(), only->end(), s.element)) out += l.value * (s.b - s.a);
    }
    return out;
}
}

// Um exercício publicado de cobertura com uma água interpola em 11,3° e chega a −0,974 e −0,5; as linhas são as da tabela.
TEST(Monoslope, CoefficientsFollowTheTable) {
    using actions::monoslopeCoefficients;
    const auto published = monoslopeCoefficients(10, 20, 6, 11.3, true);
    EXPECT_NEAR(published.windward, -0.974, 1e-9);
    EXPECT_NEAR(published.leeward, -0.5, 1e-9);
    EXPECT_NEAR(published.part1, -1.0, 1e-9);
    EXPECT_NEAR(published.strip, 1.5, 1e-9) << "0,15 b, como no exercício";
    const auto high = monoslopeCoefficients(10, 20, 6, 20, true), low = monoslopeCoefficients(10, 20, 6, 20, false);
    EXPECT_NEAR(high.windward, -0.8, 1e-12);
    EXPECT_NEAR(high.leeward, -0.5, 1e-12);
    EXPECT_NEAR(high.skewWindward, -1.0, 1e-12);
    EXPECT_NEAR(high.skewLeeward, -0.6, 1e-12);
    EXPECT_NEAR(low.windward, -1.0, 1e-12) << "de frente para a parede baixa, quem suga mais é a metade baixa";
    EXPECT_NEAR(low.leeward, -0.2, 1e-12);
    EXPECT_NEAR(low.skewWindward, -1.0, 1e-12);
    EXPECT_NEAR(low.skewLeeward, -0.5, 1e-12);
    EXPECT_NEAR(high.length1, 5, 1e-12) << "b/2";
    EXPECT_NEAR(high.length2, 5, 1e-12) << "até o meio do comprimento";
    EXPECT_NEAR(high.part3, -0.2, 1e-12) << "comprimento de 2 vezes o vão";
    EXPECT_NEAR(monoslopeCoefficients(10, 20, 6, 2, true).windward, -1.0, 1e-12) << "abaixo de 5°, a primeira linha";
    // Contínuo na inclinação, e o vento a 45° nunca suga menos que o de frente do mesmo lado.
    for (bool side : {true, false})
        for (double at = 2; at < 30; at += 0.25) {
            const auto a = monoslopeCoefficients(10, 20, 5, at, side), b = monoslopeCoefficients(10, 20, 5, at + 0.25, side);
            EXPECT_LT(std::abs(a.windward - b.windward) + std::abs(a.leeward - b.leeward) + std::abs(a.skewLeeward - b.skewLeeward), 0.05) << at;
            EXPECT_LE(a.skewWindward, a.windward + 1e-12) << at;
            EXPECT_LE(a.skewLeeward, a.leeward + 1e-12) << at;
        }
}

TEST(Monoslope, WindByHand) {
    TrussRoofPlan p;
    p.shape = Shape::Single, p.under = Under::Concrete;  // vão 12, comprimento 15, sobe para +X: 4,60 e 5,80 m
    const Built b(p);
    const auto g = actions::shedOf(b.m);
    ASSERT_TRUE(g) << g.reason;
    EXPECT_TRUE(g.single && g.rising && !g.ridgeAlongX);
    EXPECT_NEAR(g.slope(), 0.10, 1e-9);
    EXPECT_NEAR(g.eaves, 4.6, 1e-9);
    EXPECT_NEAR(g.height(), 5.8, 1e-9);
    EXPECT_NEAR(g.roofAt(3), 4.9, 1e-9);
    const auto wind = actions::computeShedWind(b.m, blowing(0, 0.2));
    ASSERT_TRUE(wind.errors.empty()) << wind.errors.front();
    EXPECT_EQ(wind.roofBars, "terças");
    auto m = b.m;
    actions::applyShedWind(m, wind);
    for (const std::size_t d : {0u, 1u}) {
        const auto& c = caseOf(wind, d);
        ASSERT_EQ(c.internal.size(), 2u);
        EXPECT_TRUE(c.skew[0] && !c.skew[1]);
        const auto table = actions::monoslopeCoefficients(12, 15, 5.8, g.degrees(), d == 1);  // −X bate na parede alta
        for (std::size_t v : {0u, 1u}) {
            const double windward = v ? table.windward : table.skewWindward, leeward = v ? table.leeward : table.skewLeeward;
            const double up = ((0.2 - windward) + (0.2 - leeward)) * c.roofPressure * 6 * 15;  // em planta: o seno sai na horizontal
            EXPECT_NEAR(sum(m, actionOf(d, v), LoadDirection::Y), up, 1e-3 * up) << d << v;
            EXPECT_NEAR(c.total[v][2], up, 1e-3 * up);
            // Paredes de alturas diferentes, e o telhado empurra para a borda baixa.
            const double sign = d == 0 ? 1 : -1, low = (d == 0 ? c.walls.front : c.walls.back) - 0.2, high = (d == 0 ? c.walls.back : c.walls.front) - 0.2;
            const double side = (low * 4.6 - high * 5.8) * 15 * c.wallPressure - up * 0.10;
            EXPECT_NEAR(sum(m, actionOf(d, v), LoadDirection::X), side, 0.002 * std::abs(up)) << d << v << " " << sign;
        }
    }
    EXPECT_NEAR(caseOf(wind, 2).total[0][2], caseOf(wind, 3).total[0][2], 1);
    // Paralelo às terças: −1,0 até b/2 = 6 m, −0,5 até o meio e a terceira parte no resto.
    const auto& along = caseOf(wind, 2);
    EXPECT_NEAR(along.total[0][2], ((1.0 + 0.2) * 6 + (0.5 + 0.2) * 1.5 + (0.2 - along.roof.part3) * 7.5) * 12 * along.roofPressure, 1);
    EXPECT_NEAR(along.roof.part3, -0.5 + 0.3 * 0.25, 1e-9) << "15/12: um quarto do caminho até −0,2";
}

TEST(Monoslope, ErrorsAndOtherSide) {
    TrussRoofPlan p;
    p.shape = Shape::Single, p.under = Under::Concrete;
    Built steep([&] { auto q = p; q.slope = 0.6, q.span = 4, q.panels = 4, q.end = 0.3; return q; }());
    const auto refused = actions::computeShedWind(steep.m, blowing(0));
    ASSERT_FALSE(refused.errors.empty()) << "31°";
    EXPECT_NE(refused.errors.front().find("30°"), std::string::npos);
    Built tall([&] { auto q = p; q.level = 14, q.span = 6, q.panels = 4, q.columnB = q.columnH = 0.6; return q; }());
    const auto high = actions::computeShedWind(tall.m, blowing(0));
    ASSERT_FALSE(high.errors.empty());
    EXPECT_NE(high.errors.front().find("2 vezes"), std::string::npos);
    // Duas águas e plano continuam reconhecidos como antes.
    for (const auto shape : {Shape::Gable, Shape::Parallel, Shape::Flat}) {
        auto q = p;
        q.shape = shape;
        const auto g = actions::shedOf(Built(q).m);
        ASSERT_TRUE(g) << g.reason;
        EXPECT_FALSE(g.single);
    }
}

// Por baixo do beiral age o coeficiente da parede ao lado; dentro, a pressão interna.
TEST(Eaves, WindFromBelowByHand) {
    TrussRoofPlan p;
    p.eave = 0.8, p.verge = 0.6;
    const Built b(p);
    const auto g = actions::shedOf(b.m);
    ASSERT_TRUE(g) << g.reason;
    EXPECT_NEAR(g.span(), 12, 1e-9);
    EXPECT_NEAR(g.length(), 15, 1e-9);
    EXPECT_NEAR(g.roofC1 - g.roofC0, 13.6, 1e-9);
    EXPECT_NEAR(g.roofU1 - g.roofU0, 16.2, 1e-9);
    EXPECT_NEAR(g.eaves, 4.6, 1e-9) << "na linha dos pilares, não na ponta";
    const auto wind = actions::computeShedWind(b.m, blowing(4, 0, false));
    ASSERT_TRUE(wind.errors.empty()) << wind.errors.front();
    auto m = b.m;
    actions::applyShedWind(m, wind);
    const auto& c = caseOf(wind, 0);
    const double q = c.roofPressure, half = 6.8;
    // Cada água: o de fora na área toda; por baixo, a parede do beiral de lado e as dos oitões nas pontas.
    double lift = -(c.roof.windward + c.roof.leeward) * half * 16.2;
    lift += (c.walls.front + c.walls.back) * 0.8 * 15;                          // beirais dos pilares, entre os oitões
    const double first = std::min(c.walls.length1, 12.0), second = std::min(c.walls.length2, 12 - first), rest = 12 - first - second;
    lift += 2 * 0.6 * (c.walls.side1 * first + c.walls.side2 * second + c.walls.side3 * rest);  // beirais dos oitões, sobre o vão
    lift += 2 * 0.6 * 0.8 * (std::max(c.walls.front, c.walls.side1) + std::max(c.walls.back, c.walls.side3));  // cantos: o pior dos dois
    EXPECT_NEAR(sum(m, Action::WindXPlus, LoadDirection::Y), lift * q, 0.002 * lift * q);
    EXPECT_NEAR(c.total[0][2], lift * q, 0.002 * lift * q);
    // A terça da ponta, a barlavento, no meio do prédio: metade do beiral com a pressão da parede.
    for (int id : b.bars.purlins) {
        const auto at = m.point3d(m.elements().at(id).start), to = m.point3d(m.elements().at(id).end);
        if (std::abs(at.x + 0.8) > 1e-6 || std::min(at.y, to.y) < 5 - 1e-6 || std::max(at.y, to.y) > 10 + 1e-6) continue;
        const std::vector<int> one{id};
        EXPECT_NEAR(sum(m, Action::WindXPlus, LoadDirection::Y, &one), (c.walls.front - c.roof.windward) * q * 0.4 * 5, 1);
    }
    // O prédio é simétrico: os dois sentidos dão o mesmo, com os trechos contados de cada entrada.
    for (std::size_t d : {0u, 2u}) EXPECT_NEAR(caseOf(wind, d).total[0][2], caseOf(wind, d + 1).total[0][2], 1) << d;
    // Sem beiral, a mesma conta de antes: só a pressão interna.
    TrussRoofPlan bare;
    const auto plain = actions::computeShedWind(Built(bare).m, blowing(4, 0, false));
    EXPECT_NEAR(caseOf(plain, 0).total[0][2], -(c.roof.windward + c.roof.leeward) * q * 6 * 15, 1);
}

// O pico das bordas fica na terça: o que volta para equilibrar entra só onde ela pousa numa tesoura, nunca no meio do vão dela.
TEST(Eaves, PeakSuctionStaysInTheCutPurlin) {
    for (const double verge : {0.0, 0.6}) {
        TrussRoofPlan p;
        p.verge = verge;
        const Built b(p);
        std::set<int> chords;
        for (int id : b.bars.top) chords.insert({b.m.elements().at(id).start, b.m.elements().at(id).end});
        const auto with = actions::computeShedWind(b.m, blowing(4)), without = actions::computeShedWind(b.m, blowing(4, 0, false));
        ASSERT_TRUE(with.errors.empty());
        int balance = 0;
        double force = 0, moment = 0;
        for (const auto* w : {&with, &without}) {
            const double sign = w == &with ? 1 : -1;
            for (const auto& l : w->loads) {
                if (l.action != Action::WindXPlus || l.direction != LoadDirection::Y) continue;
                if (l.origin == model::LoadOrigin::WindBalance) {
                    ++balance;
                    EXPECT_TRUE(chords.count(l.node)) << "nó " << l.node;
                }
                if (l.node) force += sign * l.value, moment += sign * l.value * b.m.point3d(l.node).y;
                for (const auto& s : l.segments) force += sign * l.value * (s.b - s.a), moment += sign * l.value * (s.b - s.a) * b.m.pointOn3d(s.element, (s.a + s.b) / 2).y;
            }
        }
        EXPECT_GT(balance, 10);
        EXPECT_NEAR(force, 0, 5) << "o total nas tesouras não muda";
        EXPECT_NEAR(moment, 0, 60);
        // Na terça do meio do primeiro vão, a flexão com o pico é bem maior que sem ele.
        const auto bend = [&](const actions::ShedWind& w) {
            auto m = b.m;
            actions::applyShedWind(m, w);
            solver::Options options;
            options.combinations.enabled = true;
            double most = 0;
            const auto all = solver::analyzeCombinations(m, options);
            for (const auto& a : all.analyses) {
                if (!a.spatial) continue;
                for (const auto& piece : a.spatial->pieces) {
                    if (!std::count(b.bars.purlins.begin(), b.bars.purlins.end(), piece.element)) continue;
                    const auto at = m.point3d(m.elements().at(piece.element).start);
                    if (std::abs(at.x - 1.5) > 1e-6 || at.y > 5 - 1e-6) continue;
                    for (double s : {piece.s0, (piece.s0 + piece.s1) / 2, piece.s1}) most = std::max(most, std::hypot(piece.at(solver::Effort::MomentY, s), piece.at(solver::Effort::MomentZ, s)));
                }
            }
            return most;
        };
        EXPECT_GT(bend(with), 1.2 * bend(without)) << verge;
    }
}

TEST(GablePosts, EachTakesItsStripOfTheWall) {
    EXPECT_EQ(building::usualGablePosts(6), 0);
    EXPECT_EQ(building::usualGablePosts(12), 1);
    EXPECT_EQ(building::usualGablePosts(20), 3);
    TrussRoofPlan p;
    p.under = Under::Concrete, p.gablePosts = 3;
    EXPECT_EQ(p.gableNodes(), (std::vector<int>{2, 4, 6}));
    const Built b(p);
    ASSERT_EQ(b.bars.gables.size(), 6u);
    ASSERT_EQ(b.bars.columns.size(), 8u);
    EXPECT_EQ(b.m.supports().size(), 14u);
    const auto wind = actions::computeShedWind(b.m, blowing(0));
    ASSERT_TRUE(wind.errors.empty()) << wind.errors.front();
    auto m = b.m;
    actions::applyShedWind(m, wind);
    const auto& c = caseOf(wind, 2);  // +Y: bate no oitão de y = 0
    const double q = c.walls.front * c.wallPressure;
    for (int id : b.bars.gables) {
        const auto at = m.point3d(m.elements().at(id).start);
        const std::vector<int> one{id};
        EXPECT_NEAR(std::abs(sum(m, Action::WindYPlus, LoadDirection::Depth, &one)), (at.y < 1 ? q : -c.walls.back * c.wallPressure) * 3 * 4, 1) << "faixa de 3 m, 4 m de altura";
    }
    for (int id : b.bars.columns) {
        const auto at = m.point3d(m.elements().at(id).start);
        const std::vector<int> one{id};
        if (at.y < 1e-6) {
            EXPECT_NEAR(sum(m, Action::WindYPlus, LoadDirection::Depth, &one), q * 1.5 * 4, 1) << "o canto fica com meia faixa";
        }
    }
    // O total da parede é o mesmo, com e sem eles.
    p.gablePosts = 0;
    const auto bare = actions::computeShedWind(Built(p).m, blowing(0));
    EXPECT_NEAR(caseOf(bare, 2).total[0][1], c.total[0][1], 5);
    // Apoiam a tesoura da ponta e descarregam o pilar do canto.
    const auto r = solver::analyze(m, {});
    ASSERT_TRUE(r.spatial) << (r.errors.empty() ? "" : r.errors.front());
    EXPECT_GT(joints::proposeJoints(b.m).size(), 0u);
    const auto list = joints::proposeJoints(b.m);
    EXPECT_EQ(std::count_if(list.begin(), list.end(), [](const auto& j) { return j.kind == model::JointKind::Seat; }), 14) << "chapa com chumbadores em cada pilar";
}

TEST(RoofShapes, GeometryLoadsJointsAndShop) {
    for (const auto shape : {Shape::Gable, Shape::Parallel, Shape::Flat, Shape::Single})
        for (const auto web : {TrussRoofPlan::Web::Pratt, TrussRoofPlan::Web::Howe}) {
            TrussRoofPlan p;
            p.shape = shape, p.web = web, p.under = Under::Concrete, p.eave = 0.8, p.verge = 0.6, p.gablePosts = 1, p.end = 0.8;
            const Built b(p);
            EXPECT_EQ(b.bars.top.size(), 4u * 10);
            EXPECT_EQ(b.bars.struts.size(), 4u * 2);
            EXPECT_EQ(b.bars.gables.size(), 2u);
            const double area = 13.6 * 16.2;
            EXPECT_NEAR(p.covered(), area, 1e-9);
            EXPECT_NEAR(sum(b.m, Action::Permanent, LoadDirection::Y), -150 * area, 1e-3);
            EXPECT_NEAR(sum(b.m, Action::Live, LoadDirection::Y), -250 * area, 1e-3);
            const auto r = solver::analyze(b.m, {});
            ASSERT_TRUE(r.spatial) << (r.errors.empty() ? "" : r.errors.front());
            const joints::Ends none(b.m, std::vector<concrete::LoadCase<solver::Results>>{});
            std::map<model::JointKind, int> kinds;
            auto m = b.m;
            for (auto j : joints::proposeJoints(b.m)) {
                ++kinds[j.kind];
                const auto d = joints::designJoint(b.m, j, none);
                EXPECT_TRUE(d.errors.empty()) << joints::kindName(j.kind) << ": " << (d.errors.empty() ? "" : d.errors.front());
                EXPECT_FALSE(m.putJoint(j));
            }
            EXPECT_EQ(kinds[model::JointKind::Truss], 4 * (2 * 9 + 2)) << "os nós da tesoura e as duas pontas do beiral";
            EXPECT_EQ(kinds[model::JointKind::Purlin], 4 * 11);
            EXPECT_EQ(kinds[model::JointKind::Seat], 10);
            // A fábrica recebe a tesoura com o beiral e as escoras.
            const auto shop = metal::shopOf(m, 6, {});
            ASSERT_FALSE(shop.trusses.empty());
            int trusses = 0;
            for (const auto& t : shop.trusses) {
                trusses += t.count;
                EXPECT_NEAR(t.span, 13.6, 0.002);
            }
            EXPECT_EQ(trusses, 4);
        }
}

TEST(RoofShapes, WrongMeasuresAreRefused) {
    const auto said = [](auto change, const char* word) {
        TrussRoofPlan p;
        change(p);
        const auto list = building::trussRoofProblems(p);
        ASSERT_FALSE(list.empty()) << word;
        EXPECT_NE(list.front().find(word), std::string::npos) << list.front();
    };
    said([](auto& p) { p.eave = 0.1; }, "0,20 e 2 m");
    said([](auto& p) { p.eave = 3; }, "0,20 e 2 m");
    said([](auto& p) { p.eave = 2, p.end = 0.5; }, "escora do beiral");
    said([](auto& p) { p.verge = 1.6; }, "balanço das terças");
    said([](auto& p) { p.under = Under::Concrete, p.gablePosts = 4; }, "oitão demais");
    TrussRoofPlan p;
    p.shape = Shape::Single, p.eave = 0.8, p.verge = 0.6, p.under = Under::Concrete, p.gablePosts = 1;
    EXPECT_TRUE(building::trussRoofProblems(p).empty());
    // A prévia mostra o que é montado: 24 barras e 9 montantes da tesoura, mais 2 pontas, 2 escoras e 3 pilares.
    EXPECT_EQ(building::trussRoofSketch(p).truss.size(), 8u * 3 + 9 + 4 + 3);
}
