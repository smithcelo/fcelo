// 0.29.0: ligações viga-pilar flexibilizadas, torção de compatibilidade, emendas das barras
// compridas e armadura dupla com flexão composta. Referências calculadas à mão.
#include "core/concrete/Cutting.h"
#include "core/concrete/Design.h"
#include "core/concrete/Formulas.h"
#include "core/concrete/Takeoff.h"
#include "core/materials/Presets.h"
#include "core/solver/Expanded.h"
#include "core/solver/Joints.h"
#include "core/solver/Solver.h"
#include "core/solver/Spatial.h"
#include "persistence/ProjectSerializer.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>

using namespace viga;
namespace rc = viga::concrete;
using model::Point3;
using model::StructuralModel;

namespace {
int material(StructuralModel& m, const char* piece = "C25") {
    int id = 0;
    for (const auto& item : model::presetMaterials())
        if (item.name.find(piece) != std::string::npos) EXPECT_FALSE(m.putMaterial(item, &id));
    return id;
}
int rectangle(StructuralModel& m, double b, double h) {
    int id = 0;
    const std::string name = std::to_string(std::lround(b * 100)) + "x" + std::to_string(std::lround(h * 100));
    EXPECT_FALSE(m.putSection({0, name, 0, 0, "cm2", "cm4", "rectangle", {b, h}, "cm"}, &id));
    return id;
}
int bar(StructuralModel& m, int a, int b, int stuff, int section) {
    int id = 0;
    EXPECT_FALSE(m.addElement(a, b, &id));
    EXPECT_FALSE(m.assign({id}, stuff, section));
    return id;
}
void spread(StructuralModel& m, int element, double q) {
    model::Load load{1, model::LoadType::Distributed, -q};
    for (const auto& [id, old] : m.loads()) load.id = std::max(load.id, id + 1);
    load.segments = {{element, 0, m.length(element)}};
    ASSERT_TRUE(m.insertLoad(load));
}
constexpr double kSpan = 6, kHeight = 3, kLoad = 20e3;
// Pórtico de um vão: pilares engastados embaixo, viga carregada. Barras 1 e 2 = pilares, 3 = viga.
StructuralModel portal(bool spatial, double beamWidth = 0.2, double columnWidth = 0.2) {
    StructuralModel m;
    const int c25 = material(m), beam = rectangle(m, beamWidth, 0.5), column = rectangle(m, columnWidth, 0.4);
    const auto node = [&](double x, double up) {
        if (spatial) EXPECT_FALSE(m.addNode3d({x, 1, up}, false));
        else EXPECT_FALSE(m.addNodeAt(x, up, false));
    };
    node(0, 0), node(kSpan, 0), node(0, kHeight), node(kSpan, kHeight);
    bar(m, 1, 3, c25, column), bar(m, 2, 4, c25, column);
    const int top = bar(m, 3, 4, c25, beam);
    const auto fixed = spatial ? model::kFixed3d : model::kFixed;
    EXPECT_FALSE(m.setSupport(1, fixed));
    EXPECT_FALSE(m.setSupport(2, fixed));
    spread(m, top, kLoad);
    return m;
}
// Coeficiente do pilar que trabalha no plano do pórtico, conforme a orientação dele no 3D.
double columnInertia(const StructuralModel& m, double usedB, double usedH) {
    if (!m.spatial()) return usedB * std::pow(usedH, 3) / 12;
    const auto axes = solver::localAxes(m, 1);
    const bool strong = std::abs(axes.y.x) > 0.5;
    return strong ? usedB * std::pow(0.4, 3) / 12 : usedH * std::pow(0.2, 3) / 12;
}
double worst(const solver::Analysis& a, int element) {
    double most = 0;
    if (a.spatial) {
        for (const auto& b : a.spatial->members)
            if (b.element == element)
                for (auto e : {solver::Effort::MomentY, solver::Effort::MomentZ}) {
                    const auto& s = b.effort[static_cast<std::size_t>(e)];
                    most = std::max({most, std::abs(s.max), std::abs(s.min)});
                }
    } else if (a.results) {
        for (const auto& b : a.results->pieces)
            if (b.element == element)
                most = std::max({most, std::abs(b.moment(b.s0)), std::abs(b.moment(b.s1))});
    }
    return most;
}
}

TEST(Joints, PortalMatchesHandCalculationIn2dAnd3d) {
    for (const bool spatial : {false, true}) {
        const auto m = portal(spatial);
        const double e = m.materials().begin()->second.e;
        const double beam = e * 0.2 * std::pow(0.5, 3) / 12;
        const double column = e * columnInertia(m, 0.2, 0.4);
        for (const double divisor : {0.0, 1.0, 4.0}) {
            solver::Options options;
            options.jointReduction = divisor;
            const auto a = solver::analyze(m, options);
            ASSERT_TRUE(a.results || a.spatial);
            // Pilar 4EI/l em série com a mola 4EI/l ÷ divisor; viga simétrica: 2EI/l.
            const double restraint = 4 * column / kHeight / (1 + divisor);
            const double expected = kLoad * kSpan * kSpan / 12 * restraint / (restraint + 2 * beam / kSpan);
            // As pontas da viga e o topo do pilar têm o mesmo momento.
            EXPECT_NEAR(worst(a, 1), expected, 0.02 * expected) << "3D: " << spatial << ", divisor " << divisor;
        }
    }
}

TEST(Joints, SpringValueAndWidthLimit) {
    // Viga de 20 num pilar com 60 de largura: só valem 1,5 × 20 = 30 cm.
    auto m = portal(false, 0.2, 0.6);
    solver::Options options;
    options.jointReduction = 2;
    const double e = m.materials().begin()->second.e;
    ASSERT_EQ(solver::softenJoints(m, options), 2);
    const double expected = 4 * e * (0.3 * std::pow(0.4, 3) / 12) / kHeight / 2;
    EXPECT_NEAR(m.elements().at(3).springStart, expected, 1e-6 * expected);
    EXPECT_NEAR(m.elements().at(3).springEnd, expected, 1e-6 * expected);
    EXPECT_EQ(m.elements().at(1).springEnd, 0);  // no pilar, nada
}

TEST(Joints, UserJointsAndContinuousBeamsAreKept) {
    // Dois vãos: no pilar do meio a viga continua, e só as pontas de fora recebem mola.
    StructuralModel m;
    const int c25 = material(m), beam = rectangle(m, 0.2, 0.5), column = rectangle(m, 0.2, 0.4);
    for (double x : {0.0, 5.0, 10.0}) {
        EXPECT_FALSE(m.addNode3d({x, 1, 0}, false));
        EXPECT_FALSE(m.addNode3d({x, 1, 3}, false));
    }
    for (int i : {1, 3, 5}) {
        bar(m, i, i + 1, c25, column);
        EXPECT_FALSE(m.setSupport(i, model::kFixed3d));
    }
    const int left = bar(m, 2, 4, c25, beam), right = bar(m, 4, 6, c25, beam);
    spread(m, left, 20e3), spread(m, right, 20e3);
    solver::Options options;
    options.jointReduction = 4;
    auto soft = m;
    EXPECT_EQ(solver::softenJoints(soft, options), 2);
    EXPECT_GT(soft.elements().at(left).springStart, 0);
    EXPECT_EQ(soft.elements().at(left).springEnd, 0);
    EXPECT_EQ(soft.elements().at(right).springStart, 0);
    EXPECT_GT(soft.elements().at(right).springEnd, 0);
    // A mola que o usuário definiu fica como está.
    ASSERT_FALSE(m.setSpring(left, true, 12345));
    auto kept = m;
    EXPECT_EQ(solver::softenJoints(kept, options), 1);
    EXPECT_EQ(kept.elements().at(left).springStart, 12345);
    // O cálculo não mexe no modelo e equilibra a carga.
    const auto a = solver::analyze(m, options);
    ASSERT_TRUE(a.spatial);
    EXPECT_EQ(m.elements().at(right).springEnd, 0);
    double up = 0;
    for (const auto& r : a.spatial->reactions) up += r.value[2];
    EXPECT_NEAR(up, 200e3, 1);
    // E o resultado conta o que foi feito.
    EXPECT_TRUE(std::any_of(a.spatial->notes.begin(), a.spatial->notes.end(),
                            [](const std::string& t) { return t.find("flexibilizad") != std::string::npos; }));
    // Rígidas é o padrão, e nada muda.
    auto same = m;
    EXPECT_EQ(solver::softenJoints(same, {}), 0);
}

TEST(Joints, OptionSurvivesFileAndRejectsBadValues) {
    persistence::Project project;
    project.model = portal(false);
    const std::string plain = persistence::toJson(project);
    EXPECT_EQ(plain.find("jointReduction"), std::string::npos);  // arquivo antigo não muda
    project.analysis.jointReduction = 4;
    const std::string text = persistence::toJson(project);
    EXPECT_EQ(persistence::fromJson(text).analysis.jointReduction, 4);
    for (const char* bad : {"0.5", "-1", "1000", "\"a\""}) {
        auto wrong = text;
        const auto at = wrong.find("\"jointReduction\"");
        ASSERT_NE(at, std::string::npos);
        const auto colon = wrong.find(':', at), end = wrong.find_first_of(",\n}", colon);
        wrong.replace(colon + 1, end - colon - 1, bad);
        EXPECT_THROW(persistence::fromJson(wrong), std::runtime_error) << bad;
    }
}

namespace {
// Viga principal biapoiada entre pilares com uma secundária apoiada nela; o outro lado da
// secundária vai a uma segunda viga (compatibilidade) ou fica em balanço (equilíbrio).
StructuralModel grid(bool cantilever, int* main, int* secondary) {
    StructuralModel m;
    const int c25 = material(m), beam = rectangle(m, 0.2, 0.5), column = rectangle(m, 0.3, 0.3);
    std::vector<Point3> at{{0, 0, 0}, {6, 0, 0}, {0, 4, 0}, {6, 4, 0},
                                 {0, 0, 3}, {6, 0, 3}, {0, 4, 3}, {6, 4, 3}, {3, 0, 3}, {3, 4, 3}};
    if (cantilever) at.push_back({3, 1.5, 3});
    for (const auto& p : at) EXPECT_FALSE(m.addNode3d(p, false));
    for (int i = 1; i <= 4; ++i) {
        bar(m, i, i + 4, c25, column);
        EXPECT_FALSE(m.setSupport(i, model::kFixed3d));
    }
    *main = bar(m, 5, 9, c25, beam);
    bar(m, 9, 6, c25, beam), bar(m, 7, 10, c25, beam), bar(m, 10, 8, c25, beam);
    bar(m, 5, 7, c25, beam), bar(m, 6, 8, c25, beam);
    *secondary = bar(m, 9, cantilever ? 11 : 10, c25, beam);
    spread(m, *secondary, 25e3);
    return m;
}
}

TEST(TorsionTrial, SeparatesCompatibilityFromEquilibrium) {
    int main = 0, secondary = 0;
    const auto floor = grid(false, &main, &secondary);
    const auto ok = solver::tryWithoutTorsion(floor, {});
    ASSERT_TRUE(ok.ok()) << ok.errors.front();
    EXPECT_TRUE(ok.compatible());
    EXPECT_GT(ok.sway, 1);
    // Secundária em balanço presa só na torção da principal: 25·1,5²/2 = 28,1 kN·m que não somem.
    const auto balcony = grid(true, &main, &secondary);
    const auto no = solver::tryWithoutTorsion(balcony, {});
    ASSERT_TRUE(no.ok()) << (no.errors.empty() ? "" : no.errors.front());
    EXPECT_FALSE(no.compatible());
    EXPECT_TRUE(std::count(no.needed.begin(), no.needed.end(), main));
    EXPECT_FALSE(std::count(no.needed.begin(), no.needed.end(), secondary));
    // Em 2D não há o que ensaiar.
    EXPECT_FALSE(solver::tryWithoutTorsion(portal(false), {}).ok());
}

TEST(Splices, CountMatchesHandCalculation) {
    EXPECT_EQ(rc::splicesOf(12, 1, 12), 0);
    EXPECT_EQ(rc::splicesOf(12.01, 1, 12), 1);
    EXPECT_EQ(rc::splicesOf(23, 1, 12), 1);    // 2 × 12 − 1
    EXPECT_EQ(rc::splicesOf(23.01, 1, 12), 2);
    EXPECT_EQ(rc::splicesOf(34, 1, 12), 2);    // 3 × 12 − 2
    EXPECT_EQ(rc::splicesOf(12, 1, 6), 2);     // barra comercial de 6 m: 6 + 5 + 1
}

namespace {
StructuralModel longBeam(int spans, double L, double q) {
    StructuralModel m;
    const int c25 = material(m), section = rectangle(m, 0.2, 0.5);
    EXPECT_FALSE(m.addNodeAt(0, 0, false));
    EXPECT_FALSE(m.setSupport(1, model::kPinned));
    rc::BeamDetail wanted;
    for (int i = 1; i <= spans; ++i) {
        EXPECT_FALSE(m.addNodeAt(L * i, 0, false));
        const int id = bar(m, i, i + 1, c25, section);
        EXPECT_FALSE(m.setSupport(i + 1, model::kRoller));
        spread(m, id, q);
        wanted.elements.push_back(id);
    }
    wanted.params.straightBars = true;
    int id = 0;
    EXPECT_FALSE(m.setDetail(wanted, &id));
    return m;
}
std::map<int, rc::Design> designs(const StructuralModel& m) {
    const auto a = solver::analyze(m, solver::Options{});
    EXPECT_TRUE(a.results);
    std::map<int, rc::Design> out;
    for (const auto& [id, detail] : m.details()) out[id] = rc::design(m, *a.results, detail);
    return out;
}
}

TEST(Splices, TakeoffAddsLapsAndAgreesWithBeamAndCuttingPlan) {
    const auto m = longBeam(5, 4, 20e3);  // 20 m
    const auto d = designs(m);
    const auto& beam = d.begin()->second;
    ASSERT_TRUE(beam.ok()) << (beam.failures.empty() ? "" : beam.failures.front());
    EXPECT_GT(beam.splices, 0);
    const auto t = rc::takeoff(m, d);
    double net = 0, laps = 0, metres = 0;
    for (const auto& p : t.pieces) {
        const double each = rc::barMass(p.diameter);
        net += p.quantity * p.length * each;
        if (p.length > 12) {
            // 12 m comerciais, menos de 23 m: uma emenda de 2 ℓb.
            EXPECT_EQ(p.splices, 1);
            EXPECT_GT(p.lap, 0.3);
            laps += p.quantity * p.lap * each;
        } else {
            EXPECT_EQ(p.splices, 0);
        }
        metres += p.quantity * (p.length + p.splices * p.lap);
    }
    ASSERT_GT(laps, 0);
    EXPECT_NEAR(t.lapMass, laps, 1e-6);
    EXPECT_NEAR(t.steelMass, net + laps, 1e-6);
    EXPECT_NEAR(t.steelLength, metres, 1e-6);
    EXPECT_NEAR(beam.lapMass, laps, 1e-6);
    // Os pedaços do plano de corte somam a mesma coisa (arredondados ao centímetro de cima).
    double cut = 0;
    for (const auto& g : rc::cutting(t.pieces, 12))
        for (const auto* list : {&g.bars, &g.stirrups})
            for (const auto& c : *list) cut += c.quantity * c.length / 100.0 * rc::barMass(g.diameter);
    EXPECT_GE(cut, t.steelMass - 1e-6);
    EXPECT_LE(cut, 1.02 * t.steelMass);
    // Viga curta: nenhuma emenda.
    const auto brief = longBeam(2, 4, 20e3);
    const auto t2 = rc::takeoff(brief, designs(brief));
    EXPECT_EQ(t2.lapMass, 0);
}

TEST(DoubleSteel, WorksWithLateralMoment) {
    // Balanço de 3 m, 20x50, com carga vertical grande e um pouco de força lateral.
    const auto build = [](double q, double side) {
        StructuralModel m;
        const int c25 = material(m), section = rectangle(m, 0.2, 0.5);
        EXPECT_FALSE(m.addNode3d({0, 0, 0}, false));
        EXPECT_FALSE(m.addNode3d({3, 0, 0}, false));
        const int id = bar(m, 1, 2, c25, section);
        EXPECT_FALSE(m.setSupport(1, model::kFixed3d));
        spread(m, id, q);
        model::Load push{0, model::LoadType::PointForce, side};
        push.direction = model::LoadDirection::Depth;
        EXPECT_FALSE(m.addLoadOnNode(push, 2));
        return m;
    };
    const auto run = [&](double q, double side, bool allowed) {
        const auto m = build(q, side);
        rc::BeamDetail wanted;
        wanted.elements = {1};
        wanted.params.doubleSteel = allowed;
        const auto a = solver::analyze(m, solver::Options{});
        EXPECT_TRUE(a.spatial);
        return rc::design(m, *a.spatial, wanted);
    };
    // MSd = 1,4·30·9/2 = 189 kN·m, acima do limite da armadura simples desta seção.
    const auto single = run(30e3, 2.5e3, false);
    EXPECT_FALSE(single.ok());
    const auto twice = run(30e3, 2.5e3, true);
    ASSERT_TRUE(twice.ok()) << (twice.failures.empty() ? "" : twice.failures.front());
    EXPECT_TRUE(twice.doubled());
    // A verificação conjunta vale em toda a viga, já com as barras comprimidas.
    double most = -1;
    for (const auto& st : twice.stations) most = std::max(most, st.combined);
    EXPECT_GT(most, 0.5);
    EXPECT_LE(most, 1 + 1e-6);
    // Estribos seguram as barras comprimidas: até 12 φ (18.4.3).
    ASSERT_FALSE(twice.zones.empty());
    EXPECT_EQ(twice.zones.front().x0, 0);  // no engaste, onde a armadura dupla trabalha
    EXPECT_LE(twice.zones.front().spacing, 12 * twice.phiBottom + 1e-9);
    // A armadura dupla não é passe livre: com momento lateral grande, continua reprovando.
    EXPECT_FALSE(run(30e3, 40e3, true).ok());
}

TEST(Shear, ZoneBoundaryAtSupportUsesTheRightStirrups) {
    // Vãos de 6 e 3 m: sobre o apoio o cortante salta, e a divisa dos estribos cai ali.
    StructuralModel m;
    const int c25 = material(m), section = rectangle(m, 0.2, 0.5);
    rc::BeamDetail wanted;
    const double at[] = {0, 6, 9, 15};
    for (int i = 0; i < 4; ++i) {
        EXPECT_FALSE(m.addNodeAt(at[i], 0, false));
        EXPECT_FALSE(m.setSupport(i + 1, i ? model::kRoller : model::kPinned));
        if (!i) continue;
        const int id = bar(m, i, i + 1, c25, section);
        spread(m, id, i == 2 ? 5e3 : 35e3);
        wanted.elements.push_back(id);
    }
    const auto a = solver::analyze(m, solver::Options{});
    ASSERT_TRUE(a.results);
    const auto d = rc::design(m, *a.results, wanted);
    ASSERT_TRUE(d.ok()) << d.failures.front();
    EXPECT_LE(d.shearRatio, 1 + 1e-6);
    // Dos dois lados de cada apoio, a estação usa o estribo do seu trecho.
    int jumps = 0;
    for (std::size_t i = 1; i < d.stations.size(); ++i) {
        const auto &left = d.stations[i - 1], &right = d.stations[i];
        if (std::abs(left.x - right.x) > 1e-9 || std::abs(left.vd - right.vd) < 1e4) continue;
        ++jumps;
        for (const auto& z : d.zones) {
            if (z.x0 < left.x - 1e-6 && z.x1 > left.x - 1e-6) EXPECT_NEAR(left.spacing, z.spacing, 1e-9) << left.x;
            if (z.x0 < right.x + 1e-6 && z.x1 > right.x + 1e-6) EXPECT_NEAR(right.spacing, z.spacing, 1e-9) << right.x;
        }
    }
    EXPECT_GE(jumps, 2);
}
