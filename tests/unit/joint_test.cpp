// Ligações metálicas: peças contra exemplos publicados, ligações do modelo e sugestões.
#include "core/combinations/Combinations.h"
#include "core/steel/Catalog.h"
#include "core/joints/Fields.h"
#include "core/joints/JointDesign.h"
#include "core/materials/Presets.h"
#include "core/solver/Solver.h"
#include "helpers/Shed.h"

#include <gtest/gtest.h>

#include <cmath>
#include <iostream>

using namespace viga;
using namespace viga::joints;
using model::Joint;
using model::JointKind;
using model::StructuralModel;

namespace {
void within(double value, double published, double percent, const char* what) {
    std::cout << "[publicado] " << what << ": " << published << " · SIGMA " << value << "\n";
    EXPECT_NEAR(value, published, percent / 100 * published) << what;
}
const BoltGrade& a325() { return boltGrades()[0]; }
}

TEST(JointParts, BoltsMatchPublishedExamples) {
    within(2 * boltShear(a325(), 0.016) / 1e3, 98.30, 0.2, "A325 16 mm, dois planos (kN)");
    within(2 * boltShear(a325(), 0.022) / 1e3, 185.78, 0.2, "A325 22 mm, dois planos (kN)");
    // As fontes de 2008 já descontavam 33% pela alavanca; em 2024 ela entra na conta da chapa.
    within(0.67 * boltTension(a325(), 0.016) / 1e3, 61.74, 0.2, "A325 16 mm, tração com 0,67 (kN)");
    within(0.67 * boltTension(a325(), 0.022) / 1e3, 116.69, 0.2, "A325 22 mm, tração com 0,67 (kN)");
    within(bearing(0.0061, 400e6, 0.016, 0.02125) / 1e3, 46.08, 0.2, "pressão de contato, alma de 6,1 mm (kN)");
    within(bearing(0.00635, 400e6, 0.022, 0.02625) / 1e3, 59.3, 0.2, "pressão de contato, cantoneira de 6,35 mm (kN)");
    within(bearing(0.011, 400e6, 0.022, 0.02525) / 1e3, 98.92, 0.3, "pressão de contato, chapa de 11 mm (kN)");
    // Quatro parafusos em linha, com excentricidade de 4 cm: 35 kN de corte direto e 28 do momento.
    std::vector<Spot> line;
    for (double y : {-0.09, -0.03, 0.03, 0.09}) line.push_back({0, y});
    within(groupForce(line, 0, 140e3, 5600) / 1e3, 44.82, 0.1, "parafuso mais carregado do grupo (kN)");
    EXPECT_LT(boltShear(a325(), 0.0286) / area(0.0286), boltShear(a325(), 0.0254) / area(0.0254)) << "acima de 1 pol o A325 é mais fraco";
}

TEST(JointParts, PlatesWeldsAndPryingMatchPublishedExamples) {
    within(blockShear(5.72e-4, 4.05e-4, 1.54e-4, 1, 250e6, 400e6) / 1e3, 109.19, 0.1, "rasgamento de cantoneira (kN)");
    within(0.6 * electrode(1) / 1.35 / 1e6, 215.5, 0.1, "tensão no metal da solda E70 (MPa)");
    EXPECT_NEAR(fillet(0.006, 485e6), 0.6 * 485e6 / 1.35 * 0.006 / std::sqrt(2.0), 1);
    const auto p = prying(52e3, 1.51e-4 * 800e6 / 1.35, 0.030, 0.035, 0.065, 0.016, 500e6);
    within(p.beta, 1.41, 0.5, "alavanca, beta");
    within(p.rigid * 1e3, 12.4, 0.6, "alavanca, espessura da chapa rígida (mm)");
    within(p.needed * 1e3, 9.54, 1, "alavanca, espessura mínima (mm)");
    // Com a chapa na espessura mínima, a força no parafuso não passa da capacidade dele.
    for (double capacity : {55e3, 60e3, 70e3, 90e3, 150e3}) {
        const auto q = prying(52e3, capacity, 0.030, 0.035, 0.065, 0.016, 500e6);
        EXPECT_LE(52e3 + q.extra(52e3, q.needed), capacity * 1.001) << capacity;
        EXPECT_LE(q.needed, q.rigid * (1 + 1e-9));
        EXPECT_NEAR(q.extra(52e3, q.rigid * 1.01), 0, 1) << "chapa rígida não faz alavanca";
    }
    EXPECT_FALSE(prying(100e3, 90e3, 0.03, 0.035, 0.065, 0.016, 500e6).bolt);
}

TEST(JointParts, BasePlatesMatchPublishedExamples) {
    // UFMG 2015: placa de 400 × 514 mm, 478,3 kN com 176,5 kN·m, 1,02 kN/cm², chumbadores a 207 mm do eixo.
    const auto a = bearingOf(478.3e3, 176.5e3, 0.514, 0.400, 0.257 - 0.050, 10.2e6);
    within(a.excentricity * 100, 36.9, 0.2, "excentricidade (cm)");
    within(a.critical * 100, 19.84, 0.5, "excentricidade crítica (cm)");
    within(a.length * 100, 18.07, 0.5, "comprimento comprimido (cm)");
    within(a.tension / 1e3, 258.96, 0.5, "tração nos chumbadores (kN)");
    // UFMG 2017: placa de 1200 × 995 mm, 250 kN com 149 kN·m.
    const auto b = bearingOf(250e3, 149e3, 1.20, 0.995, 0.50, 10.2e6);
    within(b.critical * 100, 58.73, 0.2, "excentricidade crítica da placa de 120 cm (cm)");
    within(b.length * 100, 2.483, 1.5, "comprimento comprimido (cm)");
    // Equilíbrio, em qualquer caso: forças e momentos.
    for (double n : {-200e3, -50e3, 0.0, 100e3, 400e3})
        for (double m : {20e3, 60e3, 120e3}) {
            const auto r = bearingOf(n, m, 0.50, 0.40, 0.20, 12e6);
            if (!r.fits || (r.length <= 0 && n <= 0)) continue;
            const double c = r.pressure * 0.40 * r.length;
            EXPECT_NEAR(c - r.tension, n, 1) << n << " " << m;
            EXPECT_NEAR(c * (0.25 - r.length / 2) + r.tension * 0.20, m, 1) << n << " " << m;
        }
    EXPECT_FALSE(bearingOf(5e6, 0, 0.5, 0.4, 0.2, 12e6).fits);
    EXPECT_NEAR(concreteLimit(25e6, 1, 1), 25e6 / 1.96, 1);
    EXPECT_NEAR(concreteLimit(25e6, 1, 9), 2 * 25e6 / 1.96, 1);
}

namespace {
struct Bench {
    StructuralModel m;
    int steel = 0;
    Bench() {
        for (const auto& item : model::presetMaterials())
            if (item.name.find("A572") != std::string::npos) EXPECT_FALSE(m.putMaterial(item, &steel));
    }
    int section(const std::string& name) {
        for (const auto& [id, s] : m.sections())
            if (s.name == name) return id;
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
    int bar(int a, int b, const std::string& name) {
        int id = 0;
        EXPECT_FALSE(m.addElement(a, b, &id));
        EXPECT_FALSE(m.assign({id}, steel, section(name)));
        return id;
    }
    void load(int bar, double value, double length) {
        model::Load l;
        l.type = model::LoadType::Distributed, l.value = value;
        EXPECT_FALSE(m.addLoadOnElement(l, bar, 0, length));
    }
    Ends ends(double factor = 1) const {
        const auto r = solver::analyze(m, {});
        EXPECT_TRUE(r.spatial || r.results) << (r.errors.empty() ? "" : r.errors.front());
        if (r.spatial) return Ends(m, std::vector<concrete::LoadCase<solver::Results3d>>{{&*r.spatial, factor, "C1"}});
        return Ends(m, std::vector<concrete::LoadCase<solver::Results>>{{&*r.results, factor, "C1"}});
    }
};
const Check* find(const JointDesign& d, const std::string& name) {
    for (const auto& c : d.checks)
        if (c.name == name) return &c;
    return nullptr;
}
std::string words(const JointDesign& d) {
    std::string out = d.name + " " + d.place + ": ";
    for (const auto* list : {&d.errors, &d.failures})
        for (const auto& w : *list) out += w + " ";
    return out;
}
}

// Pórtico de um vão: viga de 6 m com 30 kN/m entre dois pilares.
struct Portal : Bench {
    int left, right, beam;
    explicit Portal(bool pinned, const std::string& girder = "W 360 x 44,0", const std::string& post = "W 310 x 79,0") {
        const std::string column = post == "W 310 x 79,0" ? "HP 310 x 79,0" : post;
        const int a = node(0, 0, 0), b = node(6, 0, 0), c = node(0, 0, 4), d = node(6, 0, 4);
        left = bar(a, c, column), right = bar(b, d, column), beam = bar(c, d, girder);
        EXPECT_FALSE(m.setSupport(a, model::kFixed3d));
        EXPECT_FALSE(m.setSupport(b, model::kFixed3d));
        load(beam, -30e3, 6);
        EXPECT_TRUE(!pinned || !m.setReleases(beam, model::kReleaseMoment, model::kReleaseMoment));
    }
};

TEST(JointDesign, TabByHand) {
    Portal p(true);
    Joint j;
    j.kind = JointKind::Tab, j.node = 3, j.bar = p.beam;
    j.size = 2, j.rows = 3, j.pitch = 0.070, j.edge = 0.035, j.plate = 0.0095, j.weld = 0.006;
    const auto d = designJoint(p.m, j, p.ends());
    ASSERT_TRUE(d.errors.empty()) << words(d);
    EXPECT_TRUE(d.ok()) << words(d);
    const double v = 90e3, arm = 0.012 + 0.035, db = 0.0191;
    // Três parafusos em linha: V/3 e V·e/(2·70 mm) no de fora.
    const auto* cut = find(d, "Parafusos na alma da viga, corte");
    ASSERT_TRUE(cut);
    EXPECT_NEAR(cut->demand, std::hypot(v / 3, v * arm / (2 * 0.070)), 60);
    EXPECT_NEAR(cut->capacity, 0.4 * area(db) * 825e6 / 1.35, 1);
    const double h = 2 * 0.035 + 2 * 0.070;
    const auto* yield = find(d, "Chapa, escoamento por corte");
    ASSERT_TRUE(yield);
    EXPECT_NEAR(yield->capacity, 0.6 * h * 0.0095 * 250e6 / 1.10, 1);
    const auto* weld = find(d, "Solda da chapa no apoio (por mm)");
    ASSERT_TRUE(weld);
    EXPECT_NEAR(weld->demand, std::hypot(v / (2 * h), 3 * v * arm / (h * h)) / 1000, 1);
    EXPECT_EQ(d.bolts, 3);
    EXPECT_GT(d.mass, 1);
    EXPECT_FALSE(d.blocks.empty());
    EXPECT_EQ(d.views.size(), 2u);
}

TEST(JointDesign, AxialForceIsNotMultipliedByTheOtherBeam) {
    // Duas vigas rotuladas na alma do mesmo pilar, uma quase sem cortante e com força normal.
    Bench p;
    const int a = p.node(0, 0, 0), b = p.node(0, 0, 4), c = p.node(0, 5, 4), d = p.node(0, -5, 4), e = p.node(0, 5, 0), f = p.node(0, -5, 0);
    p.bar(a, b, "HP 310 x 79,0"), p.bar(e, c, "HP 310 x 79,0"), p.bar(f, d, "HP 310 x 79,0");
    const int light = p.bar(b, c, "W 250 x 32,7"), heavy = p.bar(d, b, "W 250 x 32,7");
    for (int id : {a, e, f}) ASSERT_FALSE(p.m.setSupport(id, model::kFixed3d));
    for (int id : {light, heavy}) ASSERT_FALSE(p.m.setReleases(id, model::kReleaseMoment, model::kReleaseMoment));
    p.load(heavy, -20e3, 5), p.load(light, -1, 5);
    model::Load push;
    push.type = model::LoadType::PointForce, push.value = 20e3, push.direction = model::LoadDirection::Depth;
    ASSERT_FALSE(p.m.addLoadOnNode(push, c));
    Joint j;
    j.kind = JointKind::Tab, j.node = b, j.bar = light, j.minimum = false, j.rows = 2, j.pitch = 0.070, j.edge = 0.035, j.plate = 0.008, j.weld = 0.005;
    const auto ends = p.ends();
    const double n = std::abs(ends.at(light, b)[0].n), v = std::abs(ends.at(heavy, b)[0].vy), h = 0.140, arm = 0.047;
    ASSERT_GT(n, 1e3);
    ASSERT_NEAR(v, 50e3, 100);
    const auto got = designJoint(p.m, j, ends);
    ASSERT_TRUE(got.errors.empty()) << words(got);
    const auto* wall = find(got, "Parede do apoio junto à solda (por mm)");
    ASSERT_TRUE(wall) << words(got);
    EXPECT_NEAR(wall->demand, (n / (2 * h) + v * std::hypot(1 / (2 * h), 3 * arm / (h * h))) / 1000, 5);
}

TEST(JointDesign, RigidEndRefusesAPinnedConnection) {
    Portal p(false);
    Joint j;
    j.kind = JointKind::Tab, j.node = 3, j.bar = p.beam;
    const auto d = designJoint(p.m, j, p.ends());
    EXPECT_FALSE(d.ok());
    EXPECT_TRUE(std::any_of(d.failures.begin(), d.failures.end(), [](const auto& f) { return f.find("engastada") != std::string::npos; }));
}

TEST(JointDesign, EndPlateBalancesTheMoment) {
    Portal p(false);
    const auto ends = p.ends();
    ASSERT_EQ(ends.at(p.beam, 3).size(), 1u);
    const double moment = std::abs(ends.at(p.beam, 3)[0].mz), n = ends.at(p.beam, 3)[0].n;
    EXPECT_GT(moment, 30e3);
    Joint j;
    j.kind = JointKind::EndPlate, j.node = 3, j.bar = p.beam;
    ASSERT_TRUE(suggestJoint(p.m, j, ends));
    const auto d = designJoint(p.m, j, ends);
    ASSERT_TRUE(d.ok()) << words(d);
    std::cout << "[chapa de topo] M " << moment / 1e3 << " kN.m: " << d.bolts << " parafusos, chapa " << j.plate * 1e3 << " mm, enrijecedor " << j.stiffener * 1e3 << ", reforço " << j.doubler * 1e3 << "\n";
    const auto* pull = find(d, "Parafusos tracionados, sem alavanca");
    ASSERT_TRUE(pull);
    EXPECT_NEAR(4 * pull->demand, moment / (0.352 - 0.0098) + n / 2, 50);
    // Mais fina, a chapa reprova; e a sugestão é a menor da lista comercial.
    auto thin = j;
    const auto& sizes = plateSizes();
    const auto at = std::find_if(sizes.begin(), sizes.end(), [&](double t) { return std::abs(t - j.plate) < 1e-9; });
    ASSERT_NE(at, sizes.end());
    thin.plate = *(at - 1);
    EXPECT_FALSE(j.plate > 0.0095 + 1e-9 && designJoint(p.m, thin, ends).ok());
    // Na alma do pilar não há como.
    ASSERT_FALSE(p.m.setRoll(p.left, std::acos(-1.0) / 2));
    EXPECT_FALSE(designJoint(p.m, j, p.ends()).errors.empty());
}

TEST(JointDesign, WebTakesWhatTheFlangesCannot) {
    // Momento entre o das mesas sozinhas e o plástico da seção: a alma e a solda dela levam a diferença.
    Portal p(false, "W 250 x 32,7", "HP 310 x 79,0");
    const double lever = 0.258 - 0.0091, flanges = 0.146 * 0.0091 * 345e6 / 1.10 * lever;
    const double one = std::abs(p.ends().at(p.beam, 3)[0].mz), k = 1.03 * flanges / one;
    const auto ends = p.ends(k);
    Joint j;
    j.kind = JointKind::EndPlate, j.node = 3, j.bar = p.beam;
    ASSERT_TRUE(suggestJoint(p.m, j, ends)) << words(designJoint(p.m, j, ends));
    const auto d = designJoint(p.m, j, ends);
    const auto* beam = find(d, "Viga junto à chapa, momento nas mesas e na alma");
    ASSERT_TRUE(beam);
    EXPECT_GT(beam->demand, flanges);
    EXPECT_GT(beam->capacity, 1.1 * flanges);
    EXPECT_LT(beam->capacity, 1.02 * 428.5e-6 * 345e6 / 1.10) << "nunca mais que o momento plástico do perfil";
    const auto* weld = find(d, "Solda da alma (por mm)");
    ASSERT_TRUE(weld);
    EXPECT_GT(weld->demand, std::abs(ends.at(p.beam, 3)[0].vy) / (2 * 0.23) / 1000) << "mais que só o cortante";
}

TEST(JointDesign, SlopedBeamIsCutToThePlaneOfThePlate) {
    const auto portal = [](double degrees) {
        Bench p;
        const double rise = 6 * std::tan(degrees * std::acos(-1.0) / 180);
        const int a = p.node(0, 0, 0), b = p.node(6, 0, 0), c = p.node(0, 0, 4), d = p.node(6, 0, 4 + rise);
        p.bar(a, c, "HP 310 x 79,0"), p.bar(b, d, "HP 310 x 79,0");
        const int beam = p.bar(c, d, "W 360 x 44,0");
        EXPECT_FALSE(p.m.setSupport(a, model::kFixed3d));
        EXPECT_FALSE(p.m.setSupport(b, model::kFixed3d));
        p.load(beam, -20e3, 6);
        return std::pair{std::move(p), beam};
    };
    const auto [p, beam] = portal(15);
    const auto ends = p.ends();
    ASSERT_EQ(ends.at(beam, 3).size(), 1u);
    const auto e = ends.at(beam, 3)[0];
    Joint j;
    j.kind = JointKind::EndPlate, j.node = 3, j.bar = beam;
    ASSERT_TRUE(suggestJoint(p.m, j, ends));
    const auto d = designJoint(p.m, j, ends);
    ASSERT_TRUE(d.ok()) << words(d);
    const double c = std::cos(std::acos(-1.0) / 12), s = std::sin(std::acos(-1.0) / 12);
    const auto* pull = find(d, "Parafusos tracionados, sem alavanca");
    ASSERT_TRUE(pull);
    EXPECT_NEAR(4 * pull->demand, std::abs(e.mz) / (0.352 - 0.0098) + (e.n * c + std::abs(e.vy) * s) / 2, 50);
    // Chapa encostada na mesa do pilar, de pé, com a altura do corte inclinado da viga.
    ASSERT_FALSE(d.blocks.empty());
    double low = 1e9, high = -1e9;
    for (const auto& q : d.blocks[0].outline) {
        low = std::min(low, q.z), high = std::max(high, q.z);
        EXPECT_TRUE(std::abs(q.x - 0.1495) < 1e-3 || std::abs(q.x - 0.1495 - j.plate) < 1e-3) << q.x;
    }
    EXPECT_NEAR(high - low, 0.352 / c + 2 * (j.offset + j.edge), 1e-6);
    EXPECT_NEAR((high + low) / 2, 4 + 0.1495 * s / c, 1e-3);
    // Acima de 30° a conta não vale, e o programa recusa.
    const auto [steep, bar] = portal(35);
    auto k = j;
    k.bar = bar;
    EXPECT_FALSE(designJoint(steep.m, k, steep.ends()).errors.empty());
}

TEST(JointDesign, WebOfTheColumnIsReinforcedWhenItIsThin) {
    Portal p(false, "W 460 x 52,0", "W 310 x 38,7");
    const auto ends = p.ends(2.0);
    Joint j;
    j.kind = JointKind::EndPlate, j.node = 3, j.bar = p.beam;
    ASSERT_TRUE(suggestJoint(p.m, j, ends));
    const auto d = designJoint(p.m, j, ends);
    EXPECT_TRUE(d.ok()) << words(d);
    EXPECT_GT(j.stiffener + j.doubler, 0) << "a mesa e a alma do W 310 x 38,7 não aguentam sozinhas";
    auto bare = j;
    bare.stiffener = bare.doubler = 0;
    EXPECT_FALSE(designJoint(p.m, bare, ends).ok());
}

TEST(JointDesign, NearestIsShownWhenNothingFits) {
    Portal p(false, "W 460 x 52,0", "W 310 x 38,7");
    const auto ends = p.ends(4.0);
    Joint j;
    j.kind = JointKind::EndPlate, j.node = 3, j.bar = p.beam;
    const auto before = designJoint(p.m, j, ends);
    EXPECT_FALSE(suggestJoint(p.m, j, ends));
    const auto d = designJoint(p.m, j, ends);
    EXPECT_FALSE(d.ok());
    EXPECT_LT(d.ratio, before.ratio) << "fica a que chega mais perto, e não a de partida";
    EXPECT_GT(d.ratio, 1);
}

TEST(JointDesign, BasesFixedAndPinned) {
    Portal p(false);
    const auto ends = p.ends();
    Joint j;
    j.kind = JointKind::Base, j.node = 1, j.bar = p.left, j.outside = true;
    ASSERT_TRUE(suggestJoint(p.m, j, ends));
    auto d = designJoint(p.m, j, ends);
    ASSERT_TRUE(d.ok()) << words(d);
    std::cout << "[base] placa " << j.width * 1e3 << " x " << j.height * 1e3 << " x " << j.plate * 1e3 << ", " << j.anchors << " chumbadores\n";
    EXPECT_TRUE(find(d, "Concreto sob a placa"));
    EXPECT_EQ(d.bolts, j.anchors);
    // Bloco menor que a placa, fck baixo, sem apoio.
    auto k = j;
    k.blockX = 0.2;
    EXPECT_FALSE(designJoint(p.m, k, ends).ok());
    k = j, k.kind = JointKind::Base, k.node = 3;
    EXPECT_FALSE(designJoint(p.m, k, ends).errors.empty());
    // Arrancamento puro: dois chumbadores no eixo.
    Bench b;
    const int foot = b.node(0, 0, 0), top = b.node(0, 0, 3), post = b.bar(foot, top, "W 200 x 35,9");
    ASSERT_FALSE(b.m.setSupport(foot, model::kFixed3d));
    model::Load up;
    up.value = 60e3;
    ASSERT_FALSE(b.m.addLoadOnNode(up, top));
    Joint q;
    q.kind = JointKind::Base, q.node = foot, q.bar = post, q.outside = false;
    const auto lifted = b.ends();
    ASSERT_TRUE(suggestJoint(b.m, q, lifted)) << words(designJoint(b.m, q, lifted));
    d = designJoint(b.m, q, lifted);
    EXPECT_TRUE(d.ok()) << words(d);
    const auto* anchor = find(d, "Chumbadores, tração");
    ASSERT_TRUE(anchor);
    EXPECT_NEAR(anchor->demand, 60e3 / q.anchors, 1);
}

TEST(JointDesign, SpliceCarriesMomentInTheFlanges) {
    Bench b;
    const int a = b.node(0, 0, 0), c = b.node(3, 0, 0), e = b.node(8, 0, 0);
    const int left = b.bar(a, c, "W 410 x 53,0"), right = b.bar(c, e, "W 410 x 53,0");
    ASSERT_FALSE(b.m.setSupport(a, model::kFixed3d));
    ASSERT_FALSE(b.m.setSupport(e, model::kFixed3d));
    b.load(left, -40e3, 3), b.load(right, -40e3, 5);
    const auto ends = b.ends();
    Joint j;
    j.kind = JointKind::Splice, j.node = c, j.bar = left;
    ASSERT_TRUE(suggestJoint(b.m, j, ends));
    const auto d = designJoint(b.m, j, ends);
    ASSERT_TRUE(d.ok()) << words(d);
    const double moment = std::abs(ends.at(left, c)[0].mz);
    EXPECT_NEAR(moment, std::abs(ends.at(right, c)[0].mz), 1);
    const auto* bolts = find(d, "Parafusos das mesas, corte");
    ASSERT_TRUE(bolts);
    EXPECT_NEAR(bolts->demand * 2 * j.rows, moment / (0.403 - 0.0109) + std::abs(ends.at(left, c)[0].n) / 2, 50);
    EXPECT_EQ(d.bolts, 8 * j.rows + 2 * j.webRows);
    // Sem outra barra em linha não há emenda.
    j.node = a, j.bar = left;
    EXPECT_FALSE(designJoint(b.m, j, ends).errors.empty());
}

TEST(JointDesign, BeamOnBeamIsCoped) {
    Bench b;
    const int a = b.node(0, 0, 3), mid = b.node(3, 0, 3), c = b.node(6, 0, 3), far = b.node(3, 5, 3);
    b.bar(a, mid, "W 410 x 53,0"), b.bar(mid, c, "W 410 x 53,0");
    const int beam = b.bar(mid, far, "W 310 x 28,3");
    for (int node : {a, c, far}) ASSERT_FALSE(b.m.setSupport(node, model::kFixed3d));
    ASSERT_FALSE(b.m.setReleases(beam, model::kReleaseMoment, 0));
    b.load(beam, -15e3, 5);
    const auto ends = b.ends();
    for (const auto kind : {JointKind::Tab, JointKind::Cleats}) {
        Joint j;
        j.kind = kind, j.node = mid, j.bar = beam;
        ASSERT_TRUE(suggestJoint(b.m, j, ends)) << static_cast<int>(kind) << words(designJoint(b.m, j, ends));
        const auto d = designJoint(b.m, j, ends);
        EXPECT_TRUE(d.ok()) << words(d);
        EXPECT_TRUE(find(d, "Viga recortada, flexão")) << "as mesas de cima ficam no mesmo nível";
    }
}

TEST(JointDesign, ShedGetsEveryConnectionAndTheyHold) {
    tests::Shed shed;
    auto project = shed.build();
    const auto all = solver::analyzeCombinations(project.model, project.analysis);
    std::vector<concrete::LoadCase<solver::Results3d>> cases;
    for (int i : all.ultimate()) cases.push_back({&*all.analyses[static_cast<std::size_t>(i)].spatial, 1, all.list[static_cast<std::size_t>(i)].name()});
    const Ends ends(project.model, cases);
    const auto wanted = proposeJoints(project.model);
    std::map<JointKind, int> count;
    for (const auto& j : wanted) ++count[j.kind];
    EXPECT_EQ(count[JointKind::Base], 8);
    EXPECT_EQ(count[JointKind::EndPlate], 12) << "oito joelhos e quatro cumeeiras";
    EXPECT_EQ(count[JointKind::Tab], 42) << "as duas pontas de cada terça e viga de beiral";
    EXPECT_EQ(count[JointKind::Gusset], 8);
    auto m = project.model;
    int held = 0;
    for (auto j : wanted) {
        const bool found = suggestJoint(m, j, ends);
        EXPECT_FALSE(m.putJoint(j));
        const auto d = designJoint(m, j, ends);
        held += found && d.ok();
        EXPECT_TRUE(found && d.ok()) << words(d);
        // Nenhuma chapa desproporcional: o gusset fica junto ao nó.
        for (const auto& b : d.blocks)
            for (const auto& q : b.outline) {
                const auto at = m.point3d(j.node);
                EXPECT_LT(std::hypot(std::hypot(q.x - at.x, q.y - at.y), q.z - at.z), 0.8) << d.name << " " << d.place;
                if (j.kind == JointKind::Gusset && m.supports().count(j.node)) EXPECT_GT(q.z, at.z) << "o gusset não entra na placa de base";
            }
    }
    std::cout << "[galpão] " << held << " de " << wanted.size() << " ligações atendem\n";
    EXPECT_TRUE(proposeJoints(m).empty()) << "não repete as que já existem";
    // Vão e volta pelo arquivo; e a análise não depende delas.
    project.model = m;
    const auto text = persistence::toJson(project);
    EXPECT_NE(text.find("\"20.0\""), std::string::npos);
    EXPECT_TRUE(persistence::fromJson(text).model == m);
    EXPECT_TRUE(m.sameAnalysis(shed.m));
    // Sai a barra, sai a ligação; dividir a barra mantém a da outra ponta.
    const auto before = m.joints().size();
    const int column = shed.columns[0], foot = m.elements().at(column).start;
    ASSERT_FALSE(m.addNode3d({0, 0, 3}, true));
    EXPECT_EQ(m.joints().size(), before);
    for (const auto& [id, j] : m.joints())
        EXPECT_TRUE(!j.bar || m.elements().at(j.bar).start == j.node || m.elements().at(j.bar).end == j.node) << id;
    m.remove({}, {column}, {});
    EXPECT_EQ(m.joints().size(), before - 1);
    EXPECT_TRUE(std::none_of(m.joints().begin(), m.joints().end(), [&](const auto& j) { return j.second.node == foot && j.second.bar == column; }));
}

TEST(JointDesign, FieldsCoverEveryKind) {
    for (int k = 0; k < model::kJointKinds; ++k) {
        Joint j;
        j.kind = static_cast<JointKind>(k);
        const auto shown = fieldsOf(j), all = everyField(j);
        EXPECT_GE(shown.size(), 5u);
        for (const auto& f : shown) EXPECT_TRUE(std::any_of(all.begin(), all.end(), [&](const auto& a) { return a.key == f.key; })) << f.key;
        EXPECT_FALSE(std::string(kindName(j.kind)).empty());
    }
    Joint bad;
    bad.pitch = -1;
    EXPECT_FALSE(model::jointError(bad).empty());
    bad = {}, bad.size = 99;
    EXPECT_FALSE(model::jointError(bad).empty());
}

TEST(JointStress, RandomMeasuresNeverBreakTheRules) {
    unsigned seed = 4242;
    const auto random = [&seed](double low, double high) {
        seed = seed * 1664525u + 1013904223u;
        return low + (high - low) * (seed >> 8) / 16777216.0;
    };
    viga::tests::Shed shed;
    auto m = shed.build().model;
    // As terças do meio, de chapa dobrada: uma água em U e a outra em Z.
    int lipped = 0, zed = 0;
    for (const auto& item : metal::catalog())
        if (item.name == "Ue 200 x 75 x 20 x 2,65") EXPECT_FALSE(m.putSection(item, &lipped));
        else if (item.name == "Ze 200 x 75 x 20 x 2,65") EXPECT_FALSE(m.putSection(item, &zed));
    for (int id : shed.roof)
        if (const double x = m.point3d(m.elements().at(id).start).x; x > 0.1 && x < shed.span - 0.1) EXPECT_FALSE(m.assign({id}, std::nullopt, x < shed.span / 2 ? lipped : zed));
    const auto r = solver::analyze(m, {});
    ASSERT_TRUE(r.spatial);
    const auto endsBy = [&](double factor) { return Ends(m, std::vector<concrete::LoadCase<solver::Results3d>>{{&*r.spatial, factor, "C1"}}); };
    const auto one = endsBy(1.4), two = endsBy(2.8);
    auto base = proposeJoints(m);
    ASSERT_EQ(base.size(), 60u) << "um suporte por nó no lugar de duas ligações";
    // Mais os dois tipos que o galpão não propõe.
    for (int i = 0; i < 20; ++i) {
        for (const auto& j : base)
            if (j.kind == JointKind::Tab) {
                auto k = j;
                k.kind = JointKind::Cleats, base.push_back(k);
                break;
            }
        Joint k;
        k.kind = JointKind::Splice, k.bar = shed.rafters[0], k.node = m.elements().at(shed.rafters[0]).end;
        base.push_back(k);
    }
    for (auto& j : base) {
        j.minimum = j.kind != JointKind::Cleats && j.kind != JointKind::Tab;
        EXPECT_TRUE(suggestJoint(m, j, one)) << words(designJoint(m, j, one));
    }
    std::map<JointKind, int> valid, approved;
    for (int i = 0; i < 6000; ++i) {
        auto j = base[static_cast<std::size_t>(random(0, static_cast<double>(base.size()) - 0.001))];
        for (auto& field : fieldsOf(j)) {
            if (random(0, 1) < 0.8) continue;
            if (auto* const* flag = std::get_if<bool*>(&field.at)) **flag = random(0, 1) < 0.5;
            else if (auto* const* choice = std::get_if<int*>(&field.at)) **choice = field.choices.empty() ? static_cast<int>(random(0, 9)) : static_cast<int>(random(0, static_cast<double>(field.choices.size()) - 0.001));
            else if (double& v = **std::get_if<double*>(&field.at); v > 0) v *= std::exp(random(-0.5, 0.5));
            else v = random(0, 0.3);
        }
        const auto d = designJoint(m, j, one);
        if (!d.errors.empty()) continue;
        ++valid[j.kind];
        ASSERT_TRUE(std::isfinite(d.mass) && d.mass > 0) << i;
        for (const auto& c : d.checks) ASSERT_TRUE(std::isfinite(c.demand) && std::isfinite(c.capacity) && std::isfinite(c.ratio) && c.ratio >= 0) << i << " " << c.name;
        for (const auto& b : d.blocks)
            for (const auto& q : b.outline) ASSERT_TRUE(std::isfinite(q.x + q.y + q.z)) << i;
        for (const auto& v : d.views)
            for (const auto& line : v.lines)
                for (const auto& q : line.points) ASSERT_TRUE(std::isfinite(q.x + q.y)) << i;
        ASSERT_EQ(d.ok(), designJoint(m, j, one, true).ok()) << "a conta rápida decide igual à completa " << i;
        if (!d.ok()) continue;
        ++approved[j.kind];
        EXPECT_LE(d.ratio, 1 + 1e-6) << i;
        // Parafuso e chumbador ficam dentro de alguma chapa ou perfil do desenho, com a borda livre.
        for (const auto& v : d.views)
            for (const auto& dot : v.dots) {
                double x0 = 1e9, x1 = -1e9, y0 = 1e9, y1 = -1e9;
                for (const auto& line : v.lines)
                    if (line.ink == View::Ink::Plate)
                        for (const auto& q : line.points) x0 = std::min(x0, q.x), x1 = std::max(x1, q.x), y0 = std::min(y0, q.y), y1 = std::max(y1, q.y);
                EXPECT_TRUE(dot.at.x > x0 && dot.at.x < x1 && dot.at.y > y0 && dot.at.y < y1) << i << " " << d.name << " " << v.title;
            }
        // Com o dobro do esforço, nunca fica mais folgada.
        const auto harder = designJoint(m, j, two);
        if (j.kind != JointKind::Base) {
            EXPECT_GE(harder.ratio, d.ratio - 1e-9) << i;
        }
    }
    for (int k = 0; k < model::kJointKinds; ++k) {
        if (static_cast<JointKind>(k) == JointKind::Truss || static_cast<JointKind>(k) == JointKind::Seat || static_cast<JointKind>(k) == JointKind::Girt || k >= static_cast<int>(JointKind::Portal)) continue;  // não há banzo em U nem pilar de concreto no galpão: truss_joint_test.cpp, cladding_test.cpp e steel_posts_test.cpp
        std::cout << "[tipo " << k << "] " << valid[static_cast<JointKind>(k)] << " calculadas, " << approved[static_cast<JointKind>(k)] << " atendem\n";
        EXPECT_GT(valid[static_cast<JointKind>(k)], 100);
        EXPECT_GT(approved[static_cast<JointKind>(k)], 30);
    }
}
