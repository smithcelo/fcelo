// Sapata corrida e radier: equilíbrio, casos-limite de solução conhecida, cobertura da armadura,
// punção, dimensionamento e arquivo.
#include "core/concrete/Formulas.h"
#include "core/concrete/Schedule.h"
#include "core/concrete/Takeoff.h"
#include "core/foundations/Elastic.h"
#include "core/foundations/FootingDesign.h"
#include "core/materials/Presets.h"
#include "persistence/ProjectSerializer.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>

using namespace viga;
using foundations::Case;
using foundations::Loads;
using model::Footing;
using model::FootingKind;

namespace {
// Pilares de 3 m em (x, y), quadrados, com apoio engastado no pé; o nó do pé do pilar i é 2i + 1.
struct Post {
    double x, y, side, n, mx = 0, my = 0;  // n: força para baixo; mx: força × excentricidade em X
};
model::StructuralModel posts(const std::vector<Post>& list, const char* concrete = "C30") {
    model::StructuralModel m;
    for (const auto& preset : model::presetMaterials())
        if (preset.name.find(concrete) != std::string::npos) EXPECT_FALSE(m.putMaterial(preset));
    for (const auto& q : list) {
        int low = 0, high = 0, bar = 0, section = 0;
        EXPECT_FALSE(m.addNode3d({q.x, q.y, 0}, false, &low));
        EXPECT_FALSE(m.addNode3d({q.x, q.y, 3}, false, &high));
        EXPECT_FALSE(m.addElement(low, high, &bar));
        EXPECT_FALSE(m.putSection({0, "P" + std::to_string(bar), 0, 0, "cm2", "cm4", "rectangle", {q.side, q.side}, "cm"}, &section));
        EXPECT_FALSE(m.assign({bar}, 1, section));
        EXPECT_FALSE(m.setSupport(low, model::kFixed3d));
    }
    return m;
}
Loads loadsOf(const std::vector<Post>& list) {
    Loads out;
    for (std::size_t i = 0; i < list.size(); ++i) {
        const auto& q = list[i];
        const auto scaled = [&](double k) { return Case{"caso", {0, 0, k * q.n, k * q.my, k * q.mx, 0}}; };
        if (!i) out.soil = {scaled(1)}, out.ultimate = {scaled(1.4)}, out.starter = 0.0125;
        else out.others.push_back({{scaled(1)}, {scaled(1.4)}, 0.0125});
    }
    return out;
}
Footing base(FootingKind kind, std::size_t count) {
    Footing f;
    f.id = 1, f.node = 1, f.material = 1, f.kind = kind;
    for (std::size_t i = 1; i < count; ++i) f.others.push_back(static_cast<int>(2 * i + 1));
    f.gap = 0.30, f.soil = 200e3, f.subgrade = 20e6;
    return f;
}
std::string all(const std::vector<std::string>& list) {
    std::string out;
    for (const auto& text : list) out += text + " | ";
    return out;
}
const std::vector<Post> kBuilding{{0, 0, 0.4, 700e3}, {5, 0, 0.4, 1100e3}, {10, 0, 0.4, 700e3}, {0, 5, 0.4, 1100e3}, {5, 5, 0.4, 1800e3}, {10, 5, 0.4, 1100e3},
                                 {0, 10, 0.4, 700e3}, {5, 10, 0.4, 1100e3}, {10, 10, 0.4, 700e3}};
}

TEST(Raft, StiffRaftGivesTheStressOfARigidBase) {
    // Dois pilares desiguais e um radier de 2 m de altura em solo mole: a tensão varia em linha reta.
    const std::vector<Post> list{{0, 0, 0.4, 900e3}, {3, 0, 0.4, 600e3, 40e3}};
    const auto m = posts(list);
    auto f = base(FootingKind::Raft, 2);
    f.a = 5, f.b = 2.5, f.shift = 1.5, f.h = 2, f.depth = 2, f.subgrade = 5e6;
    const auto d = foundations::designFooting(m, f, loadsOf(list));
    ASSERT_TRUE(d.errors.empty()) << all(d.errors);
    const double weight = 5 * 2.5 * 2 * m.materials().at(1).unitWeight, n = 1500e3 + weight;
    const double along = (900e3 * -1.5 + 600e3 * 1.5 + 40e3) / n;
    const auto rigid = foundations::contact(5, 2.5, n, along, 0);
    ASSERT_TRUE(rigid);
    EXPECT_NEAR(d.n, n, 1);
    EXPECT_NEAR(d.ex, along, 1e-6);
    EXPECT_NEAR(d.peak, rigid->peak, 0.01 * rigid->peak);
    EXPECT_NEAR(d.lowest, rigid->lowest, 0.02 * rigid->peak);
    // Recalque: só a carga dos pilares.
    const double mean = 1500e3 / 12.5 / 5e6;
    ASSERT_EQ(d.sunk.size(), 2u);
    EXPECT_GT(d.sunk[0], mean);
    EXPECT_LT(d.sunk[1], mean);
}

TEST(Raft, MomentsAcrossASectionAddUpToStatics) {
    // Numa seção de lado a lado, a soma dos momentos da placa é a das forças de um lado.
    using namespace foundations::elastic;
    const double h = 0.5, k = 30e6, e = 28e9, rigidity = e * h * h * h / 12 / (1 - 0.04);
    std::vector<Column> columns;
    LoadCase load;
    std::vector<double> marksX, marksY;
    for (const auto& q : kBuilding) columns.push_back({q.x, q.y, q.side, q.side}), load.forces.push_back({q.n, 0, 0}), marksX.push_back(q.x), marksY.push_back(q.y);
    const auto xs = grid(-0.8, 10.8, marksX, 0.25), ys = grid(-0.8, 10.8, marksY, 0.25);
    const Plate plate(xs, ys, slabs::PlateStiffness::isotropic(rigidity, 0.2), k);
    const auto field = plate.solve(columns, load);
    ASSERT_TRUE(field);
    for (const double cut : {2.5, 5.0, 7.5}) {
        const std::size_t i = static_cast<std::size_t>(std::lower_bound(xs.begin(), xs.end(), cut - 1e-6) - xs.begin());
        double inside = 0, outside = 0;
        for (std::size_t j = 1; j < ys.size(); ++j) inside += (field->mx[j * xs.size() + i] + field->mx[(j - 1) * xs.size() + i]) / 2 * (ys[j] - ys[j - 1]);
        for (std::size_t j = 0; j < ys.size(); ++j)
            for (std::size_t c = 0; c < i; ++c) outside += k * field->w[j * xs.size() + c] * plate.tributary(c, j) * (xs[i] - xs[c]);
        for (const auto& q : kBuilding)
            for (int s = 0; s < 8; ++s)  // o pilar espalhado na área dele
                if (const double at = q.x + ((s + 0.5) / 8 - 0.5) * q.side; at < xs[i]) outside -= q.n / 8 * (xs[i] - at);
        EXPECT_NEAR(inside, outside, 0.03 * 2000e3) << cut;  // 3% de P·ℓ/… do pilar de borda
    }
}

TEST(Raft, BarsCoverTheEnvelopeEverywhere) {
    const auto m = posts(kBuilding);
    const auto loads = loadsOf(kBuilding);
    std::string why;
    const auto sized = foundations::sizeFooting(m, base(FootingKind::Raft, kBuilding.size()), loads, &why);
    ASSERT_TRUE(sized) << why;
    const auto d = foundations::designFooting(m, *sized, loads);
    ASSERT_TRUE(d.ok()) << all(d.errors) << all(d.failures);
    ASSERT_TRUE(d.raft);
    const auto& r = *d.raft;
    concrete::Params p;
    p.fck = 30e6;
    int reinforced = 0;
    for (std::size_t face = 0; face < 2; ++face)
        for (std::size_t way = 0; way < 2; ++way) {
            const auto& mesh = r.mesh[face][way];
            EXPECT_GE(mesh.provided, mesh.minimum * (1 - 1e-6));
            EXPECT_LE(mesh.spacing, 0.20 + 1e-9);
            // As barras vão de borda a borda, com o cobrimento.
            EXPECT_NEAR((mesh.bars - 1) * mesh.spacing + mesh.diameter + 2 * sized->cover, way ? sized->a : sized->b, 1e-6);
            for (std::size_t j = 0; j < r.ys.size(); ++j)
                for (std::size_t i = 0; i < r.xs.size(); ++i) {
                    const double need = concrete::requiredSteel(p, 1, r.d[way], r.moments[face][way][j * r.xs.size() + i]);
                    double held = mesh.provided;
                    for (const auto& q : r.patches)
                        if (q.face == static_cast<int>(face) && q.way == static_cast<int>(way) && r.xs[i] >= q.x0 - sized->cover - 1e-6 &&
                            r.xs[i] <= q.x1 + sized->cover + 1e-6 && r.ys[j] >= q.y0 - sized->cover - 1e-6 && r.ys[j] <= q.y1 + sized->cover + 1e-6)
                            held = std::max(held, q.provided);
                    ASSERT_GE(held, need * (1 - 1e-6)) << face << way << ' ' << r.xs[i] << ' ' << r.ys[j];
                }
        }
    for (const auto& q : r.patches) {
        reinforced += q.bars;
        EXPECT_NEAR(q.spacing, r.mesh[static_cast<std::size_t>(q.face)][static_cast<std::size_t>(q.way)].spacing, 1e-9);  // uma em cada vão da malha
    }
    EXPECT_GT(reinforced, 0);
    // A lista de aço pesa o mesmo que o cálculo.
    double listed = 0;
    auto placed = m;
    ASSERT_FALSE(placed.putFooting([&] {
        auto f = *sized;
        f.id = 0;
        return f;
    }()));
    for (const auto& piece : concrete::footingPieces(placed, d)) listed += piece.mass();
    EXPECT_NEAR(listed, d.steelMass, 1e-6 * listed);
}

TEST(Raft, SizingAvoidsStudsAndAThinnerRaftGetsThem) {
    const auto m = posts(kBuilding);
    const auto loads = loadsOf(kBuilding);
    std::string why;
    auto f = base(FootingKind::Raft, kBuilding.size());
    const auto sized = foundations::sizeFooting(m, f, loads, &why);
    ASSERT_TRUE(sized) << why;
    const auto d = foundations::designFooting(m, *sized, loads);
    ASSERT_TRUE(d.ok()) << all(d.failures);
    EXPECT_FALSE(d.raft->studs());
    EXPECT_LE(d.peak, f.soil * (1 + 1e-6));
    ASSERT_EQ(d.raft->columns.size(), kBuilding.size());
    for (const auto& c : d.raft->columns) EXPECT_LE(c.result.worstRatio(), 1 + 1e-6);
    // O pilar do meio é interno e leva a maior força.
    EXPECT_EQ(d.raft->columns[4].result.place, slabs::ColumnPlace::Inner);
    // Digitando uma espessura menor, entram conectores onde o concreto não basta.
    auto thin = *sized;
    thin.h = 0.45, thin.depth = std::max(thin.depth, thin.h);
    const auto t = foundations::designFooting(m, thin, loads);
    ASSERT_TRUE(t.raft && t.raft->columns.size() == kBuilding.size()) << all(t.failures);
    EXPECT_TRUE(t.raft->studs());
    EXPECT_GT(t.raft->studMass, 0);
    for (const auto& c : t.raft->columns)
        if (c.result.studs.layers) {
            EXPECT_GE(c.result.studs.layers, 3);
            EXPECT_LE(c.result.worstRatio(), 1 + 1e-6) << c.result.tauFace / c.result.limitFace << ' ' << c.result.tau / c.result.tauStuds << ' ' << c.result.tauOuter / c.result.plain << ' ' << c.result.studs.layers << 'x' << c.result.studs.each << ' ' << all(c.result.failures);
        }
    // Com a borda travada, os lados saem das faces dos pilares e da borda digitada.
    f.atLimit = true;
    const auto held = foundations::sizeFooting(m, f, loads, &why);
    ASSERT_TRUE(held) << why;
    EXPECT_NEAR(held->a, 10.4 + 2 * 0.30, 0.051);
    EXPECT_NEAR(held->b, 10.4 + 2 * 0.30, 0.051);
}

TEST(Raft, LoadsOnTheRaftGoStraightToTheSoil) {
    const auto m = posts(kBuilding);
    const auto loads = loadsOf(kBuilding);
    auto f = base(FootingKind::Raft, kBuilding.size());
    f.a = f.b = 12, f.shift = f.shiftY = 5, f.h = 0.7, f.depth = 0.7;
    const auto before = foundations::designFooting(m, f, loads);
    f.added = 5e3;
    const auto after = foundations::designFooting(m, f, loads);
    ASSERT_TRUE(before.raft && after.raft);
    EXPECT_NEAR(after.peak - before.peak, 5e3, 20);
    EXPECT_NEAR(after.raft->mesh[0][0].md, before.raft->mesh[0][0].md, 1e-3 * before.raft->mesh[0][0].md);
    // Radier menor que os pilares ou sem apoio: diz por quê.
    f.a = 8;
    EXPECT_NE(all(foundations::designFooting(m, f, loads).failures).find("não cobre"), std::string::npos);
}

TEST(Strip, StiffStripFollowsStatics) {
    // Três pilares iguais, viga muito alta e solo mole: a reação é uniforme.
    const std::vector<Post> list{{0, 0, 0.4, 500e3}, {4, 0, 0.4, 500e3}, {8, 0, 0.4, 500e3}};
    const auto m = posts(list);
    auto f = base(FootingKind::Strip, 3);
    f.a = 10, f.b = 1.5, f.shift = 4, f.h = 0.40, f.beamWidth = 0.45, f.beamHeight = 1.8, f.depth = 1.8, f.subgrade = 1e6;
    const auto d = foundations::designFooting(m, f, loadsOf(list));
    ASSERT_TRUE(d.errors.empty()) << all(d.errors);
    ASSERT_TRUE(d.beam);
    const double own = d.self + d.backfill;
    EXPECT_NEAR(d.peak, (1500e3 + own) / 15, 0.02 * d.peak);
    // De cálculo: q = 1,4 · 1500 / 10 = 210 kN/m, sem o peso, que desce direto.
    const double q = 210e3;
    const auto at = [&](double x) {
        const concrete::Station* near = &d.beam->stations.front();
        for (const auto& s : d.beam->stations)
            if (std::abs(s.x - x) < std::abs(near->x - x)) near = &s;
        return near;
    };
    // No pilar do meio, a 5 m da ponta: q·5²/2 − 700·4, tracionando em cima; no da ponta, q·1²/2 embaixo.
    const double middle = q * 25 / 2 - 700e3 * 4;
    EXPECT_NEAR(at(5)->mdMin, middle, 0.03 * std::abs(middle));
    EXPECT_NEAR(at(1)->mdMax, q / 2, 0.06 * q / 2);
    // Aba: balanço de 0,75 − 0,35·0,45 m com a pressão de cálculo de 140 kPa em 10 m.
    const double arm = 0.75 - 0.35 * 0.45;
    EXPECT_NEAR(d.steel[1].md, 140e3 * arm * arm / 2 * 10, 0.02 * d.steel[1].md);
    // Uma parede sobre a viga vai direto para o solo.
    f.added = 15e3;
    const auto wall = foundations::designFooting(m, f, loadsOf(list));
    EXPECT_NEAR(wall.peak - d.peak, 15e3 / 1.5, 50);
}

TEST(Strip, SizedStripHoldsUnequalColumnsAndSideMoments) {
    const std::vector<Post> list{{0, 0, 0.3, 450e3, 0, 15e3}, {0, 4, 0.3, 900e3, 0, 0}, {0, 7, 0.3, 700e3, 0, 0}, {0, 11, 0.3, 400e3, 10e3, 0}};
    const auto m = posts(list);
    const auto loads = loadsOf(list);
    std::string why;
    const auto sized = foundations::sizeFooting(m, base(FootingKind::Strip, 4), loads, &why);
    ASSERT_TRUE(sized) << why;
    const auto d = foundations::designFooting(m, *sized, loads);
    ASSERT_TRUE(d.ok()) << all(d.errors) << all(d.failures);
    const auto plan = foundations::layoutOf(m, *sized);
    EXPECT_FALSE(plan.alongX);
    ASSERT_EQ(plan.pillars.size(), 4u);
    EXPECT_LE(plan.from, -0.15 - 0.30 + 1e-6);
    EXPECT_GE(plan.to, 11.15 + 0.30 - 1e-6);
    EXPECT_LE(d.peak, 200e3 * (1 + 1e-6));
    EXPECT_GE(sized->h, (sized->a - sized->beamWidth) / 3 - 1e-6);  // aba rígida
    // Metade da base não basta: encurtando, a tensão passa e o motivo aparece.
    auto narrow = *sized;
    narrow.a = sized->a / 2 + 0.10;
    EXPECT_NE(all(foundations::designFooting(m, narrow, loads).failures).find("Tensão no solo"), std::string::npos);
    // Pilares fora do alinhamento não formam uma sapata corrida.
    auto bent = posts({{0, 0, 0.3, 1}, {4, 0, 0.3, 1}, {4, 4, 0.3, 1}});
    EXPECT_NE(foundations::layoutOf(bent, base(FootingKind::Strip, 3)).error.find("alinhados"), std::string::npos);
}

TEST(Raft, FileKeepsTheColumnsAndEachColumnHasOneFoundation) {
    persistence::Project project;
    project.model = posts(kBuilding);
    auto f = base(FootingKind::Raft, kBuilding.size());
    f.id = 0, f.a = f.b = 12, f.shift = 5, f.shiftY = 5.05, f.h = 0.7, f.added = 3e3, f.atLimit = true;
    int id = 0;
    ASSERT_FALSE(project.model.putFooting(f, &id));
    const std::string text = persistence::toJson(project);
    EXPECT_NE(text.find("\"14.0\""), std::string::npos);
    EXPECT_EQ(persistence::fromJson(text).model.footings().at(id), project.model.footings().at(id));
    // O pilar do meio já está no radier: não aceita outra fundação.
    Footing own;
    own.node = 9, own.material = 1;
    EXPECT_TRUE(project.model.putFooting(own).has_value());
    EXPECT_EQ(project.model.footingUnder(9), id);
    EXPECT_EQ(project.model.footingAt(9), 0);
    EXPECT_TRUE(foundations::freeNodes(project.model).empty());
    EXPECT_TRUE(foundations::groundSpans(project.model, {}).empty());  // não há baldrame a criar dentro dele
    auto twice = f;
    twice.others.push_back(3);
    EXPECT_TRUE(project.model.putFooting(twice).has_value());
    auto alone = base(FootingKind::Strip, 1);
    alone.id = 0;
    EXPECT_TRUE(posts(kBuilding).putFooting(alone).has_value());
}
