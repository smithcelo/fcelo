// Blocos sobre estacas, sapata de divisa com viga de equilíbrio, sapata associada e vigas
// baldrame, conferidos com exemplos publicados e com o equilíbrio.
#include "core/concrete/Formulas.h"
#include "core/concrete/Schedule.h"
#include "core/concrete/Takeoff.h"
#include "core/foundations/FootingDesign.h"
#include "core/foundations/PileCap.h"
#include "core/materials/Presets.h"
#include "persistence/ProjectSerializer.h"

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>

using namespace viga;
using foundations::Case;
using foundations::Loads;
using model::Footing;
using model::FootingKind;

namespace {
constexpr double kFyd = 500e6 / 1.15;

// Pilares de 3 m em (x, y), lados ap em X e bp em Y, com apoio engastado no pé. O nó do pé do
// pilar i (a partir de 0) é 2i + 1.
struct Post {
    double x, y, ap, bp;
};
model::StructuralModel posts(const std::vector<Post>& list, const char* concrete = "C25") {
    model::StructuralModel m;
    for (const auto& preset : model::presetMaterials())
        if (preset.name.find(concrete) != std::string::npos) EXPECT_FALSE(m.putMaterial(preset));
    for (const auto& q : list) {
        int low = 0, high = 0, bar = 0, section = 0;
        EXPECT_FALSE(m.addNode3d({q.x, q.y, 0}, false, &low));
        EXPECT_FALSE(m.addNode3d({q.x, q.y, 3}, false, &high));
        EXPECT_FALSE(m.addElement(low, high, &bar));
        // A altura da seção de um pilar aponta para X.
        EXPECT_FALSE(m.putSection({0, "P" + std::to_string(bar), 0, 0, "cm2", "cm4", "rectangle", {q.bp, q.ap}, "cm"}, &section));
        EXPECT_FALSE(m.assign({bar}, 1, section));
        EXPECT_FALSE(m.setSupport(low, model::kFixed3d));
    }
    return m;
}
Case times(const Case& c, double k) {
    Case out = c;
    for (double& v : out.reaction) v *= k;
    return out;
}
Loads loads(const std::array<double, 6>& own, const std::array<double, 6>& other = {}, double starter = 0.0125) {
    Loads out;
    out.soil = {{"serviço", own}}, out.partnerSoil = {{"serviço", other}};
    out.ultimate = {times({"cálculo", own}, 1.4)}, out.partnerUltimate = {times({"cálculo", other}, 1.4)};
    out.starter = out.partnerStarter = starter;
    return out;
}
std::string all(const std::vector<std::string>& list) {
    std::string out;
    for (const auto& text : list) out += text + " | ";
    return out;
}
void near(double value, double expected, double tolerance) { EXPECT_NEAR(value, expected, std::abs(expected) * tolerance); }
}

// Bastos (UNESP), "Blocos de Fundação", exemplos 1, 2 e 3.
TEST(PileCap, StrutsMatchThreePublishedExamples) {
    const double c25 = 25e6 / 1.4, c20 = 20e6 / 1.4;
    const auto area = [](double d) { return std::numbers::pi * d * d / 4; };
    // Duas estacas: 920,4 kN, e = 80, pilar 20 × 30 na direção delas, d = 45.
    auto s = foundations::struts(2, 920.4e3, 0.80, 0.30, 0.20 * 0.30, area(0.30), 0.45, c25);
    near(1.15 * s.tie / kFyd, 8.79e-4, 0.005);
    near(s.leastDepth, 0.325, 0.002), near(s.mostDepth, 0.462, 0.002);
    near(s.column, 23.3e6, 0.01), near(s.pile, 9.9e6, 0.01), near(s.limitPile, 23.8e6, 0.005);
    // Três: 7350 kN, e = 250, pilar 65 × 65, fustes de 70, d = 148.
    s = foundations::struts(3, 7350e3, 2.50, 0.65, 0.65 * 0.65, area(0.70), 1.48, c25);
    near(s.tie / kFyd, 27.43e-4, 0.005);
    near(s.slope, 1.1855, 0.005);
    near(s.leastDepth, 1.262, 0.002), near(s.mostDepth, 1.794, 0.002);
    near(s.pile, 10.9e6, 0.01), near(s.limitColumn, 29.7e6, 0.005);
    // Junto ao pilar o texto usa a carga sem os 5% do peso do bloco.
    near(s.column / 1.05, 28.3e6, 0.005);
    // Quatro: 1888,5 kN, e = 80, pilar 20 × 75, d = 54.
    s = foundations::struts(4, 1888.5e3, 0.80, std::sqrt(0.20 * 0.75), 0.20 * 0.75, area(0.30), 0.54, c20);
    near(s.tie / kFyd, 6.10e-4, 0.005);
    near(s.slope, 1.259, 0.002);
    near(s.leastDepth, 0.431, 0.002), near(s.mostDepth, 0.606, 0.002);
    near(s.column * 1824.2 / 1888.5, 19.8e6, 0.005), near(s.pile, 10.9e6, 0.01), near(s.limitPile, 28.5e6, 0.005);
}

// O tirante também sai do equilíbrio do nó sobre a estaca: reação ÷ tangente da biela.
TEST(PileCap, TiesBalanceTheStrutsAtEachPile) {
    const double n = 2000e3, e = 1.1, side = 0.4, d = 0.7;
    for (int piles : {2, 3, 4}) {
        const auto s = foundations::struts(piles, n, e, side, side * side, 0.07, d, 18e6);
        const double pull = n / piles / s.slope;  // na direção do centro
        // Decomposta nos dois lados que chegam à estaca.
        const double perSide = piles == 2 ? pull : piles == 3 ? pull / std::sqrt(3.0) : pull / std::sqrt(2.0);
        near(s.tie, perSide, 0.002);
    }
}

TEST(PileCap, LoadsWithMomentsReachThePiles) {
    // Exemplo 1 da apostila: 620 kN mais o peso, com momentos; aqui, na direção das estacas.
    auto m = posts({{0, 0, 0.30, 0.20}});
    Footing f;
    f.kind = FootingKind::PileCap, f.node = 1, f.material = 1, f.piles = 2, f.pileSpacing = 0.80, f.pileLoad = 400e3;
    f.h = f.depth = 0.50, f.soilWeight = 0;
    const auto d = foundations::designFooting(m, f, loads({0, 0, 620e3, 0, 10e3, 0}, {}, 0.010));
    ASSERT_TRUE(d.errors.empty()) << all(d.errors);
    const double weight = 1.40 * 0.60 * 0.50 * 25e3;
    near(d.volume, 1.40 * 0.60 * 0.50, 1e-9);
    near(d.pilePeak, (620e3 + weight) / 2 + 10e3 / 0.80, 1e-6);
    near(d.pileLowest, (620e3 + weight) / 2 - 10e3 / 0.80, 1e-6);
    near(d.pileUltimate, 1.4 * (310e3 + 12.5e3), 1e-6);
    EXPECT_TRUE(d.ok()) << all(d.failures);
    // A armadura oferecida cobre a pedida, e a massa é a soma das barras.
    double tie = 0, mass = 0;
    for (const auto& bar : d.bars) {
        if (bar.use == foundations::CapUse::Tie) tie += bar.quantity * concrete::barArea(bar.diameter);
        mass += bar.mass();
    }
    EXPECT_GE(tie, d.tieSteel);
    near(mass, d.steelMass, 1e-9);
    // Momento na outra direção: duas estacas em linha não seguram.
    EXPECT_NE(all(foundations::designFooting(m, f, loads({0, 0, 620e3, 60e3, 0, 0})).failures).find("na direção Y"), std::string::npos);
    f.turned = true;
    EXPECT_EQ(all(foundations::designFooting(m, f, loads({0, 0, 620e3, 20e3, 0, 0})).failures).find("na direção"), std::string::npos);
    // Estaca puxada.
    f.turned = false;
    EXPECT_NE(all(foundations::designFooting(m, f, loads({0, 0, 100e3, 0, 80e3, 0})).failures).find("tracionada"), std::string::npos);
}

TEST(PileCap, ShapesHaveTheRightAreaAndCoverThePiles) {
    auto m = posts({{0, 0, 0.40, 0.40}});
    Footing f;
    f.kind = FootingKind::PileCap, f.node = 1, f.material = 1, f.pileSpacing = 0.90;
    for (int piles = 1; piles <= 5; ++piles)
        for (const bool turned : {false, true}) {
            f.piles = piles, f.turned = turned;
            const auto plan = foundations::layoutOf(m, f);
            ASSERT_TRUE(plan.error.empty());
            ASSERT_EQ(plan.piles.size(), static_cast<std::size_t>(piles));
            double x = 0, y = 0;
            for (const auto& p : plan.piles) x += p[0], y += p[1];
            EXPECT_NEAR(std::hypot(x, y), 0, 1e-9) << "estacas centradas no pilar";
            // Cada estaca fica a 15 cm ou mais de todas as faces.
            for (std::size_t i = 0; i < plan.outline.size(); ++i) {
                const auto &a = plan.outline[i], &b = plan.outline[(i + 1) % plan.outline.size()];
                const double length = std::hypot(b[0] - a[0], b[1] - a[1]);
                for (const auto& p : plan.piles) {
                    const double off = ((b[0] - a[0]) * (p[1] - a[1]) - (b[1] - a[1]) * (p[0] - a[0])) / length;
                    EXPECT_GE(off, 0.30 - 1e-9) << piles << ' ' << i;
                }
            }
        }
    // Três: o triângulo pelos eixos, uma faixa de 30 cm em volta e os três cantos cortados.
    f.piles = 3, f.turned = false;
    const double e = 0.90, r = 0.30, corner = r * r * std::tan(std::numbers::pi / 6);
    near(foundations::layoutOf(m, f).area, e * e * std::sqrt(3.0) / 4 + 3 * e * r + 3 * 2 * corner, 1e-9);
}

TEST(PileCap, SizingUsesTheFewestPiles) {
    auto m = posts({{0, 0, 0.30, 0.30}});
    Footing f;
    f.kind = FootingKind::PileCap, f.node = 1, f.material = 1, f.pileLoad = 400e3, f.piles = 0;
    int before = 0;
    for (double n : {350e3, 700e3, 1050e3, 1450e3, 1800e3}) {
        std::string why;
        const auto made = foundations::sizeFooting(m, f, loads({0, 0, n, 0, 0, 0}), &why);
        ASSERT_TRUE(made) << n << ' ' << why;
        EXPECT_EQ(made->piles, before + 1);
        before = made->piles;
        const auto d = foundations::designFooting(m, *made, loads({0, 0, n, 0, 0, 0}));
        EXPECT_TRUE(d.ok()) << all(d.failures);
        if (made->piles > 1) EXPECT_GE(d.depth, d.leastDepth - 1e-9);
    }
    EXPECT_FALSE(foundations::sizeFooting(m, f, loads({0, 0, 3000e3, 0, 0, 0})));
}

// Bastos (UNESP), "Sapatas de Fundação", exemplo 8: 550 kN na divisa, 850 kN a 4 m, 200 kPa.
TEST(BoundaryFooting, StrapBeamMatchesThePublishedExample) {
    auto m = posts({{0, 0, 0.30, 0.20}, {4, 0, 0.30, 0.30}}, "C20");
    Footing f;
    f.kind = FootingKind::Boundary, f.node = 1, f.partner = 3, f.material = 1, f.gap = 0.025;
    f.a = 1.35, f.b = 2.60, f.h = 0.75, f.beamHeight = 0.75, f.beamWidth = 0.35, f.depth = 0.75, f.soil = 200e3;
    const auto d = foundations::designFooting(m, f, loads({0, 0, 550e3, 0, 0, 0}, {0, 0, 850e3, 0, 0, 0}));
    ASSERT_TRUE(d.errors.empty()) << all(d.errors);
    // R1 = 550·400/(400 − 50) = 628,6 kN, mais o peso da viga fora da sapata, que o exemplo não conta.
    const double outside = 0.35 * 0.75 * (4 + 0.175 - 1.35) * 25e3 * ((4 - (1.175 + 4) / 2) / 3.5);
    ASSERT_EQ(d.lifts.size(), 1u);
    near(d.lifts[0], 78.57e3, 1e-3);
    near(d.reaction, 628.57e3, 1e-3);
    near(d.n, 628.57e3 + outside + 1.35 * 2.6 * 0.75 * 25e3, 0.002);
    ASSERT_TRUE(d.beam);
    // Momento máximo da viga: o exemplo dá 339,3 kN·m sem descontar a folga de 2,5 cm até a divisa;
    // com ela, p·x²/2 − N·(x − 17,5), no ponto de cortante nulo.
    const double p1 = 1.4 * 628.57e3 / 1.35, N = 1.4 * 550e3, x = N / p1;
    double lowest = 0, shear = 0;
    for (const auto& s : d.beam->stations) lowest = std::min(lowest, s.mdMin), shear = std::max(shear, std::abs(s.vd));
    near(-lowest, N * (x - 0.175) - p1 * x * x / 2, 0.01);
    near(-lowest, 339.28e3, 0.07);
    EXPECT_GE(shear, 574.4e3) << "no eixo do pilar o cortante passa do valor na face";
    EXPECT_TRUE(d.beam->ok()) << all(d.beam->failures);
    // Aba: tensão líquida no balanço de 1,30 − 0,35·0,35.
    const double arm = 1.30 - 0.35 * 0.35;
    near(d.steel[1].md, 1.4 * 628.57e3 / 2.6 * arm * arm / 2, 1e-3);
    near(d.rigidity, 0.75, 1e-6);
}

TEST(BoundaryFooting, KeepsTheBalanceWithMomentsAndEitherSide) {
    // A viga em X ou em Y, para um lado ou para o outro: o mesmo resultado.
    double reference = 0;
    for (const auto& [dx, dy] : {std::pair{5.0, 0.0}, std::pair{-5.0, 0.0}, std::pair{0.0, 5.0}, std::pair{0.0, -5.0}}) {
        const bool alongX = dx != 0;
        const double sign = dx + dy > 0 ? 1 : -1;
        auto m = posts({{0, 0, 0.30, 0.30}, {dx, dy, 0.30, 0.30}});
        Footing f;
        f.kind = FootingKind::Boundary, f.node = 1, f.partner = 3, f.material = 1, f.soil = 250e3;
        // Momento e força que empurram a resultante para a divisa.
        std::array<double, 6> own{0, 0, 600e3, 0, 0, 0};
        own[alongX ? 4 : 3] = -30e3 * sign, own[alongX ? 0 : 1] = 10e3 * sign;
        const auto l = loads(own, {0, 0, 900e3, 0, 0, 0});
        std::string why;
        const auto made = foundations::sizeFooting(m, f, l, &why);
        ASSERT_TRUE(made) << why;
        const auto d = foundations::designFooting(m, *made, l);
        EXPECT_TRUE(d.ok()) << all(d.failures);
        const double length = alongX ? made->a : made->b, H = made->beamHeight;
        const double e1 = length / 2 - 0.15 - made->gap, off = (30e3 + 10e3 * H) / 600e3;
        near(d.lifts[0], 600e3 * (5 + off) / (5 - e1) - 600e3, 1e-6);
        const auto plan = foundations::layoutOf(m, *made);
        // A sapata encosta na divisa, do lado oposto ao pilar interno.
        double edge = 1e9;
        for (const auto& q : plan.outline) edge = std::min(edge, sign * (alongX ? q[0] : q[1]));
        EXPECT_NEAR(edge, -(0.15 + made->gap), 1e-9);
        if (reference == 0) reference = d.steelMass;
        near(d.steelMass, reference, 1e-6);
    }
}

TEST(BoundaryFooting, SaysWhenTheInnerColumnIsLifted) {
    auto m = posts({{0, 0, 0.30, 0.30}, {3, 0, 0.30, 0.30}});
    Footing f;
    f.kind = FootingKind::Boundary, f.node = 1, f.partner = 3, f.material = 1;
    f.a = 2.5, f.b = 2.5, f.h = 0.8, f.beamHeight = 0.8, f.beamWidth = 0.35, f.depth = 1;
    const auto d = foundations::designFooting(m, f, loads({0, 0, 800e3, 0, 0, 0}, {0, 0, 100e3, 0, 0, 0}));
    EXPECT_NE(all(d.failures).find("levanta o pilar interno"), std::string::npos);
    // Pilares fora de alinhamento.
    auto skew = posts({{0, 0, 0.30, 0.30}, {3, 1, 0.30, 0.30}});
    EXPECT_NE(all(foundations::designFooting(skew, f, loads({0, 0, 1, 0, 0, 0}, {0, 0, 1, 0, 0, 0})).errors).find("alinhados"), std::string::npos);
}

// O mesmo texto, exemplo 9: 900 kN na divisa e 1560 kN a 6,10 m; 146,5 kPa líquidos.
TEST(CombinedFooting, DimensionsAndGirderMatchThePublishedExample) {
    auto m = posts({{0, 0, 0.30, 0.45}, {6.10, 0, 0.40, 0.40}}, "C20");
    Footing f;
    f.kind = FootingKind::Combined, f.node = 1, f.partner = 3, f.material = 1;
    // Balanço de 17,5 cm a partir do eixo do pilar; o centro fica na resultante, a 3,87 m.
    f.a = 8.10, f.b = 2.10, f.shift = 8.10 / 2 - 0.175, f.h = 0.85, f.beamHeight = 0.85, f.beamWidth = 0.80, f.depth = 0.85;
    f.soilWeight = 0, f.soil = 200e3;
    const auto d = foundations::designFooting(m, f, loads({0, 0, 900e3, 0, 0, 0}, {0, 0, 1560e3, 0, 0, 0}));
    ASSERT_TRUE(d.errors.empty()) << all(d.errors);
    const double own = 8.10 * 2.10 * 0.85 * 25e3;
    near(1560.0 * 6.10 / 2460, 3.87, 0.001);  // posição da resultante
    near(d.peak, (2460e3 + own) / (8.10 * 2.10), 0.005);
    ASSERT_TRUE(d.beam);
    double lowest = 0, highest = 0;
    for (const auto& s : d.beam->stations) lowest = std::min(lowest, s.mdMin), highest = std::max(highest, s.mdMax);
    // −1646,5 e +708,1 kN·m de cálculo.
    near(-lowest, 1646.5e3, 0.02);
    near(highest, 708.1e3, 0.03);
    EXPECT_TRUE(d.beam->failures.empty()) << all(d.beam->failures);
}

TEST(CombinedFooting, SizingCoversBothColumnsAndBalancesTheSoil) {
    auto m = posts({{0, 0, 0.30, 0.30}, {0, 2.2, 0.30, 0.40}});
    Footing f;
    f.kind = FootingKind::Combined, f.node = 1, f.partner = 3, f.material = 1, f.soil = 200e3;
    const auto l = loads({0, 0, 700e3, 0, 0, 0}, {0, 0, 1000e3, 0, 0, 0});
    std::string why;
    const auto made = foundations::sizeFooting(m, f, l, &why);
    ASSERT_TRUE(made) << why;
    const auto d = foundations::designFooting(m, *made, l);
    EXPECT_TRUE(d.ok()) << all(d.failures);
    EXPECT_LE(d.peak, 200e3 * (1 + 1e-6));
    near(d.lowest, d.peak, 0.03);  // o centro na resultante: tensão quase uniforme
    const auto plan = foundations::layoutOf(m, *made);
    EXPECT_FALSE(plan.alongX);
    EXPECT_LE(plan.from, -0.15);
    EXPECT_GE(plan.from + made->b, 2.2 + 0.20);
    // Na divisa com o pilar de fora mais carregado, a retangular não alcança: manda usar a viga.
    f.atLimit = true;
    EXPECT_FALSE(foundations::sizeFooting(m, f, loads({0, 0, 1500e3, 0, 0, 0}, {0, 0, 500e3, 0, 0, 0}), &why));
    EXPECT_NE(why.find("viga de equilíbrio"), std::string::npos);
    const auto limited = foundations::sizeFooting(m, f, l, &why);
    ASSERT_TRUE(limited) << why;
    EXPECT_NEAR(foundations::layoutOf(m, *limited).from, -(0.15 + f.gap), 1e-9);
}

TEST(Foundations, TheModelTheFileAndTheTakeoffKnowTheNewKinds) {
    auto m = posts({{0, 0, 0.30, 0.30}, {4, 0, 0.30, 0.30}, {8, 0, 0.30, 0.30}, {12, 0, 0.30, 0.30}});
    Footing strap;
    strap.kind = FootingKind::Boundary, strap.node = 1, strap.partner = 3, strap.material = 1, strap.a = 1.2, strap.b = 2, strap.gap = 0.03;
    Footing joint;
    joint.kind = FootingKind::Combined, joint.node = 5, joint.partner = 7, joint.material = 1, joint.a = 6, joint.shift = 2, joint.atLimit = true;
    Footing cap;
    cap.kind = FootingKind::PileCap, cap.node = 3, cap.material = 1, cap.piles = 4, cap.pileDiameter = 0.35, cap.pileSpacing = 1.05, cap.turned = true;
    for (const auto& f : {strap, joint, cap}) {
        const auto refused = m.putFooting(f);
        ASSERT_FALSE(refused) << *refused;
    }
    // O segundo pilar da associada não recebe outra fundação; nem aparece como livre.
    Footing extra;
    extra.node = 7, extra.material = 1;
    EXPECT_TRUE(m.putFooting(extra));
    EXPECT_TRUE(foundations::freeNodes(m).empty());
    persistence::Project project;
    project.model = m;
    const auto text = persistence::toJson(project);
    EXPECT_NE(text.find("\"12.0\""), std::string::npos) << "versões antigas não podem abrir como sapata isolada";
    const auto back = persistence::fromJson(text);
    EXPECT_EQ(back.model.footings(), m.footings());
    // Volumes das geometrias novas.
    const auto t = concrete::takeoff(m, {});
    double volume = 0;
    for (const auto& [id, f] : m.footings()) volume += foundations::layoutOf(m, f).volume;
    near(t.footingVolume, volume, 1e-9);
    const double slab = 1.2 * 2 * 0.4, beam = 0.3 * 0.6 * (4 + 0.18 - 1.2) + 0.3 * 0.2 * 1.2;
    near(foundations::layoutOf(m, m.footings().begin()->second).volume, slab + beam, 1e-9);
}

TEST(Foundations, ScheduleHasEveryBarOfTheNewKinds) {
    auto m = posts({{0, 0, 0.30, 0.30}, {5, 0, 0.30, 0.30}});
    const auto l = loads({0, 0, 600e3, 0, 0, 0}, {0, 0, 900e3, 0, 0, 0});
    for (const auto kind : {FootingKind::Boundary, FootingKind::Combined, FootingKind::PileCap}) {
        Footing f;
        f.kind = kind, f.node = 1, f.partner = 3, f.material = 1, f.soil = 200e3;
        auto own = m;
        std::string why;
        const auto made = foundations::sizeFooting(own, f, l, &why);
        ASSERT_TRUE(made) << why;
        int id = 0;
        ASSERT_FALSE(own.putFooting(*made, &id));
        const auto d = foundations::designFooting(own, own.footings().at(id), l);
        ASSERT_TRUE(d.ok()) << all(d.failures);
        const auto pieces = concrete::schedule(own, {}, {}, {}, {{id, d}});
        double mass = 0;
        for (const auto& piece : pieces) {
            mass += piece.mass();
            EXPECT_EQ(piece.owner, concrete::Owner::Footing);
        }
        near(mass, d.steelMass, 1e-6);
    }
}

TEST(GroundBeams, LinkNeighboursOnceAndShareTheSliding) {
    auto m = posts({{0, 0, 0.30, 0.30}, {4, 0, 0.30, 0.30}, {9, 0, 0.30, 0.30}, {0, 5, 0.30, 0.30}, {4, 5, 0.30, 0.30}});
    // Só entre vizinhos: 1-3, 3-5, 1-7, 3-9 e 7-9 (não 1-5).
    auto spans = foundations::groundSpans(m, {});
    EXPECT_EQ(spans.size(), 5u);
    EXPECT_EQ(foundations::groundSpans(m, {1, 3}).size(), 1u);
    int bar = 0;
    ASSERT_FALSE(m.addElement(1, 3, &bar));
    EXPECT_EQ(foundations::groundSpans(m, {}).size(), 4u);
    // Duas sapatas ligadas: a carregada segura a leve.
    std::map<int, foundations::FootingDesign> designs;
    for (int node : {1, 3}) {
        Footing f;
        f.node = node, f.material = 1, f.a = f.b = 1.5, f.h = 0.45, f.depth = 1, f.friction = 0.36;
        int id = 0;
        ASSERT_FALSE(m.putFooting(f, &id));
        designs[id] = foundations::designFooting(m, m.footings().at(id), loads({node == 1 ? 40e3 : 0, 0, node == 1 ? 60e3 : 400e3, 0, 0, 0}));
    }
    auto& light = designs.at(1);
    EXPECT_NE(all(light.failures).find("deslizamento"), std::string::npos);
    const double held = 0.36 * (light.sliders[0][0] + designs.at(2).sliders[0][0]);
    foundations::shareSliding(m, designs);
    near(light.sliding, held / 40e3, 1e-9);
    EXPECT_EQ(all(light.failures).find("deslizamento"), std::string::npos);
    EXPECT_NE(all(light.notes).find("S1, S2"), std::string::npos);
}

TEST(GroundBeams, ForceThroughTheBeamByHand) {
    auto m = posts({{0, 0, 0.30, 0.30}, {4, 0, 0.30, 0.30}});
    ASSERT_FALSE(m.addElement(1, 3));
    std::map<int, foundations::FootingDesign> designs;
    for (int node : {1, 3}) {
        Footing f;
        f.node = node, f.material = 1, f.a = f.b = 1.5, f.h = 0.45, f.depth = 1, f.friction = 0.36;
        int id = 0;
        ASSERT_FALSE(m.putFooting(f, &id));
        designs[id] = foundations::designFooting(m, m.footings().at(id), loads({node == 1 ? 40e3 : 0, 0, node == 1 ? 60e3 : 400e3, 0, 0, 0}));
    }
    foundations::shareSliding(m, designs);
    const auto& light = designs.at(1);
    // O que a leve não segura com folga de 1,5 passa pela viga: 40 kN menos 0,36 N / 1,5, com o aço de 1,4 vezes isso a 435 MPa.
    const double passed = std::ceil((40e3 - 0.36 * light.sliders[0][0] / 1.5) / 100 - 1e-6) / 10;
    auto text = std::to_string(passed);
    text = text.substr(0, text.find('.') + 2), text.replace(text.find('.'), 1, ",");
    EXPECT_NE(all(light.notes).find("até " + text + " kN"), std::string::npos) << text << " em " << all(light.notes);
    EXPECT_EQ(all(designs.at(2).notes).find("de ponta a ponta"), std::string::npos) << "a pesada se segura sozinha";
}
