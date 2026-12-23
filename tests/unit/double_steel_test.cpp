// Armadura dupla e armadura de suspensão nas vigas (NBR 6118:2023, 14.6.4.3 e 18.3.6).
#include "core/concrete/Design.h"
#include "core/concrete/Formulas.h"
#include "core/concrete/Section.h"
#include "core/concrete/Takeoff.h"
#include "core/materials/Presets.h"
#include "core/solver/Solver.h"
#include "core/solver/Spatial.h"
#include "persistence/ProjectSerializer.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>

using namespace viga;
namespace rc = viga::concrete;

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
// Vigas contínuas de 20 cm com vãos iguais e carga distribuída.
model::StructuralModel beam(int spans, double L, double h, double q) {
    model::StructuralModel m;
    const int c25 = preset(m, "C25"), section = rectangle(m, 0.20, h);
    EXPECT_FALSE(m.addNodeAt(0, 0, false));
    EXPECT_FALSE(m.setSupport(1, model::kPinned));
    model::Load load{0, model::LoadType::Distributed, -q};
    for (int i = 1; i <= spans; ++i) {
        EXPECT_FALSE(m.addNodeAt(L * i, 0, false));
        EXPECT_FALSE(m.addElement(i, i + 1));
        EXPECT_FALSE(m.assign({i}, c25, section));
        EXPECT_FALSE(m.setSupport(i + 1, model::kRoller));
        load.segments.push_back({i, 0, L});
    }
    EXPECT_FALSE(m.addLoad(load, {0, 0}, {L * spans, 0}));
    return m;
}
rc::Design detail(const model::StructuralModel& m, rc::Params params = {}) {
    rc::BeamDetail wanted;
    wanted.params = params;
    for (const auto& [id, e] : m.elements()) wanted.elements.push_back(id);
    const auto analysis = solver::analyze(m, solver::Options{});
    EXPECT_TRUE(analysis.results);
    return rc::design(m, *analysis.results, wanted);
}
bool mentions(const std::vector<std::string>& list, const char* piece) {
    return std::any_of(list.begin(), list.end(),
                       [&](const std::string& text) { return text.find(piece) != std::string::npos; });
}
void expectCovered(const rc::Design& d) {
    ASSERT_TRUE(d.ok()) << (d.errors.empty() ? d.failures.front() : d.errors.front());
    for (const auto& s : d.stations) {
        ASSERT_GE(s.steelBottom, std::max(s.requiredBottom, s.pressedBottom) - 1e-9) << "x = " << s.x;
        ASSERT_GE(s.steelTop, std::max(s.requiredTop, s.pressedTop) - 1e-9) << "x = " << s.x;
        ASSERT_LE(s.momentRatio(), 1 + 1e-6) << "x = " << s.x;
    }
}
}

TEST(DoubleSteel, MatchesTheClosedFormOfTheNorm) {
    rc::Params p;  // C25, CA-50
    const double bw = 0.20, d = 0.55, dc = 0.04;
    // x = 0,45d: Md,lim = 0,251·b·d²·fcd, e o resto num binário de aço, os dois a fyd.
    const double limit = 0.85 * 0.8 * 0.45 * (1 - 0.4 * 0.45) * bw * d * d * p.fck / 1.4;
    const double fyd = 500e6 / 1.15, md = 1.4 * limit;
    const auto steel = rc::requiredDouble(p, bw, d, dc, md);
    const double extra = (md - limit) / (d - dc) / fyd;
    EXPECT_NEAR(steel.compression, extra, 1e-9);
    EXPECT_NEAR(steel.tension, limit / (0.82 * d) / fyd + extra, 1e-9);
    EXPECT_NEAR(rc::resistingDouble(p, bw, d, steel.tension, dc, steel.compression), md, 1e-3 * md);
    // Abaixo do limite, a simples basta.
    EXPECT_DOUBLE_EQ(rc::requiredDouble(p, bw, d, dc, 0.9 * limit).compression, 0);
    EXPECT_NEAR(rc::requiredDouble(p, bw, d, dc, 0.9 * limit).tension, rc::requiredSteel(p, bw, d, 0.9 * limit), 1e-12);
    // Viga baixa com o aço comprimido longe da face: ele não chega a escoar.
    const double low = 0.20, far = 0.06, x = 0.45 * low;
    const double stress = 210e9 * 0.0035 * (x - far) / x;
    ASSERT_LT(stress, fyd);
    EXPECT_NEAR(rc::compressedStress(p, x, far), stress, 1);
    const double small = 0.85 * 0.36 * 0.82 * bw * low * low * p.fck / 1.4;
    EXPECT_NEAR(rc::requiredDouble(p, bw, low, far, 1.2 * small).compression, 0.2 * small / (low - far) / stress, 1e-9);
    // Seção T: a mesa aumenta o momento limite, e o equilíbrio fecha do mesmo jeito.
    const rc::Flange flange{0.60, 0.08};
    const double tee = rc::resistingMoment(p, bw, d, 1.0, flange);
    EXPECT_GT(tee, 1.5 * limit);
    const auto wide = rc::requiredDouble(p, bw, d, dc, 1.25 * tee, flange);
    EXPECT_NEAR(rc::resistingDouble(p, bw, d, wide.tension, dc, wide.compression, flange), 1.25 * tee, 1e-3 * tee);
}

TEST(DoubleSteel, AgreesWithTheFibreSection) {
    // A mesma seção pelo cálculo dos pilares, que integra as deformações.
    rc::Params p;
    const double bw = 0.20, h = 0.60, d = 0.55, dc = 0.05;
    const double md = 1.4 * rc::resistingMoment(p, bw, d, 1.0);
    const auto steel = rc::requiredDouble(p, bw, d, dc, md);
    rc::Section2d section;
    section.outline = {{-bw / 2, -h / 2}, {bw / 2, -h / 2}, {bw / 2, h / 2}, {-bw / 2, h / 2}};
    section.bars = {{0, h / 2 - d, steel.tension}, {0, h / 2 - dc, steel.compression}};
    const auto limits = rc::interaction(p, section, 0, 2);
    ASSERT_FALSE(limits.empty());
    EXPECT_NEAR(std::abs(limits[0][0]) / md, 1, 0.03);
}

TEST(DoubleSteel, BeamBeyondTheLimitGetsSteelOnBothSides) {
    const auto m = beam(1, 6, 0.50, 40e3);
    rc::Params params;
    params.doubleSteel = false;
    const auto refused = detail(m, params);
    ASSERT_FALSE(refused.ok());
    EXPECT_TRUE(mentions(refused.failures, "permita armadura dupla"));
    const auto d = detail(m);
    expectCovered(d);
    EXPECT_TRUE(d.doubled());
    EXPECT_GT(d.pressedTop, 0);
    EXPECT_DOUBLE_EQ(d.pressedBottom, 0);
    EXPECT_TRUE(mentions(d.notes, "Armadura dupla"));
    // Refeito à mão no meio do vão, com as alturas do próprio detalhamento.
    const auto& s = d.at(3);
    const double md = 1.4 * 40e3 * 36 / 8, fyd = 500e6 / 1.15;
    EXPECT_NEAR(s.md, md, 1);
    double top = 0, edge = 0;
    for (const auto* bar : d.barsAt(3))
        if (bar->face == rc::Face::Top) top += rc::barArea(bar->diameter), edge += rc::barArea(bar->diameter) * (0.5 - bar->height);
    edge /= top;
    const double limit = 0.85 * 0.36 * 0.82 * 0.20 * d.d * d.d * 25e6 / 1.4;
    EXPECT_NEAR(s.pressedTop, (md - limit) / (d.d - edge) / fyd, 0.03 * s.pressedTop);
    EXPECT_GE(top, s.pressedTop);
    // Estribos seguram as barras comprimidas: 12φ, e φt de pelo menos φ/4.
    for (const auto& z : d.zones)
        if (z.x0 < 3 && z.x1 > 3) EXPECT_LE(z.spacing, 12 * d.phiTop + 1e-9);
    EXPECT_GE(d.phiStirrup, d.phiTop / 4 - 1e-9);
    // Fora da zona pedida, a armadura comprimida acaba e o detalhamento segue o normal.
    EXPECT_DOUBLE_EQ(d.at(0.3).pressedTop, 0);
}

TEST(DoubleSteel, NegativeMomentPressesTheBottomFace) {
    const auto m = beam(2, 6, 0.50, 45e3);
    const auto d = detail(m);
    expectCovered(d);
    EXPECT_GT(d.pressedBottom, 0);
    EXPECT_GT(d.at(6).pressedBottom, 0);
    // Uma viga folgada não muda em nada com a opção.
    const auto light = beam(2, 6, 0.50, 15e3);
    rc::Params without;
    without.doubleSteel = false;
    const auto a = detail(light), b = detail(light, without);
    EXPECT_FALSE(a.doubled());
    EXPECT_DOUBLE_EQ(a.steelMass, b.steelMass);
    EXPECT_DOUBLE_EQ(a.stirrupMass, b.stirrupMass);
}

TEST(DoubleSteel, EveryLoadUpToTheRefusalIsCovered) {
    // Da armadura simples à recusa, sem pontos descobertos nem saltos para "atende".
    bool doubled = false, refused = false;
    for (double q = 20e3; q <= 110e3; q += 5e3) {
        const auto d = detail(beam(2, 5, 0.45, q));
        if (d.ok()) {
            EXPECT_FALSE(refused) << q;
            expectCovered(d);
            doubled = doubled || d.doubled();
        } else {
            refused = true;
        }
    }
    EXPECT_TRUE(doubled);
    EXPECT_TRUE(refused);
}

namespace {
// Viga principal de 6 m (15x60) entre pilares, e uma secundária (h2) que sai do meio dela
// e termina num apoio a 4 m, com carga q. both: outra igual do lado oposto.
struct Crossing {
    model::StructuralModel m;
    std::vector<int> main{1, 2}, secondary{3};
    Crossing(double h2, double q, bool both, bool column = false) {
        const int c25 = preset(m, "C25"), s1 = rectangle(m, 0.20, 0.60), s2 = rectangle(m, 0.20, h2);
        for (const model::Point3 p : {model::Point3{0, 0, 3}, {3, 0, 3}, {6, 0, 3}, {3, 4, 3}, {3, -4, 3}, {3, 0, 0}})
            EXPECT_FALSE(m.addNode3d(p, false));
        EXPECT_FALSE(m.addElement(1, 2));
        EXPECT_FALSE(m.addElement(2, 3));
        EXPECT_FALSE(m.addElement(2, 4));
        if (both) EXPECT_FALSE(m.addElement(2, 5));
        EXPECT_FALSE(m.assign({1, 2}, c25, s1));
        EXPECT_FALSE(m.assign({3}, c25, s2));
        if (both) EXPECT_FALSE(m.assign({4}, c25, s2));
        for (int node : {1, 3, 4}) EXPECT_FALSE(m.setSupport(node, model::kFixed3d));
        if (both) EXPECT_FALSE(m.setSupport(5, model::kFixed3d));
        if (column) {
            EXPECT_FALSE(m.addElement(6, 2));
            EXPECT_FALSE(m.assign({both ? 5 : 4}, c25, s1));
            EXPECT_FALSE(m.setSupport(6, model::kFixed3d));
        }
        // Secundárias biarticuladas: a reação é qL/2.
        for (int id = 3; id <= (both ? 4 : 3); ++id) {
            EXPECT_FALSE(m.setReleases({id}, model::kReleaseMoment, model::kReleaseMoment));
            model::Load load{0, model::LoadType::Distributed, -q};
            EXPECT_FALSE(m.addLoadOnElement(load, id, 0, 4));
        }
    }
    rc::Design design(std::vector<int> elements, rc::Params params = {}) const {
        const auto analysis = solver::analyzeSpatial(m);
        EXPECT_TRUE(analysis.results) << (analysis.errors.empty() ? "" : analysis.errors.front());
        rc::BeamDetail wanted;
        wanted.elements = elements, wanted.params = params;
        return rc::design(m, *analysis.results, wanted);
    }
};
}

TEST(Suspension, CarriedBeamHangsFromTheMainOne) {
    const double q = 25e3;
    const Crossing one(0.40, q, false);
    rc::Params params;
    params.phiStirrup = 0.0063;
    const auto d = one.design(one.main, params);
    ASSERT_TRUE(d.ok()) << (d.errors.empty() ? d.failures.front() : d.errors.front());
    ASSERT_EQ(d.hangings.size(), 1u);
    const auto& h = d.hangings.front();
    const double force = 1.4 * q * 4 / 2;
    EXPECT_NEAR(h.x, 3, 1e-9);
    EXPECT_EQ(h.carried, std::vector<int>{3});
    EXPECT_NEAR(h.force, force, 1e-3 * force);
    EXPECT_NEAR(h.ratio, 0.40 / 0.60, 1e-9);
    // As = Rd·(h1/h2)/fywd, com fywd até 435 MPa; metade para cada lado, em 0,60 m.
    const double area = force * (0.40 / 0.60) / std::min(500e6 / 1.15, 435e6);
    EXPECT_NEAR(h.area, area, 1e-3 * area);
    EXPECT_EQ(h.count % 2, 0);
    EXPECT_GE(h.count * d.legs * rc::barArea(0.0063), h.area);
    EXPECT_LT((h.count - 2) * d.legs * rc::barArea(0.0063), h.area);
    EXPECT_NEAR(h.x1 - h.x0, 0.60, 1e-9);
    // A secundária se apoia: nela não há suspensão.
    EXPECT_TRUE(one.design(one.secondary).hangings.empty());
    // Duas secundárias dobram a força; o aço a mais entra na massa.
    const Crossing two(0.40, q, true);
    const auto twice = two.design(two.main, params);
    ASSERT_EQ(twice.hangings.size(), 1u);
    EXPECT_NEAR(twice.hangings.front().force, 2 * force, 2e-3 * force);
    EXPECT_EQ(twice.hangings.front().carried.size(), 2u);
    // Mais alta que a principal, a relação para em 1.
    EXPECT_DOUBLE_EQ(Crossing(0.70, q, false).design({1, 2}, params).hangings.front().ratio, 1);
}

TEST(Suspension, NoneOverAColumnAndTheSteelIsCounted) {
    const Crossing held(0.40, 25e3, false, true);
    EXPECT_TRUE(held.design(held.main).hangings.empty());
    const Crossing one(0.40, 25e3, false);
    const auto d = one.design(one.main);
    double plain = 0;
    for (const auto& z : d.zones) plain += (z.x1 - z.x0) / z.spacing;
    // Massa por estribo igual nos dois grupos.
    const double each = d.stirrupMass / (d.stirrupCount + d.hangings.front().count);
    const double length = 2 * (0.20 - 0.06 + 0.60 - 0.06) + 2 * std::max(10 * d.phiStirrup, 0.07);
    EXPECT_NEAR(each, d.legs / 2 * length * rc::barMass(d.phiStirrup), 1e-6);
    // Uma carga enorme não cabe no cruzamento, e o programa diz.
    const auto heavy = Crossing(0.55, 330e3, true).design({1, 2});
    EXPECT_FALSE(heavy.ok());
}

TEST(DoubleSteel, ChoiceIsSavedInTheProject) {
    persistence::Project p;
    p.model = beam(1, 6, 0.50, 40e3);
    rc::BeamDetail wanted;
    wanted.elements = {1};
    wanted.params.doubleSteel = false;
    ASSERT_FALSE(p.model.setDetail(wanted));
    const auto back = persistence::fromJson(persistence::toJson(p));
    EXPECT_FALSE(back.model.details().begin()->second.params.doubleSteel);
}
