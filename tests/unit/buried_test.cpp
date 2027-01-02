// O trecho enterrado do pilar: o apoio é o topo da sapata, e não o chão.
#include "core/actions/ShedWind.h"
#include "core/building/TrussRoof.h"
#include "core/combinations/Combinations.h"
#include "core/foundations/Buried.h"
#include "core/materials/Presets.h"
#include "core/solver/Solver.h"
#include "core/steel/Bracing.h"
#include "core/steel/Member.h"
#include "persistence/ProjectSerializer.h"

#include <gtest/gtest.h>

#include <cmath>
#include <map>

using namespace viga;
using building::TrussRoofPlan;

namespace {
int concreteIn(model::StructuralModel& m) {
    for (const auto& item : model::presetMaterials())
        if (model::looksConcrete(item)) {
            int id = 0;
            EXPECT_FALSE(m.putMaterial(item, &id));
            return id;
        }
    return 0;
}
// Pilar de 4 m em balanço, 30 × 30, com 10 kN de lado e 200 kN para baixo no topo, e sapata com a base a 1 m.
struct Lone {
    model::StructuralModel m;
    int foot = 0, top = 0, column = 0, footing = 0;
    Lone() {
        EXPECT_FALSE(m.addNode3d({0, 3, 0}, false, &foot) || m.addNode3d({0, 3, 4}, false, &top) || m.addElement(foot, top, &column));
        int section = 0;
        EXPECT_FALSE(m.putSection({0, "30x30", 0, 0, "cm2", "cm4", "square", {0.30}, "cm"}, &section));
        EXPECT_FALSE(m.assign({column}, concreteIn(m), section) || m.setSupport(foot, model::kFixed3d));
        model::Load l;
        l.type = model::LoadType::PointForce, l.value = 10e3, l.direction = model::LoadDirection::X;
        EXPECT_FALSE(m.addLoadOnNode(l, top));
        l.value = -200e3, l.direction = model::LoadDirection::Y;
        EXPECT_FALSE(m.addLoadOnNode(l, top));
        model::Footing f;
        f.node = foot, f.material = m.elements().at(column).material, f.a = f.b = 1.8, f.h = 0.5, f.depth = 1;
        EXPECT_FALSE(m.putFooting(f, &footing));
    }
    std::array<double, 6> reaction() const {
        const auto r = solver::analyze(m, {});
        EXPECT_TRUE(r.spatial) << (r.errors.empty() ? "" : r.errors.front());
        return foundations::reactionAt(*r.spatial, m.footings().at(footing).node);
    }
};
}

TEST(Buried, TheStretchBelowGroundByHand) {
    Lone s;
    const auto before = s.reaction();
    EXPECT_NEAR(std::abs(before[4]), 10e3 * 4, 1);
    const auto gap = foundations::buriedGap(s.m, 0);
    ASSERT_EQ(gap.footings.size(), 1u);
    EXPECT_NEAR(gap.height, 0.50, 1e-9) << "base a 1 m, sapata de 50 cm";
    ASSERT_EQ(foundations::lowerSupports(s.m, gap), "");
    // O apoio desce 50 cm: o momento no topo da sapata passa a 10 · 4,5, e a base continua a 1 m do chão.
    const auto after = s.reaction();
    EXPECT_NEAR(after[0], before[0], 1e-3);
    EXPECT_NEAR(std::abs(after[4]), 10e3 * 4.5, 1);
    EXPECT_EQ(after[4] > 0, before[4] > 0);
    const auto& f = s.m.footings().at(s.footing);
    EXPECT_NEAR(s.m.point3d(f.node).z, -0.50, 1e-9);
    EXPECT_NEAR(f.depth, 1.00, 1e-9);
    EXPECT_FALSE(s.m.supports().count(s.foot));
    EXPECT_EQ(s.m.elements().size(), 2u);
    for (const auto& [id, e] : s.m.elements()) EXPECT_EQ(e.section, s.m.elements().at(s.column).section);
    EXPECT_TRUE(foundations::buriedGap(s.m, 0).footings.empty()) << "feito uma vez só";
    // Diferença pequena, de arredondamento da altura, não conta.
    auto near = f;
    near.depth += 0.10;
    ASSERT_FALSE(s.m.putFooting(near));
    EXPECT_TRUE(foundations::buriedGap(s.m, 0).footings.empty());
}

TEST(Buried, FittedFootingKeepsItsTopAtTheSupport) {
    Lone s;
    ASSERT_EQ(foundations::lowerSupports(s.m, foundations::buriedGap(s.m, 0)), "");
    const auto r = s.reaction();
    foundations::Loads loads;
    loads.soil.push_back({"serviço", r});
    auto more = r;
    for (double& v : more) v *= 1.4;
    loads.ultimate.push_back({"cálculo", more});
    bool slides = false;
    auto start = s.m.footings().at(s.footing);
    start.a = start.b = 0.6;
    const auto f = foundations::fitFooting(s.m, start, loads, 0.50, &slides);
    EXPECT_NEAR(f.depth, 0.50 + f.h, 1e-9);
    EXPECT_GE(f.h, foundations::kLeastHeight - 1e-9);
    const auto d = foundations::designFooting(s.m, f, loads);
    EXPECT_TRUE(d.ok()) << (d.failures.empty() ? "" : d.failures.front());
    // Uma medida menor não serve.
    auto less = f;
    less.a -= 0.10, less.b -= 0.10;
    EXPECT_FALSE(foundations::designFooting(s.m, less, loads).ok());
    // Com força de lado grande, ela cresce até o peso segurar.
    for (auto* list : {&loads.soil, &loads.ultimate})
        for (auto& c : *list) c.reaction[0] *= 5, c.reaction[2] *= 0.3, c.reaction[4] *= 0.1;
    const auto wide = foundations::fitFooting(s.m, start, loads, 0.50, &slides);
    EXPECT_TRUE(slides);
    EXPECT_GE(foundations::designFooting(s.m, wide, loads).sliding, 1.5 - 1e-6);
}

TEST(Buried, PedestalsAreFoundWhateverTheirHeight) {
    for (const auto feet : {TrussRoofPlan::Feet::Hinged, TrussRoofPlan::Feet::Fixed})
        for (double buried : {0.0, 0.60, 1.60}) {
            TrussRoofPlan p;
            p.under = TrussRoofPlan::Under::Steel, p.gablePosts = 1, p.feet = feet, p.buried = buried;
            model::StructuralModel m;
            building::TrussRoofBars bars;
            ASSERT_EQ(building::buildTrussRoof(m, p, &bars), "");
            int found = 0;
            for (const auto& [node, support] : m.supports()) {
                EXPECT_NEAR(m.point3d(node).z, -buried, 1e-9);
                const auto head = metal::pedestalHead(m, node);
                ASSERT_GT(head, 0);
                EXPECT_NEAR(m.point3d(head).z, p.pedestalUp, 1e-9);
                ++found;
            }
            EXPECT_EQ(found, 10);
            // O deslocamento do topo é comparado com a altura do pilar de aço, sem o pedestal.
            model::Load l;
            l.type = model::LoadType::PointForce, l.value = 5e3, l.direction = model::LoadDirection::X, l.action = model::Action::WindXPlus;
            const auto& e = m.elements().at(bars.columns.back());
            ASSERT_FALSE(m.addLoadOnNode(l, m.point3d(e.start).z > m.point3d(e.end).z ? e.start : e.end));
            solver::Options options;
            options.combinations.enabled = true;
            const auto drift = solver::windDrift(m, options);
            ASSERT_FALSE(drift.empty());
            EXPECT_TRUE(drift.front().steel);
            EXPECT_LT(drift.front().topLimit, 4.41 / 300);
            EXPECT_GT(drift.front().topLimit, 3.79 / 300);
        }
    // Partido no meio por uma viga no chão, continua pedestal; com viga no alto, ou alto demais, é pilar.
    TrussRoofPlan p;
    p.under = TrussRoofPlan::Under::Steel, p.buried = 0.60;
    model::StructuralModel m;
    building::TrussRoofBars bars;
    ASSERT_EQ(building::buildTrussRoof(m, p, &bars), "");
    const int support = m.supports().begin()->first;
    const auto at = m.point3d(support);
    int ground = 0, far = 0, beam = 0;
    ASSERT_FALSE(m.addNode3d({at.x, at.y, 0}, true, &ground) || m.addNode3d({at.x - 2, at.y, 0}, false, &far) || m.addElement(ground, far, &beam));
    ASSERT_FALSE(m.assign({beam}, m.elements().at(bars.pedestals.front()).material, m.elements().at(bars.pedestals.front()).section));
    const int head = metal::pedestalHead(m, support);
    ASSERT_GT(head, 0);
    int high = 0, upper = 0;
    ASSERT_FALSE(m.addNode3d({at.x - 2, at.y, p.pedestalUp}, false, &high) || m.addElement(head, high, &upper));
    ASSERT_FALSE(m.assign({upper}, m.elements().at(beam).material, m.elements().at(beam).section));
    EXPECT_EQ(metal::pedestalHead(m, support), 0);
    p.buried = 3;
    EXPECT_FALSE(building::trussRoofProblems(p).empty());
}

// O trecho enterrado não recebe vento: as cargas são as mesmas de quando o pilar nascia no chão.
TEST(Buried, WindStartsAtTheGround) {
    for (const auto under : {TrussRoofPlan::Under::Concrete, TrussRoofPlan::Under::Steel})
        for (const bool cladding : {false, true}) {
            std::map<std::array<int, 2>, double> sums[2];
            for (const double buried : {0.0, 0.60}) {
                TrussRoofPlan p;
                p.under = under, p.cladding = cladding, p.gablePosts = 1, p.buried = buried;
                model::StructuralModel m;
                ASSERT_EQ(building::buildTrussRoof(m, p), "");
                actions::WindSettings s;
                s.shed.on = true, s.shed.below = -buried;
                const auto wind = actions::computeShedWind(m, s);
                ASSERT_TRUE(wind.errors.empty()) << wind.errors.front();
                EXPECT_NEAR(wind.shape.ground, 0, 1e-9);
                actions::applyShedWind(m, wind);
                auto& sum = sums[buried > 0];
                for (const auto& [id, l] : m.loads()) {
                    if (l.origin != model::LoadOrigin::Wind && l.origin != model::LoadOrigin::WindBalance) continue;
                    auto& total = sum[{static_cast<int>(l.action), static_cast<int>(l.direction)}];
                    if (l.segments.empty()) total += l.value;
                    for (const auto& g : l.segments) {
                        total += l.value * (g.b - g.a);
                        const auto& e = m.elements().at(g.element);
                        if (m.vertical(g.element)) {
                            EXPECT_GE(m.point3d(e.start).z + g.a, -1e-6) << "nada abaixo do chão";
                        }
                    }
                }
            }
            ASSERT_FALSE(sums[0].empty());
            ASSERT_EQ(sums[0].size(), sums[1].size());
            for (const auto& [key, value] : sums[0]) EXPECT_NEAR(sums[1].at(key), value, 1e-6 * std::abs(value) + 1e-3);
        }
}

TEST(Buried, FileKeepsTheGround) {
    persistence::Project p;
    TrussRoofPlan plan;
    plan.under = TrussRoofPlan::Under::Steel, plan.buried = 0.60;
    ASSERT_EQ(building::buildTrussRoof(p.model, plan), "");
    p.wind.shed.on = true, p.wind.shed.below = -0.60;
    const auto text = persistence::toJson(p);
    EXPECT_NE(text.find("\"31.0\""), std::string::npos);
    const auto back = persistence::fromJson(text);
    EXPECT_NEAR(back.wind.shed.below, -0.60, 1e-12);
    EXPECT_TRUE(back.model == p.model);
}
