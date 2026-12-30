// 0.36.0: arranjo das barras, duas bitolas, ancoragem nos apoios, pilares que mudam de seção,
// largura dos pilares no cálculo e barras no nó. Referências calculadas à mão.
#include "core/concrete/Arrange.h"
#include "core/concrete/Column.h"
#include "core/concrete/Design.h"
#include "core/concrete/Formulas.h"
#include "core/concrete/Node.h"
#include "core/concrete/Schedule.h"
#include "core/drawing/Nodes.h"
#include "core/solver/Joints.h"
#include "core/solver/Solver.h"
#include "core/solver/Spatial.h"
#include "persistence/ProjectSerializer.h"
#include "visualization/Solids.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>

namespace {
using namespace viga;
using namespace viga::concrete;
using model::ElementId;
using model::LoadDirection;
using model::LoadType;
using model::NodeId;
using model::Point3;
using model::StructuralModel;

// ---------------------------------------------------------------- arranjo

BarSpace space(double bw, double passage = 0) { return {bw, 0.03, 0.005, 0.019, passage, 0}; }

std::vector<int> layersOf(const BarPattern& p) {
    std::vector<int> out(static_cast<std::size_t>(p.layers), 0);
    for (const auto& s : p.bars) ++out[static_cast<std::size_t>(s.layer) - 1];
    return out;
}

// Barras montadas à mão: um material e uma seção por medida.
struct Frame {
    StructuralModel m;
    int concrete = 0;
    Frame() { EXPECT_FALSE(m.putMaterial({0, "C25", 25e9, "GPa", 0, 25e6, 0, 0.2}, &concrete)); }
    int section(double b, double h) {
        model::Section s{0, std::to_string(std::lround(b * 1000)) + "x" + std::to_string(std::lround(h * 1000)), b * h, b * h * h * h / 12};
        s.shape = "rectangle", s.dimensions = {b, h};
        for (const auto& [id, old] : m.sections())
            if (old.dimensions == s.dimensions) return id;
        int id = 0;
        EXPECT_FALSE(m.putSection(s, &id));
        return id;
    }
    // Fora do plano Y = 0, para o modelo ser sempre espacial.
    NodeId node(double x, double y, double z) {
        y += 1;
        for (const auto& [id, n] : m.nodes()) {
            const auto p = m.point3d(id);
            if (std::hypot(p.x - x, p.y - y, p.z - z) < 1e-6) return id;
        }
        NodeId id = 0;
        EXPECT_FALSE(m.addNode3d(Point3{x, y, z}, false, &id));
        return id;
    }
    ElementId bar(Point3 a, Point3 b, double width, double height) {
        ElementId id = 0;
        EXPECT_FALSE(m.addElement(node(a.x, a.y, a.z), node(b.x, b.y, b.z), &id));
        EXPECT_FALSE(m.assign({id}, concrete, section(width, height)));
        return id;
    }
    void fix(double x, double y, double z) {
        EXPECT_FALSE(m.setSupport(node(x, y, z), model::kFixed3d));
    }
    void down(NodeId at, double force) {
        model::Load l{0, LoadType::PointForce, -force};
        l.direction = LoadDirection::Y;
        EXPECT_FALSE(m.addLoadOnNode(l, at));
    }
    void spread(ElementId id, double value) {
        model::Load l{0, LoadType::Distributed, -value};
        l.segments = {{id, 0, m.length(id)}};
        EXPECT_TRUE(m.insertLoad([&] { l.id = static_cast<int>(m.loads().size()) + 1; return l; }()));
    }
};
}

TEST(BarPatterns, SecondLayerStartsAtTheStirrupLegs) {
    // 20 cm: cabem quatro φ12,5 (13 cm livres; 4 × 1,25 + 3 × 2,28 = 11,84).
    const auto s = space(0.20);
    ASSERT_EQ(barsInRow(s, 0.0125), 4);
    const auto five = patternsOf(s, 0.0125, 5);
    ASSERT_EQ(five.size(), 2u);
    EXPECT_EQ(layersOf(five[0]), (std::vector<int>{3, 2}));
    EXPECT_EQ(layersOf(five[1]), (std::vector<int>{4, 1}));
    const double leg = 0.03 + 0.005 + 0.0125 / 2;
    for (const auto& slot : five[0].bars)
        if (slot.layer == 2) EXPECT_TRUE(std::abs(slot.across - leg) < 1e-9 || std::abs(slot.across - (0.20 - leg)) < 1e-9) << slot.across;
    // Sozinha na 2ª camada, a barra vai numa perna, e não no meio.
    EXPECT_NEAR(five[1].bars.back().across, leg, 1e-9);
    EXPECT_EQ(five[1].bars.back().layer, 2);
    // Com três em cima, aí sim uma fica entre as duas das pernas, no prumo de uma de baixo.
    const auto seven = patternsOf(s, 0.0125, 7);
    EXPECT_EQ(layersOf(seven.front()), (std::vector<int>{4, 3}));
    const double third = seven.front().bars.back().across;
    EXPECT_GT(third, leg + 0.0125);
    EXPECT_LT(third, 0.20 - leg - 0.0125);
    // Centro de gravidade da 3 + 2: (3 × 4,125 + 2 × 7,375) / 5 cm, com 2 cm livres entre camadas.
    EXPECT_NEAR(five[0].edge, (3 * 0.04125 + 2 * 0.07375) / 5, 1e-9);
    EXPECT_TRUE(patternsOf(s, 0.0125, 13).empty());  // passaria de três camadas
}

TEST(BarPatterns, TheVibratorPassesBetweenTheTopBars) {
    // 14 cm: 7 cm livres. Três φ10 caberiam pelo espaçamento da norma? 3 + 2 × 2,28 = 7,56: não.
    // 20 cm: quatro φ12,5 com vão igual de 2,67 cm; a agulha de 35 mm não passaria.
    const auto s = space(0.20, 0.035);
    const auto four = patternsOf(s, 0.0125, 4);
    ASSERT_FALSE(four.empty());
    if (four.front().layers == 1) {
        std::vector<double> at;
        for (const auto& slot : four.front().bars) at.push_back(slot.across);
        std::sort(at.begin(), at.end());
        double widest = 0;
        for (std::size_t i = 1; i < at.size(); ++i) widest = std::max(widest, at[i] - at[i - 1] - 0.0125);
        EXPECT_GE(widest, 0.035 - 1e-9);
    }
    // Com φ16 cabem três pelo espaçamento (gap 4,1 cm), e a agulha passa.
    EXPECT_EQ(barsInRow(s, 0.016), 3);
    // Três com agulha de 50 mm: duas se encostam (2,28 cm) e sobram 13 − 4,8 − 2,28 = 5,92 cm. De 70 mm, não.
    EXPECT_EQ(barsInRow(space(0.20, 0.05), 0.016), 3);
    EXPECT_EQ(barsInRow(space(0.20, 0.07), 0.016), 2);
    EXPECT_FALSE(patternsOf(s, 0.016, 2).front().tight);
    EXPECT_TRUE(patternsOf(space(0.12, 0.035), 0.0125, 2).front().tight);  // 2,5 cm entre as duas
}

TEST(BarPatterns, ThickBarsGoToTheCornersWhenTwoDiametersMix) {
    for (const auto& p : mixedPatterns(space(0.20), 0.016, 0.0125)) {
        int thick = 0, thin = 0;
        for (const auto& slot : p.bars) {
            (slot.diameter > 0.015 ? thick : thin) += 1;
            const bool corner = slot.layer == 1 && (slot.across < 0.045 || slot.across > 0.155);
            if (corner) EXPECT_GT(slot.diameter, 0.015);
        }
        EXPECT_GE(thick, 2);
        EXPECT_GE(thin, 1);
        // Simétrico: o momento das áreas em relação ao eixo é nulo.
        double moment = 0;
        for (const auto& slot : p.bars) moment += barArea(slot.diameter) * (slot.across - 0.10);
        if (thin % 2 == 0 || p.layers == 1) EXPECT_NEAR(moment, 0, 1e-9);
    }
}

// ---------------------------------------------------------------- vigas

TEST(EndAnchorage, FollowsTheRealWidthOfTheColumn) {
    // Referência: apoio extremo simples, V = 100 kN característico. O programa informa o que ancorar
    // (al/d · Vd / fyd) e o comprimento 0,7 lb As,anc/As,ef, com lb = φ/4 · fyd/fbd.
    Frame f;
    // Pilar de 20 cm na direção da viga (h local de um pilar aponta para X) por 20 cm.
    const ElementId a = f.bar({0, 0, 0}, {0, 0, 3}, 0.20, 0.20), b = f.bar({5, 0, 0}, {5, 0, 3}, 0.20, 0.20);
    const ElementId beam = f.bar({0, 0, 3}, {5, 0, 3}, 0.20, 0.50);
    (void)a, (void)b;
    f.fix(0, 0, 0), f.fix(5, 0, 0);
    f.spread(beam, 40e3);
    const auto analysis = solver::analyze(f.m);
    ASSERT_TRUE(analysis.spatial || analysis.results);
    BeamDetail detail{0, {beam}, {}};
    const Design d = analysis.spatial ? design(f.m, *analysis.spatial, detail) : design(f.m, *analysis.results, detail);
    ASSERT_TRUE(d.errors.empty());
    ASSERT_EQ(d.holders.size(), 2u);
    EXPECT_EQ(d.holders[0].kind, SupportKind::Column);
    EXPECT_NEAR(d.holders[0].width(), 0.20, 1e-9);
    const auto bottom = std::find_if(d.anchors.begin(), d.anchors.end(), [](const EndAnchor& e) { return !e.top; });
    ASSERT_NE(bottom, d.anchors.end());
    EXPECT_NEAR(bottom->available, 0.20 - 0.03, 1e-9);
    // V no eixo = q L / 2 = 100 kN; Vd = 140 kN.
    const double least = d.shift / d.d * 140e3 / (500e6 / 1.15);
    EXPECT_GE(bottom->steel, least * 0.99);
    const double fctd = 0.7 * 0.3 * std::pow(25.0, 2.0 / 3) * 1e6 / 1.4, lb = bottom->diameter / 4 * (500e6 / 1.15) / (2.25 * fctd);
    const double hooked = 0.7 * lb * std::min(1.0, bottom->steel / bottom->reaching), shortest = std::max(0.06, 8 * bottom->diameter);
    EXPECT_FALSE(bottom->sheltered);  // viga e pilar com a mesma largura: só o cobrimento ao lado
    EXPECT_NEAR(bottom->needed, std::max(hooked, shortest), 1e-6);
    // As barras que chegam vão até o cobrimento da face de fora, com gancho.
    for (const auto& bar : d.bars)
        if (bar.face == Face::Bottom && bar.hook0) EXPECT_NEAR(bar.x0, -(0.10 - 0.03), 1e-9);
}

TEST(EndAnchorage, NarrowColumnFailsOrGetsHairpinsAndAWideOneShelters) {
    const auto run = [](double along, double across, double load) {
        Frame f;
        f.bar({0, 0, 0}, {0, 0, 3}, across, along), f.bar({5, 0, 0}, {5, 0, 3}, across, along);
        const ElementId beam = f.bar({0, 0, 3}, {5, 0, 3}, 0.20, 0.50);
        f.fix(0, 0, 0), f.fix(5, 0, 0);
        f.spread(beam, load);
        const auto analysis = solver::analyze(f.m);
        BeamDetail detail{0, {beam}, {}};
        detail.params.phiBottom = 0.020;
        return analysis.spatial ? design(f.m, *analysis.spatial, detail) : design(f.m, *analysis.results, detail);
    };
    const auto bottom = [](const Design& d) { return *std::find_if(d.anchors.begin(), d.anchors.end(), [](const EndAnchor& e) { return !e.top; }); };
    // 14 cm: sobram 11 cm e o φ20 pede raio + 5,5 φ = 4 × 2 + 11 = 19 cm.
    const Design tight = run(0.14, 0.20, 40e3);
    const EndAnchor a = bottom(tight);
    EXPECT_NEAR(a.available, 0.11, 1e-9);
    EXPECT_GE(a.needed, 0.19 - 1e-9);
    if (a.hairpins > 0) {
        EXPECT_TRUE(a.ok);
        EXPECT_GE(a.hairpinLeg, a.available + 95 * a.hairpinDiameter - 1e-9);
        EXPECT_GT(tight.hairpinMass, 0);
    } else {
        EXPECT_FALSE(tight.ok());
    }
    // Pilar de 60 cm de largura: 20 cm de concreto de cada lado da viga abrigam o gancho.
    const Design wide = run(0.30, 0.60, 40e3);
    EXPECT_TRUE(bottom(wide).sheltered);
    EXPECT_NEAR(bottom(wide).needed, 0.19, 1e-9);
    EXPECT_TRUE(bottom(wide).ok);
}

TEST(EndAnchorage, HairpinsEnterTheScheduleWithTheirWeight) {
    Design d;
    d.length = 5, d.width = 0.2, d.height = 0.5;
    EndAnchor a;
    a.hairpins = 2, a.hairpinDiameter = 0.008, a.hairpinLeg = 0.90, a.hairpinLength = 1.93;
    d.anchors.push_back(a);
    Frame f;
    const ElementId id = f.bar({0, 0, 3}, {5, 0, 3}, 0.20, 0.50);
    ASSERT_FALSE(f.m.setDetail({0, {id}, {}}));
    const auto pieces = schedule(f.m, {{f.m.detailOf(id), d}}, {}, {}, {});
    ASSERT_EQ(pieces.size(), 1u);
    EXPECT_EQ(pieces[0].use, BarUse::Hairpin);
    EXPECT_NEAR(pieces[0].mass(), 2 * 1.93 * barMass(0.008), 1e-9);
    EXPECT_NEAR(pieces[0].straight + pieces[0].hook0 + pieces[0].hook1, 1.93, 1e-9);
}

TEST(BeamBars, NegativeBarsTakeTheCornersAndHangersOnlyTheRest) {
    Frame f;
    for (double x : {0.0, 7.0, 14.0}) f.bar({x, 0, 0}, {x, 0, 3}, 0.20, 0.30), f.fix(x, 0, 0);
    const ElementId a = f.bar({0, 0, 3}, {7, 0, 3}, 0.20, 0.50), b = f.bar({7, 0, 3}, {14, 0, 3}, 0.20, 0.50);
    f.spread(a, 25e3), f.spread(b, 25e3);
    const auto analysis = solver::analyze(f.m);
    BeamDetail detail{0, {a, b}, {}};
    const Design d = analysis.spatial ? design(f.m, *analysis.spatial, detail) : design(f.m, *analysis.results, detail);
    ASSERT_TRUE(d.ok()) << (d.failures.empty() ? "" : d.failures.front());
    // Sobre o pilar do meio os cantos têm a bitola principal; no vão, o porta-estribo.
    const auto cornerAt = [&](double x) {
        double most = 0;
        for (const auto* bar : d.barsAt(x))
            if (bar->face == Face::Top && bar->across < 0.05) most = std::max(most, bar->diameter);
        return most;
    };
    EXPECT_NEAR(cornerAt(7), d.phiTop, 1e-9);
    if (d.phiHanger > 0) {
        bool hangerSomewhere = false;
        for (const auto& bar : d.bars)
            if (bar.hanger) {
                hangerSomewhere = true;
                EXPECT_LT(bar.diameter, d.phiTop + 1e-9);
                EXPECT_FALSE(bar.x0 < 7 && bar.x1 > 7);  // não passa pelo apoio do meio
            }
        EXPECT_TRUE(hangerSomewhere);
    }
    // Em todo ponto o aço ancorado cobre o necessário.
    for (const auto& s : d.stations) {
        ASSERT_GE(s.steelTop, s.requiredTop - 1e-9) << s.x;
        ASSERT_GE(s.steelBottom, s.requiredBottom - 1e-9) << s.x;
        ASSERT_LE(s.momentRatio(), 1 + 1e-6) << s.x;
    }
    // Há sempre duas barras em cima, para segurar os estribos.
    for (const auto& s : d.stations) {
        int top = 0;
        for (const auto* bar : d.barsAt(s.x)) top += bar->face == Face::Top;
        ASSERT_GE(top, 2) << s.x;
    }
}

TEST(BeamBars, TwoDiametersOnlyWhenTheyPayAndTheUserDecides) {
    // Varre cargas: onde o programa mistura, a economia prometida existe e o arranjo segue as regras.
    int mixed = 0;
    for (double load = 14e3; load <= 46e3; load += 2e3) {
        StructuralModel m;
        m.addExampleLibrary();
        int section = 0;
        ASSERT_FALSE(m.putSection({0, "V", 0, 0, "cm2", "cm4", "rectangle", {0.2, 0.5}, "cm"}, &section));
        ASSERT_FALSE(m.addNode(0, false));
        ASSERT_FALSE(m.addNode(6, false));
        ASSERT_FALSE(m.addElement(1, 2));
        ASSERT_FALSE(m.assign({1}, 2, section));
        ASSERT_FALSE(m.setSupport(1, model::Support{true, true, false}));
        ASSERT_FALSE(m.setSupport(2, model::Support{false, true, false}));
        ASSERT_FALSE(m.addLoad(LoadType::Distributed, 0, 6, -load));
        const auto r = solver::analyze(m).results;
        ASSERT_TRUE(r);
        Params on, off;
        off.mixed = false;
        on.crackLimit = off.crackLimit = 0;
        const Design one = design(m, *r, {0, {1}, off}), two = design(m, *r, {0, {1}, on});
        EXPECT_EQ(one.phiBottom2, 0) << load;
        EXPECT_EQ(one.phiTop2, 0) << load;
        if (!(two.phiBottom2 > 0)) continue;
        ++mixed;
        const auto& all = barDiameters();
        const auto at = std::find(all.begin(), all.end(), two.phiBottom);
        ASSERT_NE(at, all.begin());
        EXPECT_NEAR(*std::prev(at), two.phiBottom2, 1e-9);  // vizinhas na tabela
        int before = 1, after = 1;
        for (const auto& bar : one.bars) if (bar.face == Face::Bottom) before = std::max(before, bar.layer);
        for (const auto& bar : two.bars) if (bar.face == Face::Bottom) after = std::max(after, bar.layer);
        const bool lighter = two.steelMass <= 0.95 * one.steelMass + 1e-6;
        EXPECT_TRUE(lighter || after < before) << load << ": " << one.steelMass << " -> " << two.steelMass;
        for (const auto& bar : two.bars)
            if (bar.face == Face::Bottom && bar.layer == 1 && (bar.across < 0.05 || bar.across > 0.15)) EXPECT_NEAR(bar.diameter, two.phiBottom, 1e-9);
        for (const auto& s : two.stations) ASSERT_GE(s.steelBottom, s.requiredBottom - 1e-9);
    }
    EXPECT_GT(mixed, 0);

    // À mão: φ16 com φ12,5.
    StructuralModel m;
    m.addExampleLibrary();
    int section = 0;
    ASSERT_FALSE(m.putSection({0, "V", 0, 0, "cm2", "cm4", "rectangle", {0.2, 0.5}, "cm"}, &section));
    ASSERT_FALSE(m.addNode(0, false));
    ASSERT_FALSE(m.addNode(6, false));
    ASSERT_FALSE(m.addElement(1, 2));
    ASSERT_FALSE(m.assign({1}, 2, section));
    ASSERT_FALSE(m.setSupport(1, model::Support{true, true, false}));
    ASSERT_FALSE(m.setSupport(2, model::Support{false, true, false}));
    ASSERT_FALSE(m.addLoad(LoadType::Distributed, 0, 6, -20e3));
    const auto r = solver::analyze(m).results;
    Params chosen;
    chosen.phiBottom = 0.0125, chosen.phiBottom2 = 0.016;
    const Design d = design(m, *r, {0, {1}, chosen});
    EXPECT_NEAR(d.phiBottom, 0.016, 1e-9);
    EXPECT_NEAR(d.phiBottom2, 0.0125, 1e-9);
}

TEST(BeamOnBeam, LevelsChangeTheHangingSteel) {
    // Viga de 40 cm apoiada no meio de uma de 60 cm: com os topos no mesmo nível sobem 40/60 da
    // reação; rebaixada 10 cm, 50/60; 25 cm, o fundo dela passa 5 cm do fundo da outra.
    const auto ratio = [](double drop) {
        Frame f;
        for (double x : {0.0, 6.0}) f.bar({x, 0, 0}, {x, 0, 3}, 0.30, 0.30), f.fix(x, 0, 0);
        f.bar({3, 4, 0}, {3, 4, 3}, 0.30, 0.30), f.fix(3, 4, 0);
        const ElementId a = f.bar({0, 0, 3}, {3, 0, 3}, 0.20, 0.60), b = f.bar({3, 0, 3}, {6, 0, 3}, 0.20, 0.60);
        const ElementId carried = f.bar({3, 0, 3}, {3, 4, 3}, 0.20, 0.40);
        f.spread(carried, 30e3);
        BeamDetail own{0, {carried}, {}};
        own.params.drop = drop;
        EXPECT_FALSE(f.m.setDetail(own));
        const auto r = solver::analyze(f.m).spatial;
        EXPECT_TRUE(r);
        const Design d = design(f.m, *r, BeamDetail{0, {a, b}, {}});
        EXPECT_EQ(d.hangings.size(), 1u);
        return d.hangings.empty() ? std::pair{0.0, 0.0} : std::pair{d.hangings[0].ratio, d.hangings[0].below};
    };
    EXPECT_NEAR(ratio(0).first, 40.0 / 60, 1e-9);
    EXPECT_NEAR(ratio(0.10).first, 50.0 / 60, 1e-9);
    EXPECT_NEAR(ratio(0.25).first, 1.0, 1e-9);
    EXPECT_NEAR(ratio(0.25).second, 0.05, 1e-9);
}

// ---------------------------------------------------------------- pilares

namespace {
// Pilar com lances dados (cota de cima, b, h) e vigas curtas nos níveis pedidos.
struct Tower : Frame {
    std::vector<ElementId> column;
    Tower(const std::vector<std::array<double, 3>>& lances, const std::vector<double>& floors, double force) {
        double z = 0;
        for (const auto& l : lances) column.push_back(bar({0, 0, z}, {0, 0, l[0]}, l[1], l[2])), z = l[0];
        fix(0, 0, 0);
        for (double level : floors) {
            bar({0, 0, level}, {4, 0, level}, 0.20, 0.50);
            fix(4, 0, level);
        }
        down(node(0, 0, z), force);
    }
    ColumnDesign run(int alignB = 0, int alignH = 0) {
        BeamDetail detail{0, column, {}, true};
        detail.alignB = alignB, detail.alignH = alignH;
        EXPECT_FALSE(m.setDetail(detail));
        const auto r = solver::analyze(m).spatial;
        EXPECT_TRUE(r);
        return designColumn(m, *r, m.details().at(m.detailOf(column.front())));
    }
};
}

TEST(SteppedColumn, BucklingUsesTheWholeStorey) {
    // 4 m entre vigas, com a seção mudando a 1,5 m do piso: nada trava o pilar ali.
    Tower t({{1.5, 0.40, 0.40}, {4.0, 0.20, 0.40}}, {4.0}, 400e3);
    const auto d = t.run();
    ASSERT_TRUE(d.errors.empty()) << d.errors.front();
    ASSERT_EQ(d.lances.size(), 2u);
    for (const auto& l : d.lances) EXPECT_NEAR(l.le, 4.0, 1e-9);
    EXPECT_EQ(d.lances[0].storey, d.lances[1].storey);
    // λ do trecho de 20 cm: 4 · √12 / 0,20 = 69,3 (com 2,5 m seriam 43,3).
    EXPECT_NEAR(d.lances[1].direction[1].lambda, 4 * std::sqrt(12.0) / 0.20, 1e-6);
    // A flecha é uma só: o trecho grosso leva a excentricidade de 2ª ordem do fino.
    const auto& thin = d.lances[1];
    const double nu = thin.nMax / (0.08 * 25e6 / 1.4), away = 16.0 / 10 * 0.005 / (0.20 * std::max(nu + 0.5, 1.0));
    EXPECT_NEAR(thin.direction[1].second / thin.efforts.front().nMax, away, away * 1e-6);
    EXPECT_GE(d.lances[0].direction[1].second / d.lances[0].efforts.front().nMax, away * (1 - 1e-6));

    // Com uma viga no nível da mudança são dois pavimentos.
    Tower held({{1.5, 0.40, 0.40}, {4.0, 0.20, 0.40}}, {1.5, 4.0}, 400e3);
    const auto two = held.run();
    ASSERT_EQ(two.lances.size(), 2u);
    EXPECT_NEAR(two.lances[0].le, 1.5, 1e-9);
    EXPECT_NEAR(two.lances[1].le, 2.5, 1e-9);
}

TEST(SteppedColumn, TheLastStoreyWithAFreeTopIsACantilever) {
    Tower t({{3.0, 0.30, 0.30}, {5.0, 0.30, 0.30}}, {3.0}, 200e3);
    const auto d = t.run();
    ASSERT_EQ(d.lances.size(), 2u);
    EXPECT_FALSE(d.lances[0].cantilever);
    EXPECT_NEAR(d.lances[0].le, 3.0, 1e-9);
    EXPECT_TRUE(d.lances[1].cantilever);
    EXPECT_NEAR(d.lances[1].le, 4.0, 1e-9);  // 2 × 2 m
}

TEST(SteppedColumn, AlignedFacePutsTheOffsetInTheFrame) {
    // Coluna em balanço, 40 × 40 embaixo e 20 × 40 em cima com uma face alinhada: o eixo de cima sai
    // 10 cm. Com 300 kN no topo, o momento na base é 30 kN·m e, em cima da mudança, zero.
    for (int sign : {-1, 1}) {
        Tower t({{2.0, 0.40, 0.40}, {4.0, 0.20, 0.40}}, {}, 300e3);
        const auto d = t.run(sign, 0);
        ASSERT_EQ(d.lances.size(), 2u);
        EXPECT_NEAR(std::max(d.lances[0].direction[0].base, d.lances[0].direction[1].base), 1.4 * 30e3, 1.4 * 30e3 * 1e-6);
        const auto r = solver::analyze(t.m).spatial;
        ASSERT_TRUE(r);
        const auto momentAt = [&](ElementId id, bool end) {
            const solver::Piece3d *first = nullptr, *last = nullptr;
            for (const auto& p : r->pieces)
                if (p.element == id) {
                    if (!first || p.s0 < first->s0) first = &p;
                    if (!last || p.s1 > last->s1) last = &p;
                }
            const auto& p = end ? *last : *first;
            const double s = end ? p.s1 : p.s0;
            return std::hypot(p.at(solver::Effort::MomentY, s), p.at(solver::Effort::MomentZ, s));
        };
        EXPECT_NEAR(momentAt(t.column[0], true), 30e3, 1);
        EXPECT_NEAR(momentAt(t.column[1], false), 0, 1);
        double base = 0;
        for (const auto& reaction : r->reactions) base = std::max(base, reaction.value[2]);
        EXPECT_NEAR(base, 300e3, 1);
        // Centralizada, não há momento nenhum.
        Tower plain({{2.0, 0.40, 0.40}, {4.0, 0.20, 0.40}}, {}, 300e3);
        EXPECT_NEAR(plain.run().lances[0].direction[1].base, 0, 1);
        // Em planta, o contorno de cima encosta na face alinhada.
        const auto shift = solver::columnShifts(t.m);
        ASSERT_EQ(shift.size(), 1u);
        EXPECT_NEAR(std::hypot(shift.begin()->second[0], shift.begin()->second[1]), 0.10, 1e-9);
        // A carga puxa o pilar para o lado em que saiu: δ = P e L² / (2 E I) no nível da mudança.
        const double sway = 300e3 * 0.10 * 4 / (2 * 25e9 * 0.4 * std::pow(0.4, 3) / 12);
        for (const auto& moved : r->displacements) {
            if (std::abs(t.m.point3d(moved.node).z - 2) > 1e-9) continue;
            EXPECT_NEAR(moved.value[0], sway * shift.begin()->second[0] / 0.10, sway * 1e-3);
            EXPECT_NEAR(moved.value[1], sway * shift.begin()->second[1] / 0.10, sway * 1e-3);
        }
    }
}

TEST(SteppedColumn, PlaneModelAgreesWithTheHandCalculation) {
    // No plano: o mesmo balanço, com h (na direção X) mudando de 40 para 20 cm.
    StructuralModel m;
    int material = 0, low = 0, high = 0;
    ASSERT_FALSE(m.putMaterial({0, "C25", 25e9, "GPa", 0, 25e6, 0, 0.2}, &material));
    ASSERT_FALSE(m.putSection({0, "A", 0, 0, "cm2", "cm4", "rectangle", {0.2, 0.4}, "cm"}, &low));
    ASSERT_FALSE(m.putSection({0, "B", 0, 0, "cm2", "cm4", "rectangle", {0.2, 0.2}, "cm"}, &high));
    for (double y : {0.0, 3.0, 6.0}) ASSERT_FALSE(m.addNodeAt(0, y, false));
    ASSERT_FALSE(m.addElement(1, 2));
    ASSERT_FALSE(m.addElement(2, 3));
    ASSERT_FALSE(m.assign({1}, material, low));
    ASSERT_FALSE(m.assign({2}, material, high));
    ASSERT_FALSE(m.setSupport(1, model::Support{true, true, true}));
    model::Load l{0, LoadType::PointForce, -200e3};
    l.direction = LoadDirection::Y;
    ASSERT_FALSE(m.addLoadOnNode(l, 3));
    BeamDetail detail{0, {1, 2}, {}, true};
    detail.alignH = 1;
    ASSERT_FALSE(m.setDetail(detail));
    const auto r = solver::analyze(m).results;
    ASSERT_TRUE(r);
    ASSERT_EQ(r->reactions.size(), 1u);
    EXPECT_NEAR(std::abs(r->reactions[0].moment), 200e3 * 0.10, 1);
    EXPECT_NEAR(r->reactions[0].force, 200e3, 1);
    const auto shift = solver::columnShifts(m);
    ASSERT_EQ(shift.size(), 1u);
    const double sway = 200e3 * 0.10 * 9 / (2 * 25e9 * 0.2 * std::pow(0.4, 3) / 12);
    for (const auto& moved : r->displacements)
        if (moved.node == 2) EXPECT_NEAR(moved.u, sway * shift.begin()->second[0] / 0.10, sway * 1e-3);
}

TEST(ColumnPassage, BarsContinueStopOrBendByTheirPlace) {
    // 40 × 40 com quatro φ16 para 20 × 40 com quatro φ12,5.
    const auto passage = [](std::array<double, 2> below, std::array<double, 2> above, int align, double phi = 0.016) {
        Tower t({{3.0, below[0], below[1]}, {6.0, above[0], above[1]}}, {3.0, 6.0}, 300e3);
        BeamDetail detail{0, t.column, {}, true};
        detail.alignB = align, detail.params.phiBottom = phi;
        EXPECT_FALSE(t.m.setDetail(detail));
        const auto r = solver::analyze(t.m).spatial;
        return designColumn(t.m, *r, t.m.details().at(t.m.detailOf(t.column.front())));
    };
    // Uma face alinhada: as duas do lado dela seguem retas; as outras param e entram dois arranques.
    auto d = passage({0.40, 0.40}, {0.20, 0.40}, 1);
    ASSERT_EQ(d.transitions.size(), 1u);
    const auto& a = d.transitions[0];
    EXPECT_TRUE(a.resized);
    EXPECT_TRUE(a.floor);
    EXPECT_NEAR(a.shift[0], 0.10, 1e-9);
    if (d.lances[0].bars() == 4) {
        EXPECT_EQ(a.count(BarFate::Straight), 2);
        EXPECT_EQ(a.count(BarFate::Stop), 2);
        EXPECT_EQ(a.starters, 2);
    }
    // Centralizada: nenhuma cabe na seção de cima.
    d = passage({0.40, 0.40}, {0.20, 0.40}, 0);
    EXPECT_EQ(d.transitions[0].count(BarFate::Straight) == 0, d.lances[0].barsB == 2);
    // Redução de 5 cm, centralizada: 2,5 cm para cada lado, com inclinação de 1:6.
    d = passage({0.30, 0.40}, {0.25, 0.40}, 0);
    const auto& c = d.transitions[0];
    EXPECT_GT(c.count(BarFate::Crank), 0);
    EXPECT_EQ(c.count(BarFate::Stop) + c.count(BarFate::Crank) + c.count(BarFate::Straight), d.lances[0].bars());
    for (const auto& link : c.links)
        if (link.lower >= 0 && link.fate == BarFate::Crank) EXPECT_LE(6 * link.offset, c.depth + 1e-9);
    // Em todos: o aço que chega ao pé do lance de cima vale pelo menos a armadura dele.
    for (const int align : {-1, 0, 1})
        for (const double above : {0.20, 0.25, 0.30, 0.35}) {
            const auto x = passage({0.40, 0.40}, {above, 0.40}, align);
            for (const auto& t : x.transitions) {
                const auto &low = x.lances[t.lower], &up = x.lances[t.lower + 1];
                const double passing = (t.count(BarFate::Straight) + t.count(BarFate::Crank)) * barArea(low.phi) + t.starters * barArea(t.starterDiameter);
                EXPECT_GE(passing, up.steelArea - 1e-9) << align << " " << above;
                // Estribos a 0,6 do espaçamento, na extensão do maior lado.
                EXPECT_LE(low.closeSpacing, 0.6 * low.spacing + 1e-9);
                EXPECT_NEAR(low.closeTop, 0.40, 1e-9);
                int grouped = 0;
                for (const auto& g : low.groups) grouped += g.count;
                EXPECT_EQ(grouped, low.bars());
            }
        }
}

TEST(ColumnPassage, TheScheduleWeighsWhatTheDesignShows) {
    Tower t({{3.0, 0.40, 0.40}, {6.0, 0.20, 0.40}}, {3.0, 6.0}, 300e3);
    const auto d = t.run(1, 0);
    ASSERT_TRUE(d.ok());
    const auto pieces = schedule(t.m, {}, {{t.m.detailOf(t.column.front()), d}}, {}, {});
    double mass = 0;
    bool starters = false, stopped = false;
    for (const auto& p : pieces) {
        mass += p.quantity * p.length * barMass(p.diameter);
        starters = starters || p.use == BarUse::Starter;
        stopped = stopped || (p.use == BarUse::Main && p.part == 0 && p.hook1 > 0);
    }
    EXPECT_NEAR(mass, d.steelMass + d.stirrupMass, 1e-6);
    EXPECT_TRUE(starters);
    EXPECT_TRUE(stopped);
}

TEST(ColumnPassage, SameSectionAndSteelStaysAsItWas) {
    Tower t({{3.0, 0.30, 0.30}, {6.0, 0.30, 0.30}}, {3.0, 6.0}, 300e3);
    const auto d = t.run();
    ASSERT_EQ(d.lances.size(), 2u);
    if (d.lances[0].barsB == d.lances[1].barsB && d.lances[0].phi == d.lances[1].phi) EXPECT_TRUE(d.transitions.empty());
    ASSERT_EQ(d.lances[0].groups.size(), 1u);
    EXPECT_NEAR(d.lances[0].groups[0].length(), d.lances[0].barLength, 1e-9);
}

// ---------------------------------------------------------------- largura dos pilares

TEST(ColumnWidth, RigidEndsMatchTheClosedForm) {
    // Viga engastada nos dois nós, com pilares de 60 cm: o trecho rígido vai do nó até
    // 0,30 − 0,3 × 0,40 = 0,18 m. No vão flexível de 5 − 0,36 = 4,64 m, q ℓ²/12 nas pontas dele.
    Frame f;
    for (double x : {0.0, 5.0}) f.bar({x, 0, 0}, {x, 0, 3}, 0.60, 0.60), f.fix(x, 0, 0), f.fix(x, 0, 3);
    const ElementId beam = f.bar({0, 0, 3}, {5, 0, 3}, 0.20, 0.40);
    f.spread(beam, 30e3);
    solver::Options options;
    const auto moment = [&](double x) {
        const auto r = solver::analyze(f.m, options).spatial;
        EXPECT_TRUE(r);
        for (const auto& p : r->pieces)
            if (p.element == beam && x >= p.s0 - 1e-9 && x <= p.s1 + 1e-9) return p.at(solver::Effort::MomentZ, x);
        return 0.0;
    };
    EXPECT_NEAR(moment(0), -30e3 * 25 / 12, 30e3 * 25 / 12 * 1e-3);
    options.rigidJoints = true;
    const double a = 0.18, ln = 5 - 2 * a;
    EXPECT_NEAR(moment(a), -30e3 * ln * ln / 12, 30e3 * ln * ln / 12 * 5e-3);
    EXPECT_NEAR(moment(2.5), 30e3 * ln * ln / 24, 30e3 * ln * ln / 24 * 1e-2);
    const auto ends = solver::barEnds(f.m, true);
    ASSERT_TRUE(ends.count(beam));
    EXPECT_NEAR(ends.at(beam).rigid[0], 0.18, 1e-9);
}

TEST(ColumnWidth, TheBeamIsDesignedForTheMomentAtTheFace) {
    Frame f;
    for (double x : {0.0, 5.0}) f.bar({x, 0, 0}, {x, 0, 3}, 0.60, 0.60), f.fix(x, 0, 0), f.fix(x, 0, 3);
    const ElementId beam = f.bar({0, 0, 3}, {5, 0, 3}, 0.20, 0.40);
    f.spread(beam, 30e3);
    solver::Options options;
    const auto axis = solver::analyze(f.m, options).spatial;
    options.rigidJoints = true;
    const auto rigid = solver::analyze(f.m, options).spatial;
    ASSERT_TRUE(axis && rigid);
    const BeamDetail detail{0, {beam}, {}};
    const Design off = design(f.m, *axis, detail), on = design(f.m, *rigid, detail);
    // Na face, x = 0,30: M = −M0 + V x − q x²/2, e nunca menos que 0,65 do momento no eixo.
    double at = 0, center = 0;
    for (const auto& p : rigid->pieces) {
        if (p.element != beam) continue;
        if (0.30 >= p.s0 - 1e-9 && 0.30 <= p.s1 + 1e-9) at = p.at(solver::Effort::MomentZ, 0.30);
        if (p.s0 < 1e-9) center = p.at(solver::Effort::MomentZ, 0);
    }
    EXPECT_NEAR(on.stations.front().mdMin, 1.4 * std::min(at, 0.65 * center), 1.4 * std::abs(at) * 0.01);
    EXPECT_LT(on.at(0).requiredTop, off.at(0).requiredTop + 1e-12);
    EXPECT_NEAR(off.stations.front().mdMin, -1.4 * 30e3 * 25 / 12, 1.4 * 30e3 * 25 / 12 * 1e-3);
}

// ---------------------------------------------------------------- nó

TEST(NodeCheck, BeamBarsMustPassBetweenTheColumnBars) {
    Frame f;
    for (double x : {0.0, 5.0}) f.bar({x, 0, 0}, {x, 0, 3}, 0.20, 0.30), f.fix(x, 0, 0);
    const ElementId beam = f.bar({0, 0, 3}, {5, 0, 3}, 0.20, 0.50);
    f.spread(beam, 20e3);
    const ElementId left = 1;
    BeamDetail b{0, {beam}, {}}, c{0, {left}, {}, true};
    ASSERT_FALSE(f.m.setDetail(b));
    ASSERT_FALSE(f.m.setDetail(c));
    const auto r = solver::analyze(f.m).spatial;
    ASSERT_TRUE(r);
    const int bid = f.m.detailOf(beam), cid = f.m.detailOf(left);
    std::map<int, Design> beams{{bid, design(f.m, *r, f.m.details().at(bid))}};
    std::map<int, ColumnDesign> columns{{cid, designColumn(f.m, *r, f.m.details().at(cid))}};
    auto checks = checkNodes(f.m, beams, columns);
    ASSERT_EQ(checks.size(), 2u);
    EXPECT_EQ(checks[0].column, cid);
    EXPECT_TRUE(checks[0].passes) << checks[0].problem;
    EXPECT_EQ(checks[1].column, 0);  // o outro pilar não foi detalhado: nada a conferir

    // Em planta, as barras do pilar ficam dentro dele.
    const auto bars = columnBarsAt(f.m, columns.at(cid), left);
    EXPECT_EQ(static_cast<int>(bars.size()), columns.at(cid).lances[0].bars());
    for (const auto& bar : bars) {
        EXPECT_LT(std::abs(bar.x), 0.15);
        EXPECT_LT(std::abs(bar.y), 0.10);
    }
    // Quatro φ25 por camada não passam entre as duas barras de canto do pilar de 20 cm.
    Design crowded = beams.at(bid);
    std::erase_if(crowded.bars, [](const Bar& bar) { return bar.face == Face::Bottom; });
    for (int i = 0; i < 4; ++i) {
        Bar bar;
        bar.face = Face::Bottom, bar.diameter = 0.025, bar.x0 = -0.1, bar.x1 = 5.1, bar.across = 0.05 + i * 0.033, bar.height = 0.05;
        crowded.bars.push_back(bar);
    }
    beams.at(bid) = crowded;
    checks = checkNodes(f.m, beams, columns);
    EXPECT_FALSE(checks[0].passes);
    EXPECT_NE(checks[0].problem.find("4 barras φ25"), std::string::npos) << checks[0].problem;
}

TEST(NodeDrawing, ShowsBarsColumnAndAnchorage) {
    Frame f;
    std::vector<ElementId> column{f.bar({0, 0, 0}, {0, 0, 3}, 0.40, 0.40), f.bar({0, 0, 3}, {0, 0, 6}, 0.20, 0.40)};
    f.bar({5, 0, 0}, {5, 0, 3}, 0.20, 0.30);
    f.fix(0, 0, 0), f.fix(5, 0, 0);
    const ElementId beam = f.bar({0, 0, 3}, {5, 0, 3}, 0.20, 0.50), top = f.bar({0, 0, 6}, {0, 4, 6}, 0.20, 0.50);
    f.fix(0, 4, 6);
    f.spread(beam, 20e3), f.spread(top, 20e3);
    BeamDetail b{0, {beam}, {}}, c{0, column, {}, true};
    c.alignB = 1;
    ASSERT_FALSE(f.m.setDetail(b));
    ASSERT_FALSE(f.m.setDetail(c));
    const auto r = solver::analyze(f.m).spatial;
    ASSERT_TRUE(r);
    const int bid = f.m.detailOf(beam), cid = f.m.detailOf(column[0]);
    std::map<int, Design> beams{{bid, design(f.m, *r, f.m.details().at(bid))}};
    std::map<int, ColumnDesign> columns{{cid, designColumn(f.m, *r, f.m.details().at(cid))}};
    ASSERT_TRUE(beams.at(bid).errors.empty());
    ASSERT_FALSE(columns.at(cid).transitions.empty());
    const drawing::NodeData data{&f.m, &beams, &columns};
    const auto node = drawing::nodeDrawing(data, bid, 0);
    EXPECT_FALSE(node.bounds().empty());
    const auto has = [](const drawing::Drawing& d, const std::string& text) {
        return std::any_of(d.texts.begin(), d.texts.end(), [&](const auto& t) { return t.text.find(text) != std::string::npos; });
    };
    EXPECT_TRUE(has(node, "Embaixo: "));
    EXPECT_TRUE(has(node, "N1 "));
    EXPECT_TRUE(has(node, "Planta"));
    EXPECT_GE(node.circles.size(), 4u);  // as barras do pilar em planta
    const auto passage = drawing::transitionDrawing(columns.at(cid), columns.at(cid).transitions.front());
    EXPECT_TRUE(has(passage, "de 40 × 40 para 20 × 40"));
    EXPECT_TRUE(has(passage, "arranques") || has(passage, "seguem retas"));
}

TEST(NodeDrawing, SolidsFollowTheAlignedFaceAndTheBeamLevel) {
    Frame f;
    std::vector<ElementId> column{f.bar({0, 0, 0}, {0, 0, 3}, 0.40, 0.40), f.bar({0, 0, 3}, {0, 0, 6}, 0.20, 0.40)};
    const ElementId beam = f.bar({0, 0, 3}, {5, 0, 3}, 0.20, 0.50);
    const auto limits = [&](ElementId id) {
        std::array<double, 4> out{1e9, -1e9, 1e9, -1e9};  // y e z
        for (const auto& face : view::barSolid(f.m, id).faces)
            for (const auto& p : face.corners)
                out = {std::min(out[0], p.y), std::max(out[1], p.y), std::min(out[2], p.z), std::max(out[3], p.z)};
        return out;
    };
    EXPECT_NEAR(limits(beam)[3], 3.0, 1e-9);
    BeamDetail c{0, column, {}, true}, b{0, {beam}, {}};
    c.alignB = 1, b.params.drop = 0.15;
    ASSERT_FALSE(f.m.setDetail(c));
    ASSERT_FALSE(f.m.setDetail(b));
    const auto low = limits(column[0]), high = limits(column[1]), hung = limits(beam);
    // Uma face no mesmo prumo; a outra, 20 cm para dentro.
    EXPECT_NEAR(std::min(std::abs(low[0] - high[0]), std::abs(low[1] - high[1])), 0, 1e-9);
    EXPECT_NEAR(std::max(std::abs(low[0] - high[0]), std::abs(low[1] - high[1])), 0.20, 1e-9);
    EXPECT_NEAR(hung[3], 2.85, 1e-9);
    EXPECT_NEAR(hung[2], 2.35, 1e-9);
}

// ---------------------------------------------------------------- arquivo

TEST(JointsFile, NewChoicesAreSavedAndOldFilesKeepTheirMeaning) {
    Frame f;
    std::vector<ElementId> column{f.bar({0, 0, 0}, {0, 0, 3}, 0.40, 0.40), f.bar({0, 0, 3}, {0, 0, 6}, 0.20, 0.40)};
    const ElementId beam = f.bar({0, 0, 3}, {5, 0, 3}, 0.20, 0.50);
    BeamDetail b{0, {beam}, {}}, c{0, column, {}, true};
    ASSERT_FALSE(f.m.setDetail(b));
    ASSERT_FALSE(f.m.setDetail(c));
    persistence::Project p;
    p.model = f.m;
    // Nada fora do padrão: o formato continua o de antes, que versões anteriores abrem.
    const std::string plain = persistence::toJson(p);
    EXPECT_EQ(plain.find("\"13.0\""), std::string::npos);
    EXPECT_EQ(plain.find("alignB"), std::string::npos);
    EXPECT_EQ(persistence::fromJson(plain).rules, persistence::kDetailingRules);

    b = f.m.details().at(f.m.detailOf(beam)), c = f.m.details().at(f.m.detailOf(column[0]));
    b.params.mixed = false, b.params.phiBottom = 0.016, b.params.phiBottom2 = 0.0125, b.params.vibrator = 0.045, b.params.drop = 0.15;
    c.alignB = -1;
    ASSERT_FALSE(p.model.setDetail(b));
    ASSERT_FALSE(p.model.setDetail(c));
    p.analysis.rigidJoints = true;
    const std::string text = persistence::toJson(p);
    EXPECT_NE(text.find("\"13.0\""), std::string::npos);
    const auto back = persistence::fromJson(text);
    EXPECT_EQ(back.model, p.model);
    EXPECT_TRUE(back.analysis.rigidJoints);

    // Arquivo anterior: sem a marca das regras, e tudo no padrão.
    std::string old = plain;
    const auto at = old.find("\"detailingRules\"");
    ASSERT_NE(at, std::string::npos);
    old.erase(at, old.find(',', at) - at + 1);
    const auto before = persistence::fromJson(old);
    EXPECT_EQ(before.rules, 0);
    EXPECT_FALSE(before.analysis.rigidJoints);
    for (const auto& [id, d] : before.model.details()) {
        EXPECT_EQ(d.alignB, 0);
        EXPECT_TRUE(d.params.mixed);
    }
}

// ---------------------------------------------------------------- 0.37.0: cruzamento e nó

TEST(BeamCrossing, OnlyTheLessLoadedBeamLosesDepth) {
    // Duas vigas em cruz sobre um pilar; a que corre em X tem o dobro da carga.
    const auto cross = [](double loadX, double loadY, double dropY = 0) {
        Frame f;
        f.bar({0, 0, 0}, {0, 0, 3}, 0.40, 0.40), f.fix(0, 0, 0);
        for (double s : {-1.0, 1.0}) {
            f.bar({5 * s, 0, 0}, {5 * s, 0, 3}, 0.40, 0.40), f.fix(5 * s, 0, 0);
            f.bar({0, 5 * s, 0}, {0, 5 * s, 3}, 0.40, 0.40), f.fix(0, 5 * s, 0);
        }
        const std::vector<ElementId> x{f.bar({-5, 0, 3}, {0, 0, 3}, 0.20, 0.50), f.bar({0, 0, 3}, {5, 0, 3}, 0.20, 0.50)};
        const std::vector<ElementId> y{f.bar({0, -5, 3}, {0, 0, 3}, 0.20, 0.50), f.bar({0, 0, 3}, {0, 5, 3}, 0.20, 0.50)};
        for (ElementId id : x) f.spread(id, loadX);
        for (ElementId id : y) f.spread(id, loadY);
        BeamDetail a{0, x, {}}, b{0, y, {}};
        b.params.drop = dropY;
        EXPECT_FALSE(f.m.setDetail(a));
        EXPECT_FALSE(f.m.setDetail(b));
        const auto r = solver::analyze(f.m).spatial;
        EXPECT_TRUE(r);
        return std::pair{design(f.m, *r, f.m.details().at(f.m.detailOf(x[0]))), design(f.m, *r, f.m.details().at(f.m.detailOf(y[0])))};
    };
    // Aqui só as de cima; as de baixo estão em encounter_test.cpp.
    const auto top = [](std::pair<Design, Design> two) {
        for (Design* d : {&two.first, &two.second}) std::erase_if(d->crossings, [](const Crossing& c) { return c.bottom; });
        return two;
    };
    const auto [heavy, light] = top(cross(40e3, 20e3));
    EXPECT_TRUE(heavy.crossings.empty());
    ASSERT_EQ(light.crossings.size(), 1u);
    EXPECT_NEAR(light.crossings[0].x, 5, 1e-9);
    const double loss = light.crossings[0].loss;
    EXPECT_GE(loss, 0.0125);
    EXPECT_NEAR(light.sinkAt(5), loss, 1e-12);
    EXPECT_NEAR(light.sinkAt(0.5), 0, 1e-12);  // mais perto do pilar da ponta, sem cruzamento
    ASSERT_TRUE(light.ok());
    // O aço pedido no cruzamento é o da altura menor, e o momento resistente também.
    const auto& s = light.at(5);
    const double steel = requiredSteel(Params{}, 0.20, light.dTop - loss, -s.mdMin);
    EXPECT_NEAR(s.requiredTop, std::max(steel, 0.0015 * 0.10), 1e-8);
    EXPECT_LE(s.momentRatio(), 1 + 1e-6);
    // Cargas iguais: só uma das duas desce. Topos afastados: nenhuma.
    const auto [one, two] = top(cross(30e3, 30e3));
    EXPECT_EQ(one.crossings.size() + two.crossings.size(), 1u);
    const auto [upper, lower] = top(cross(40e3, 20e3, 0.10));
    EXPECT_TRUE(upper.crossings.empty());
    EXPECT_TRUE(lower.crossings.empty());
}

TEST(BarPatterns, ALimitPerLayerIsKept) {
    BarSpace s = space(0.30);
    ASSERT_GT(barsInRow(s, 0.0125), 4);
    s.most = 3;
    EXPECT_EQ(barsInRow(s, 0.0125), 3);
    for (int n = 2; n <= 8; ++n)
        for (const auto& p : patternsOf(s, 0.0125, n))
            for (int count : layersOf(p)) EXPECT_LE(count, 3);
    for (const auto& p : mixedPatterns(s, 0.016, 0.0125))
        for (int count : layersOf(p)) EXPECT_LE(count, 3);
}

TEST(JointShearCheck, MatchesTheHandCalculation) {
    // Nó de cobertura: viga de 20 cm num pilar de 40 × 40 que para ali. γ = 12, Aj = 40 × 40 cm:
    // 0,75 · 12 · 0,083 · √25 · 0,16 = 597,6 kN.
    const auto joint = [](bool above, bool sides) {
        Frame f;
        f.bar({0, 0, 0}, {0, 0, 3}, 0.40, 0.40), f.fix(0, 0, 0);
        f.bar({6, 0, 0}, {6, 0, 3}, 0.40, 0.40), f.fix(6, 0, 0);
        if (above) f.bar({0, 0, 3}, {0, 0, 6}, 0.40, 0.40);
        if (sides)
            for (double s : {-4.0, 4.0}) f.bar({0, 0, 3}, {0, s, 3}, 0.30, 0.50), f.fix(0, s, 3);
        const ElementId beam = f.bar({0, 0, 3}, {6, 0, 3}, 0.20, 0.50);
        f.spread(beam, 30e3);
        const auto r = solver::analyze(f.m).spatial;
        EXPECT_TRUE(r);
        const BeamDetail detail{0, {beam}, {}};
        const Design d = design(f.m, *r, detail);
        const auto all = jointShears(f.m, detail, d);
        EXPECT_EQ(all.size(), 2u);
        EXPECT_NEAR(all[0].force, -d.stations.front().mdMin / (0.9 * std::min(d.d, d.dTop)), 1);
        return all[0];
    };
    const auto roof = joint(false, false);
    EXPECT_NEAR(roof.factor, 12, 1e-9);
    EXPECT_NEAR(roof.area, 0.16, 1e-9);
    EXPECT_NEAR(roof.resistance, 597.6e3, 10);
    EXPECT_NEAR(joint(true, false).factor, 15, 1e-9);
    EXPECT_NEAR(joint(true, true).factor, 20, 1e-9);  // vigas dos dois lados com 30 cm ou mais dos 40
}
