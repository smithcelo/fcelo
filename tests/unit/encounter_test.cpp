// 0.53.0: encontros do concreto armado — barras de baixo que se cruzam, barras da laje sobre a viga, laje como
// mesa, laje pendurada em viga invertida, nó com todas as barras e topo do pilar. Referências à mão.
#include "core/concrete/Column.h"
#include "core/concrete/Design.h"
#include "core/concrete/Formulas.h"
#include "core/concrete/Node.h"
#include "core/slabs/SlabDesign.h"
#include "core/slabs/Slabs.h"
#include "core/solver/Solver.h"
#include "persistence/ProjectSerializer.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>

namespace {
using namespace viga;
using namespace viga::concrete;
using model::ElementId;
using model::NodeId;
using model::Point3;
using model::StructuralModel;

struct Frame {
    StructuralModel m;
    int concrete = 0;
    Frame() { EXPECT_FALSE(m.putMaterial({0, "C25", 25e9, "GPa", 0, 25e6, 0, 0.2}, &concrete)); }
    int section(double b, double h) {
        for (const auto& [id, old] : m.sections())
            if (old.dimensions == std::vector<double>{b, h}) return id;
        model::Section s{0, std::to_string(std::lround(b * 1000)) + "x" + std::to_string(std::lround(h * 1000)), b * h, b * h * h * h / 12};
        s.shape = "rectangle", s.dimensions = {b, h};
        int id = 0;
        EXPECT_FALSE(m.putSection(s, &id));
        return id;
    }
    // Fora do plano Y = 0, para o modelo ser sempre espacial.
    NodeId node(double x, double y, double z) {
        y += 1;
        if (const auto known = m.nodeAtPoint({x, y, z})) return *known;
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
    ElementId column(double x, double y, double h = 3, double side = 0.40) {
        EXPECT_FALSE(m.setSupport(node(x, y, 0), model::kFixed3d));
        return bar({x, y, 0}, {x, y, h}, side, side);
    }
    void spread(ElementId id, double value) {
        model::Load l{static_cast<int>(m.loads().size()) + 1, model::LoadType::Distributed, -value};
        l.segments = {{id, 0, m.length(id)}};
        EXPECT_TRUE(m.insertLoad(l));
    }
    int detail(std::vector<ElementId> bars, Params p = {}, bool column = false) {
        EXPECT_FALSE(m.setDetail({0, bars, p, column}));
        return m.detailOf(bars.front());
    }
    int slab(std::array<NodeId, 4> corners, double thickness, double cover = 0.025, double phi = 0) {
        model::Slab s;
        s.corners = corners, s.material = concrete, s.thickness = thickness, s.cover = cover, s.phi = phi, s.finishes = 1000, s.live = 2000;
        int id = 0;
        const auto error = m.putSlab(s, &id);
        EXPECT_FALSE(error) << (error ? *error : "");
        return id;
    }
    std::map<int, Design> beams() const {
        const auto r = solver::analyze(m);
        EXPECT_TRUE(r.spatial) << (r.errors.empty() ? "" : r.errors.front());
        std::map<int, Design> out;
        for (const auto& [id, d] : m.details())
            if (!d.column) out[id] = design(m, *r.spatial, d);
        return out;
    }
    std::map<int, ColumnDesign> columns() const {
        const auto r = solver::analyze(m);
        std::map<int, ColumnDesign> out;
        for (const auto& [id, d] : m.details())
            if (d.column) out[id] = designColumn(m, *r.spatial, d);
        return out;
    }
};

// Um vão de 6 × 5 m com vigas nos quatro lados e laje.
struct Bay : Frame {
    std::vector<ElementId> bars, posts;
    int first = 0;
    explicit Bay(double cover = 0.03, double drop = 0, double slabCover = 0.025, double slabBar = 0) {
        const double at[4][2] = {{0, 0}, {6, 0}, {6, 5}, {0, 5}};
        for (const auto& q : at) posts.push_back(column(q[0], q[1]));
        for (int k = 0; k < 4; ++k) {
            const auto &a = at[k], &b = at[(k + 1) % 4];
            bars.push_back(k < 2 ? bar({a[0], a[1], 3}, {b[0], b[1], 3}, 0.20, 0.50) : bar({b[0], b[1], 3}, {a[0], a[1], 3}, 0.20, 0.50));
        }
        Params p;
        p.cover = cover, p.drop = drop;
        for (ElementId id : bars) (id == bars.front() ? first : drop_) = detail({id}, p);
        slab({node(0, 0, 3), node(6, 0, 3), node(6, 5, 3), node(0, 5, 3)}, 0.12, slabCover, slabBar);
    }
    Design one(const Params& p) {
        auto d = m.details().at(first);
        d.params = p;
        EXPECT_FALSE(m.setDetail(d));
        return beams().at(first);
    }

private:
    int drop_ = 0;
};
}

TEST(Encounter, CarriedBeamRestsOnTheBottomBarsOfTheOther) {
    // Viga em Y de 4 m apoiada no meio de uma viga em X de 8 m, as duas com 50 cm de altura.
    Frame f;
    for (double x : {0.0, 8.0}) f.column(x, 0);
    f.column(4, 4);
    const std::vector<ElementId> main{f.bar({0, 0, 3}, {4, 0, 3}, 0.20, 0.50), f.bar({4, 0, 3}, {8, 0, 3}, 0.20, 0.50)};
    const ElementId carried = f.bar({4, 0, 3}, {4, 4, 3}, 0.20, 0.50);
    for (ElementId id : main) f.spread(id, 10e3);
    f.spread(carried, 25e3);
    const int a = f.detail(main), b = f.detail({carried});
    auto all = f.beams();
    const auto low = [](const Design& d) {
        std::vector<Crossing> out;
        for (const auto& c : d.crossings)
            if (c.bottom) out.push_back(c);
        return out;
    };
    EXPECT_TRUE(low(all.at(a)).empty()) << "a que segura não perde nada";
    const auto mine = low(all.at(b));
    ASSERT_EQ(mine.size(), 1u);
    EXPECT_NEAR(mine[0].x, 0, 1e-9);
    EXPECT_GE(mine[0].loss, 0.0125);
    // Inteira até 50 cm do nó, some a 1 m dele.
    EXPECT_NEAR(all.at(b).sinkAt(0.3, Face::Bottom), mine[0].loss, 1e-12);
    EXPECT_NEAR(all.at(b).sinkAt(0.75, Face::Bottom), mine[0].loss / 2, 1e-12);
    EXPECT_NEAR(all.at(b).sinkAt(1.1, Face::Bottom), 0, 1e-12);
    EXPECT_NEAR(all.at(b).sinkAt(0.3), 0, 1e-12) << "as de cima não mudam";
    // A resistência junto do nó usa a altura menor.
    const auto& d = all.at(b);
    const auto& near = d.at(0.4);
    double area = 0, edge = 0;
    for (const auto& bar : d.bars)
        if (bar.face == Face::Bottom && near.x >= bar.effective0 && near.x <= bar.effective1) area += barArea(bar.diameter), edge += barArea(bar.diameter) * bar.height;
    ASSERT_GT(area, 0);
    EXPECT_NEAR(near.mrdPositive, resistingMoment(Params{}, 0.20, 0.50 - edge / area - mine[0].loss, area), 1);
    // Viga apoiada mais baixa que a outra (45 cm contra 50): as barras já passam por cima sozinhas.
    EXPECT_FALSE(f.m.assign({carried}, f.concrete, f.section(0.20, 0.45)));
    EXPECT_TRUE(low(f.beams().at(b)).empty());
}

TEST(Encounter, OnAColumnOnlyOneOfTheTwoBeamsRises) {
    // Cruz sobre um pilar, vigas iguais: as duas fazem a mesma conta e só uma sobe.
    for (const double other : {30e3, 15e3}) {
        Frame f;
        f.column(0, 0);
        for (double s : {-5.0, 5.0}) f.column(s, 0), f.column(0, s);
        const std::vector<ElementId> x{f.bar({-5, 0, 3}, {0, 0, 3}, 0.20, 0.50), f.bar({0, 0, 3}, {5, 0, 3}, 0.20, 0.50)};
        const std::vector<ElementId> y{f.bar({0, -5, 3}, {0, 0, 3}, 0.20, 0.50), f.bar({0, 0, 3}, {0, 5, 3}, 0.20, 0.50)};
        for (ElementId id : x) f.spread(id, 30e3);
        for (ElementId id : y) f.spread(id, other);
        const int a = f.detail(x), b = f.detail(y);
        const auto all = f.beams();
        int rising = 0;
        for (int id : {a, b})
            for (const auto& c : all.at(id).crossings) rising += c.bottom && std::abs(c.x - 5) < 1e-6;
        EXPECT_EQ(rising, 1);
        // Empilhadas, nenhuma barra de uma direção fica no lugar das da outra.
        const auto stack = nodeStack(f.m, f.node(0, 0, 3), all);
        ASSERT_GE(stack.layers.size(), 4u);
        for (const auto& p : stack.layers)
            for (const auto& q : stack.layers)
                if (p.beam != q.beam && p.face == q.face) EXPECT_GE(std::abs(p.placed - q.placed), (p.diameter + q.diameter) / 2 - 0.0021);
    }
}

TEST(Encounter, StackPushesTheSecondLayerAndMeasuresTheLoss) {
    // Montado à mão: em cima, X com duas camadas de φ20 e Y com uma de φ16 que ficaria no meio das duas.
    Frame f;
    f.column(0, 0), f.column(6, 0), f.column(0, 6);
    const ElementId x = f.bar({0, 0, 3}, {6, 0, 3}, 0.30, 0.60), y = f.bar({0, 0, 3}, {0, 6, 3}, 0.30, 0.60);
    f.spread(x, 70e3), f.spread(y, 20e3);
    Params heavy;
    heavy.phiTop = 0.020;
    const int a = f.detail({x}, heavy), b = f.detail({y});
    auto all = f.beams();
    const auto put = [&](int id, std::vector<std::pair<double, double>> layers) {  // bitola e profundidade do centro
        Design& d = all.at(id);
        d.crossings.clear();
        std::erase_if(d.bars, [](const Bar& bar) { return bar.face == Face::Top; });
        int n = 0;
        for (const auto& [phi, depth] : layers) {
            ++n;
            for (double across : {0.05, 0.15, 0.25}) {
                Bar bar;
                bar.face = Face::Top, bar.diameter = phi, bar.x0 = 0, bar.x1 = d.length, bar.effective1 = d.length, bar.across = across, bar.height = 0.60 - depth, bar.layer = n;
                d.bars.push_back(bar);
            }
        }
    };
    // X: 4,5 e 8,5 cm (2 cm livres). Y: φ16 a 6,3 cm, encostada na 1ª camada: sobra até 7,1, e a 2ª de X vai de 7,5 a 9,5.
    put(a, {{0.020, 0.045}, {0.020, 0.085}});
    put(b, {{0.016, 0.063}});
    auto stack = nodeStack(f.m, f.node(0, 0, 3), all);
    EXPECT_TRUE(std::none_of(stack.settles.begin(), stack.settles.end(), [](const Settle& s) { return s.face == Face::Top; }));
    // Com φ25 em Y, a 6,75 cm (até 8,0), a 2ª camada de X desce para 8,0 + 1,0 = 9,0 cm.
    put(b, {{0.025, 0.0675}});
    stack = nodeStack(f.m, f.node(0, 0, 3), all);
    const auto settle = std::find_if(stack.settles.begin(), stack.settles.end(), [&](const Settle& s) { return s.beam == a && s.face == Face::Top; });
    ASSERT_NE(settle, stack.settles.end());
    EXPECT_NEAR(settle->extra, 0.0025, 1e-9) << "só a 2ª camada desce 5 mm: metade do aço";
    EXPECT_EQ(settle->against, y);
    const Design& d = all.at(a);
    EXPECT_NEAR(settle->before, -d.at(0).mdMin / d.at(0).mrdNegative, 1e-6);
    EXPECT_NEAR(settle->after, settle->before * d.dTop / (d.dTop - 0.0025), 1e-6);
}

TEST(Encounter, SlabBarsPushTheTopBarsOnlyWithoutCover) {
    // Laje: cobrimento 2,5 cm e φ8 dão 3,3 cm. Viga com 3 cm e estribo de 5 mm ou mais: cabem no plano do estribo.
    EXPECT_EQ(Bay(0.03).beams().begin()->second.slabSink, 0);
    // Com 2,0 cm na viga e 3,0 na laje com φ10: 4,0 − 2,0 − φt.
    const auto tight = Bay(0.02, 0, 0.03, 0.010).beams();
    for (const auto& [id, d] : tight) {
        EXPECT_NEAR(d.slabSink, 0.040 - 0.020 - d.phiStirrup, 1e-9);
        // Na viga toda; junto do pilar soma com a viga que passa por cima.
        EXPECT_GE(d.sinkAt(d.length / 2), d.slabSink - 1e-12);
        EXPECT_GE(d.sinkAt(0.1), d.slabSink - 1e-12);
        EXPECT_NEAR(d.sinkAt(d.length / 2, Face::Bottom), 0, 1e-12);
        EXPECT_TRUE(d.ok()) << (d.failures.empty() ? "" : d.failures.front());
    }
    // Viga rebaixada 5 cm: a laje passa por cima sem encostar.
    EXPECT_EQ(Bay(0.02, 0.05, 0.03, 0.010).beams().begin()->second.slabSink, 0);
}

TEST(Encounter, SlabAsFlangeSavesSteelAndDeflectionByTheHandNumbers) {
    Bay f;
    Params p;
    p.slabFlange = true;
    // Pouco carregada: a armadura mínima da seção T custaria mais, e a viga fica retangular.
    const auto light = f.one(p);
    EXPECT_EQ(light.slabFlange, 0);
    EXPECT_TRUE(std::any_of(light.notes.begin(), light.notes.end(), [](const auto& n) { return n.find("não compensa") != std::string::npos; }));
    f.spread(f.bars.front(), 45e3);
    p.slabFlange = false;
    const auto plain = f.one(p);
    p.slabFlange = true;
    const auto tee = f.one(p);
    EXPECT_LT(tee.steelMass + tee.stirrupMass, plain.steelMass + plain.stirrupMass);
    ASSERT_TRUE(plain.ok() && tee.ok());
    EXPECT_EQ(plain.slabFlange, 0);
    // Laje de um lado só (viga de borda): 20 cm + 10% de a, com a = 0,6 · 6 m (engastada nos dois pilares).
    EXPECT_NEAR(tee.slabFlange, 0.20 + 0.1 * 0.6 * 6, 1e-9);
    EXPECT_NEAR(tee.slabFlangeThickness, 0.12, 1e-12);
    EXPECT_EQ(tee.flangeWidth, 0) << "a fôrma continua retangular";
    EXPECT_GE(tee.slabSewing, 1.5e-4);
    const auto& s = tee.at(3);
    double area = 0, edge = 0;
    for (const auto& bar : tee.bars)
        if (bar.face == Face::Bottom && s.x >= bar.effective0 && s.x <= bar.effective1) area += barArea(bar.diameter), edge += barArea(bar.diameter) * bar.height;
    EXPECT_NEAR(s.mrdPositive, resistingMoment(p, 0.20, 0.50 - edge / area, area, {tee.slabFlange, 0.12}), 1);
    EXPECT_LE(s.momentRatio(), 1 + 1e-6);
    // Mesmo esforço, mesma armadura de cortante.
    EXPECT_NEAR(plain.at(3).mdMax, s.mdMax, 1);
    // Sem laje em cima, a opção não faz nada.
    f.m.removeSlab(f.m.slabs().begin()->first);
    EXPECT_EQ(f.one(p).slabFlange, 0);
}

TEST(Encounter, BesideFindsWidthAndNeighbours) {
    // Duas lajes de 5 m de cada lado de uma viga em X de 20 cm; do outro lado da de cima, borda livre em nada.
    Frame f;
    for (double x : {0.0, 6.0})
        for (double y : {0.0, 5.0, 9.0}) f.column(x, y);
    std::vector<ElementId> along;
    for (double y : {0.0, 5.0, 9.0}) along.push_back(f.bar({0, y, 3}, {6, y, 3}, 0.20, 0.50));
    for (double x : {0.0, 6.0}) f.bar({x, 0, 3}, {x, 5, 3}, 0.20, 0.50), f.bar({x, 5, 3}, {x, 9, 3}, 0.20, 0.50);
    f.slab({f.node(0, 0, 3), f.node(6, 0, 3), f.node(6, 5, 3), f.node(0, 5, 3)}, 0.12);
    f.slab({f.node(0, 5, 3), f.node(6, 5, 3), f.node(6, 9, 3), f.node(0, 9, 3)}, 0.10);
    const auto middle = slabs::beside(f.m, {along[1]}, 0.20, true);
    EXPECT_TRUE(middle.any[0] && middle.any[1]);
    // À esquerda de quem vai para +X fica +Y: 4 m entre eixos, 3,8 livres, metade para cada viga.
    EXPECT_NEAR(middle.free[0], 1.9, 1e-6);
    EXPECT_NEAR(middle.free[1], 2.4, 1e-6);
    EXPECT_NEAR(middle.thickness, 0.10, 1e-12);
    const auto border = slabs::beside(f.m, {along[0]}, 0.20, true);
    EXPECT_TRUE(border.any[0] && !border.any[1]);
    EXPECT_EQ(border.free[1], 0);
    EXPECT_NEAR(border.bars, 0.025 + 0.008, 1e-12);
}

TEST(Encounter, InvertedBeamHangsTheSlabOnTheStirrups) {
    // Viga de 50 cm invertida: 38 cm acima do piso, com a laje de 12 cm no fundo dela.
    const auto normal = Bay(0.03).beams(), inverted = Bay(0.03, -0.38).beams();
    const auto &a = normal.begin()->second, &b = inverted.begin()->second;
    EXPECT_EQ(a.slabHung, 0);
    EXPECT_EQ(b.slabHung > 0, true);
    // A carga pendurada é a queda do cortante por metro, e a seção tem estribo para ela e para o cortante.
    double steepest = 0;
    for (std::size_t i = 1; i < b.stations.size(); ++i)
        if (const double dx = b.stations[i].x - b.stations[i - 1].x; dx > 1e-3) steepest = std::max(steepest, (b.stations[i - 1].vd - b.stations[i].vd) / dx);
    EXPECT_NEAR(b.slabHung, steepest, 0.01 * steepest);
    const Params p;
    for (const auto& s : b.stations) {
        const double steel = b.legs * barArea(b.phiStirrup) / s.spacing, hung = b.slabHung * 1.0 / fywd(p);
        const double shear = std::max(0.0, std::abs(s.vd) - shearConcrete(p, 0.20, std::min(b.d, b.dTop))) / (0.9 * std::min(b.d, b.dTop) * fywd(p));
        EXPECT_GE(steel, shear + 0.5 * hung);
    }
    EXPECT_GE(b.stirrupMass, a.stirrupMass);
}

TEST(Encounter, ColumnTopIsAnchoredInTheBeam) {
    const auto top = [](double height, double phi) {
        Frame f;
        const ElementId a = f.column(0, 0), b = f.column(6, 0);
        const ElementId beam = f.bar({0, 0, 3}, {6, 0, 3}, 0.20, height);
        f.spread(beam, 40e3);
        Params p;
        p.phiBottom = phi;
        f.detail({a}, p, true), f.detail({b}, p, true);
        return f.columns().begin()->second;
    };
    const auto deep = top(0.60, 0.016);
    ASSERT_TRUE(deep.top.checked);
    EXPECT_NEAR(deep.top.available, 0.60 - 0.03, 1e-9);
    EXPECT_TRUE(deep.top.ok && !deep.top.longBend);
    EXPECT_GT(deep.top.needed, 0);
    EXPECT_NEAR(deep.lances.back().groups.front().hook, 12 * 0.016, 1e-9);
    // Pórtico de um andar: momento grande e pouca normal no topo. Numa viga baixa, φ20 não ancora com o gancho comum.
    const auto low = top(0.30, 0.020);
    if (low.top.available < low.top.needed) {
        EXPECT_TRUE(low.top.longBend) << low.top.needed;
        EXPECT_NEAR(low.lances.back().groups.front().hook, 35 * 0.020, 1e-9);
        EXPECT_NEAR(low.lances.back().mass, low.lances.back().bars() * (3 + 35 * 0.020) * barMass(0.020), 1e-6);
    }
    EXPECT_LE(low.top.share, 1);
    // Sem viga nem laje em cima, não há onde ancorar: nada a conferir.
    Frame alone;
    const ElementId post = alone.column(0, 0);
    model::Load l{0, model::LoadType::PointForce, -100e3};
    l.direction = model::LoadDirection::Y;
    EXPECT_FALSE(alone.m.addLoadOnNode(l, alone.node(0, 0, 3)));
    alone.detail({post}, {}, true);
    EXPECT_FALSE(alone.columns().begin()->second.top.checked);
}

TEST(Encounter, CageHasEveryBarOfTheNode) {
    Bay f;
    for (ElementId post : f.posts) f.detail({post}, {}, true);
    const auto beams = f.beams();
    const auto columns = f.columns();
    const auto cage = nodeCage(f.m, f.node(0, 0, 3), beams, columns);
    std::map<CageBar::Kind, int> count;
    std::map<int, int> perBeam;
    for (const auto& bar : cage.bars) {
        ++count[bar.kind];
        if (bar.kind == CageBar::Kind::Top || bar.kind == CageBar::Kind::Bottom) ++perBeam[bar.beam];
        for (const auto& q : bar.points)
            for (double v : q) EXPECT_TRUE(std::isfinite(v) && std::abs(v) < 3);
    }
    EXPECT_EQ(count[CageBar::Kind::Column], columns.begin()->second.lances.back().bars());
    EXPECT_EQ(perBeam.size(), 2u);
    for (const auto& [id, n] : perBeam) EXPECT_GE(n, 4);
    EXPECT_GT(count[CageBar::Kind::Tie], 0);
    EXPECT_GT(count[CageBar::Kind::Stirrup], 0);
    EXPECT_FALSE(cage.concrete.empty());
}

TEST(Encounter, SlabFlangeIsSavedAndOldFilesStay) {
    persistence::Project p;
    Bay f;
    p.model = f.m;
    EXPECT_EQ(persistence::toJson(p).find("\"23.0\""), std::string::npos);
    EXPECT_EQ(persistence::toJson(p).find("slabFlange"), std::string::npos);
    auto d = f.m.details().at(f.first);
    d.params.slabFlange = true;
    EXPECT_FALSE(p.model.setDetail(d));
    const auto text = persistence::toJson(p);
    EXPECT_NE(text.find("\"23.0\""), std::string::npos);
    EXPECT_TRUE(persistence::fromJson(text).model.details().at(f.first).params.slabFlange);
}

TEST(Encounter, SlabSteelAcrossTheBeam) {
    Bay f;
    const auto slabs = slabs::designSlabs(f.m, true, 1.4, 1.4, {});
    ASSERT_EQ(slabs.size(), 1u);
    const auto& s = slabs.front();
    double bottom = 0;
    for (const auto& steel : s.steel)
        if (steel.face == slabs::SlabFace::BottomY) bottom = steel.provided;
    ASSERT_GT(bottom, 0);
    EXPECT_GE(slabs::steelAcross(s, true, 1), bottom - 1e-12) << "viga em X: contam as barras em Y";
    double top = 0;
    slabs::MeshOptions edges;
    edges.edgeSteel = true;
    const auto held = slabs::designSlabs(f.m, true, 1.4, 1.4, edges).front();
    for (const auto& steel : held.steel)
        if (steel.face == slabs::SlabFace::Top && steel.edge == 0) top = steel.provided;
    ASSERT_GT(top, 0);
    EXPECT_NEAR(slabs::steelAcross(held, true, 1), bottom + top, 1e-9);
}
