// Suporte de terça: forças que chegam da terça, parafusos em chapa fina, chapa, solda, esmagamento da alma e sugestão.
#include "core/joints/JointDesign.h"
#include "core/joints/Parts.h"
#include "core/materials/Presets.h"
#include "core/solver/Solver.h"
#include "core/steel/ColdFormed.h"
#include "persistence/ProjectSerializer.h"
#include "visualization/Solids.h"

#include <gtest/gtest.h>

#include <cmath>
#include <memory>

using namespace viga;
using namespace viga::joints;
using model::Joint;
using model::JointKind;

namespace {
// Uma viga W de 4 m, em Y, com terças de 5 m que chegam ao meio dela pelos dois lados (ou só por um). Carga para baixo positiva.
struct Roof {
    model::StructuralModel m;
    int steel = 0, centre = 0, right = 0, left = 0;
    std::shared_ptr<solver::Results3d> results;
    std::unique_ptr<Ends> ends;
    int section(const std::string& name) {
        for (const auto& s : model::presetSections())
            if (s.name == name) {
                int id = 0;
                EXPECT_FALSE(m.putSection(s, &id));
                return id;
            }
        ADD_FAILURE() << name;
        return 0;
    }
    int node(double x, double y, double z) {
        int id = 0;
        EXPECT_FALSE(m.addNode3d({x, y, z}, false, &id));
        return id;
    }
    int bar(int a, int b, int s, unsigned ra, unsigned rb) {
        int id = 0;
        EXPECT_FALSE(m.addElement(a, b, &id));
        EXPECT_FALSE(m.assign({id}, steel, s));
        EXPECT_FALSE(m.setReleases(id, ra, rb));
        return id;
    }
    Roof(const std::string& purlin, double load, bool both, bool through = false) {
        for (const auto& item : model::presetMaterials())
            if (item.name.find("A36") != std::string::npos) EXPECT_FALSE(m.putMaterial(item, &steel));
        const int rafter = section("W 200 x 26,6"), folded = section(purlin);
        const int a = node(0, 0, 3), b = node(0, 4, 3);
        centre = node(0, 2, 3);
        bar(a, centre, rafter, 0, 0), bar(centre, b, rafter, 0, 0);
        for (int n : {a, b}) EXPECT_FALSE(m.setSupport(n, model::kFixed3d));
        const auto hold = [&](double x) {
            const int n = node(x, 2, 3);
            auto s = model::kFixed3d;
            s.rz = false;
            EXPECT_FALSE(m.setSupport(n, s));
            return n;
        };
        const unsigned pin = through ? 0u : static_cast<unsigned>(model::kReleaseMoment);
        right = bar(centre, hold(5), folded, pin, 0);
        if (both) left = bar(hold(-5), centre, folded, 0, pin);
        for (int id : {right, left}) {
            if (!id) continue;
            model::Load l;
            l.type = model::LoadType::Distributed, l.value = -load;
            EXPECT_FALSE(m.addLoadOnElement(l, id, 0, 5));
        }
        const auto r = solver::analyze(m, {});
        EXPECT_TRUE(r.spatial) << (r.errors.empty() ? "" : r.errors.front());
        if (!r.spatial) return;
        results = std::make_shared<solver::Results3d>(*r.spatial);
        ends = std::make_unique<Ends>(m, std::vector<concrete::LoadCase<solver::Results3d>>{{results.get(), 1.4, "C1"}});
    }
    Joint joint() const {
        Joint j;
        j.kind = JointKind::Purlin, j.node = centre, j.bar = right, j.grade = 1, j.size = 0, j.rows = 2, j.columns = 1;
        j.pitch = 0.080, j.edge = 0.030, j.plate = 0.0063, j.weld = 0.004, j.offset = 0.010, j.minimum = false;
        return j;
    }
    JointDesign design(const Joint& j) const { return designJoint(m, j, *ends); }
};
const Check* find(const JointDesign& d, const std::string& start) {
    for (const auto& c : d.checks)
        if (c.name.starts_with(start)) return &c;
    return nullptr;
}
}

TEST(PurlinJoint, ThinSheetBoltsByHand) {
    // 12,7 mm em chapa de 2 mm: esmagamento com 0,183 t + 1,53, e rasgamento com a borda curta.
    EXPECT_NEAR(thinBearing(0.002, 400e6, 0.0127, 0.050), (0.183 * 2 + 1.53) * 0.0127 * 0.002 * 400e6 / 1.55, 1e-6);
    EXPECT_NEAR(thinBearing(0.002, 400e6, 0.0127, 0.015), 0.002 * 0.015 * 400e6 / 1.45, 1e-6);
    EXPECT_EQ(thinBearing(0.0063, 400e6, 0.0127, 0.030), bearing(0.0063, 400e6, 0.0127, 0.030)) << "chapa grossa segue a NBR 8800";
    EXPECT_NEAR(thinRupture(1e-3, 0.5, 400e6), 0.5 * 1e-3 * 400e6 / 1.65, 1e-6);
}

TEST(PurlinJoint, EndReactionBoltsPlateAndWeldByHand) {
    const Roof roof("Ue 200 x 75 x 20 x 2,00", -2000, false);  // para cima
    const auto j = roof.joint();
    const auto d = roof.design(j);
    ASSERT_TRUE(d.errors.empty()) << d.errors.front();
    const double v = 1.4 * 2000 * 5 / 2;
    const auto* flange = find(d, "Mesa da viga, flexão");
    ASSERT_TRUE(flange);
    EXPECT_NEAR(flange->demand, v, 1e-6 * v);
    const double push = flange->demand, x = 0.005 + 0.030, moment = push * x;
    // Dois parafusos a 80 mm: metade da força na vertical, e o binário na horizontal.
    const double worst = std::hypot(push / 2, moment / 0.080);
    EXPECT_NEAR(find(d, "Parafusos, corte")->demand, worst, 0.01 * worst);
    EXPECT_NEAR(find(d, "Alma da terça")->capacity, thinBearing(0.002, 400e6, 0.0127, 0.030 - 0.0142 / 2), 1);
    // Chapa de 6,3 com 130 de largura (2 × (5 + 30 + 30)), em balanço da mesa da viga.
    const double wide = 0.130, lever = 0.010 + 0.100, t = 0.0063;
    const double bend = moment / (t * wide * wide / 4 * 250e6 / 1.1) + push / (wide * t * 250e6 / 1.1);
    EXPECT_NEAR(find(d, "Suporte, flexão")->ratio, bend, 0.02 * bend);
    const double weld = push / (2 * wide) + 3 * moment / (wide * wide);
    EXPECT_NEAR(find(d, "Solda do suporte")->demand * 1000, weld, 0.02 * weld);
    EXPECT_EQ(d.bolts, 2);
    double plate = 0;
    for (const auto& part : d.parts)
        if (part.kind == Part::Kind::Plate) plate = part.mass;
    EXPECT_NEAR(plate, 7850 * wide * (lever + 0.040 + 0.030) * t, 1e-6);
    EXPECT_EQ(d.views.size(), 2u);
    EXPECT_FALSE(d.blocks.empty());
}

TEST(PurlinJoint, TwoPurlinsShareTheCleatAndBalance) {
    const Roof one("Ze 200 x 75 x 20 x 2,00", 1500, false), two("Ze 200 x 75 x 20 x 2,00", 1500, true);
    const auto a = one.design(one.joint()), b = two.design(two.joint());
    ASSERT_TRUE(a.errors.empty() && b.errors.empty());
    EXPECT_EQ(b.bolts, 2 * a.bolts);
    EXPECT_EQ(b.bars.size(), 3u);
    EXPECT_NEAR(find(b, "Alma da viga")->demand, 2 * find(a, "Alma da viga")->demand, 0.05 * find(b, "Alma da viga")->demand) << "as duas forças se somam na viga";
    EXPECT_LT(find(b, "Suporte, flexão")->ratio, find(a, "Suporte, flexão")->ratio) << "e os momentos se equilibram";
    EXPECT_NEAR(find(b, "Parafusos, corte")->demand, find(a, "Parafusos, corte")->demand, 0.05 * find(a, "Parafusos, corte")->demand);
}

TEST(PurlinJoint, SeatedPurlinCrushesTheWeb) {
    const Roof down("Ue 200 x 75 x 20 x 1,50", 3000, true), up("Ue 200 x 75 x 20 x 1,50", -3000, true);
    auto j = down.joint();
    EXPECT_FALSE(find(down.design(j), "Terça, esmagamento")) << "suspensa, não há esmagamento";
    j.seat = true;
    const auto seated = down.design(j), lifted = up.design(j);
    const auto* crush = find(seated, "Terça, esmagamento");
    ASSERT_TRUE(crush);
    model::Section s;
    s.shape = "ue", s.dimensions = {0.2, 0.075, 0.02, 0.0015};
    EXPECT_NEAR(crush->capacity, metal::cold::webCrushing(*metal::profileOf(s), {250e6, 400e6}, (0.133 - 0.010) / 2, true).value, 1);
    EXPECT_FALSE(find(seated, "Parafusos, corte")) << "a carga para baixo passa direto";
    EXPECT_FALSE(find(lifted, "Terça, esmagamento"));
    EXPECT_TRUE(find(lifted, "Parafusos, corte")) << "o arrancamento fica nos parafusos";
    // Contínua: apoio no meio da barra, com a mesa inteira da viga e o momento junto.
    const Roof through("Ue 200 x 75 x 20 x 1,50", 3000, true, true);
    auto k = through.joint();
    k.seat = true;
    const auto middle = through.design(k);
    ASSERT_TRUE(middle.errors.empty());
    EXPECT_NEAR(find(middle, "Terça, esmagamento da alma no apoio")->capacity, metal::cold::webCrushing(*metal::profileOf(s), {250e6, 400e6}, 0.133, false).value, 1);
    EXPECT_TRUE(find(middle, "Terça, esmagamento da alma com momento"));
    EXPECT_EQ(middle.bolts, 2) << "uma terça só, um grupo de parafusos";
}

TEST(PurlinJoint, ProposedOncePerNodeAndSuggestedWithinTheRules) {
    for (const char* name : {"Ue 100 x 40 x 17 x 1,50", "Ue 200 x 75 x 20 x 2,65", "Ze 150 x 60 x 20 x 2,00", "U dobrado 127 x 50 x 3,00"}) {
        Roof roof(name, -900, true);
        const auto proposed = proposeJoints(roof.m);
        ASSERT_EQ(std::count_if(proposed.begin(), proposed.end(), [](const Joint& j) { return j.kind == JointKind::Purlin; }), 1) << name;
        auto j = *std::find_if(proposed.begin(), proposed.end(), [](const Joint& q) { return q.kind == JointKind::Purlin; });
        ASSERT_TRUE(suggestJoint(roof.m, j, *roof.ends)) << name;
        const auto d = roof.design(j);
        EXPECT_TRUE(d.ok()) << name << " " << (d.failures.empty() ? "" : d.failures.front());
        ASSERT_FALSE(roof.m.putJoint(j));
        for (const auto& more : proposeJoints(roof.m)) EXPECT_NE(more.kind, JointKind::Purlin) << "já tem";
        // No desenho, a terça sobe para cima da viga: a mesa de baixo dela fica na folga do suporte.
        EXPECT_NEAR(purlinLift(roof.m, roof.right), 0.207 / 2 + j.offset + roof.m.sections().at(roof.m.elements().at(roof.right).section).dimensions[0], 1e-9);
        double low = 1e9;
        for (const auto& face : view::barSolid(roof.m, roof.right).faces)
            for (const auto& p : face.corners) low = std::min(low, p.z);
        EXPECT_NEAR(low, 3 + 0.207 / 2 + j.offset, 1e-6);
        // Arquivo: volta igual, no formato novo.
        persistence::Project p;
        p.model = roof.m;
        const auto json = persistence::toJson(p);
        EXPECT_NE(json.find("\"25.0\""), std::string::npos);
        EXPECT_TRUE(persistence::fromJson(json).model == p.model);
    }
}

TEST(PurlinJoint, WhatItDoesNotServeSaysSo) {
    Roof roof("Ue 200 x 75 x 20 x 2,00", 1000, true);
    auto j = roof.joint();
    j.bar = 1;  // a viga W
    EXPECT_FALSE(roof.design(j).errors.empty());
    j = roof.joint();
    j.node = roof.m.elements().at(roof.right).end;  // não há viga ali
    ASSERT_FALSE(roof.design(j).errors.empty());
    EXPECT_NE(roof.design(j).errors.front().find("viga"), std::string::npos);
    j = roof.joint();
    j.rows = 1, j.columns = 2;
    EXPECT_FALSE(roof.design(j).ok()) << "uma fileira só não segura a terça de pé";
    j = roof.joint();
    j.edge = 0.012;
    EXPECT_FALSE(roof.design(j).ok()) << "furo perto demais da borda";
}
