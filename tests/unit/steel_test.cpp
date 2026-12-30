// Barras de aço: catálogo, propriedades dos perfis, resistências e verificação dentro do modelo.
#include "core/combinations/Combinations.h"
#include "core/materials/Presets.h"
#include "core/sections/Shapes.h"
#include "core/solver/Solver.h"
#include "core/steel/Catalog.h"
#include "core/steel/Member.h"

#include <gtest/gtest.h>

#include <cmath>
#include <iostream>
#include <numbers>

using namespace viga;
using namespace viga::metal;
using model::StructuralModel;

namespace {
constexpr double kPi = std::numbers::pi;
const Steel kA36{250e6, 400e6}, kG50{345e6, 450e6};

Profile named(const std::string& name) {
    for (const auto& s : catalog())
        if (s.name == name) return *profileOf(s);
    ADD_FAILURE() << name;
    return {};
}
model::Section shaped(const std::string& shape, std::vector<double> mm) {
    for (auto& v : mm) v /= 1000;
    return {0, shape, 0, 0, "cm2", "cm4", shape, mm, "mm"};
}
void within(double value, double published, double percent, const char* what) {
    std::cout << "[publicado] " << what << ": " << published << " · SIGMA " << value << "\n";
    EXPECT_NEAR(value, published, percent / 100 * published) << what;
}

// Tabela do fabricante: A (cm²), Ix (cm⁴), Zx (cm³; 0 = não listado), Iy (cm⁴).
struct Listed {
    const char* name;
    double a, ix, zx, iy;
};
constexpr Listed kListed[] = {
    {"W 150 x 13,0", 16.6, 635, 96.4, 82},
    {"W 150 x 18,0", 23.4, 939, 0, 126},
    {"W 150 x 22,5", 29, 1229, 0, 387},
    {"W 150 x 24,0", 31.5, 1384, 0, 183},
    {"W 150 x 29,8", 38.5, 1739, 0, 556},
    {"W 150 x 37,1", 47.8, 2244, 0, 707},
    {"W 200 x 15,0", 19.4, 1305, 0, 87},
    {"W 200 x 19,3", 25.1, 1686, 0, 116},
    {"W 200 x 22,5", 29, 2029, 0, 142},
    {"W 200 x 26,6", 34.2, 2611, 0, 330},
    {"W 200 x 31,3", 40.3, 3168, 0, 410},
    {"W 200 x 35,9", 45.7, 3437, 0, 764},
    {"W 200 x 41,7", 53.5, 4114, 0, 901},
    {"W 200 x 46,1", 58.6, 4543, 0, 1535},
    {"W 200 x 52,0", 66.9, 5298, 0, 1784},
    {"W 200 x 59,0", 76, 6140, 0, 2041},
    {"W 200 x 71,0", 91, 7660, 0, 2537},
    {"W 200 x 86,0", 110.9, 9498, 0, 3139},
    {"HP 200 x 53,0", 68.1, 4977, 0, 1673},
    {"W 250 x 17,9", 23.1, 2291, 0, 91},
    {"W 250 x 22,3", 28.9, 2939, 0, 123},
    {"W 250 x 25,3", 32.6, 3473, 0, 149},
    {"W 250 x 28,4", 36.6, 4046, 0, 178},
    {"W 250 x 32,7", 42.1, 4937, 0, 473},
    {"W 250 x 38,5", 49.6, 6057, 0, 594},
    {"W 250 x 44,8", 57.6, 7158, 0, 704},
    {"W 250 x 73,0", 92.7, 11257, 0, 3880},
    {"W 250 x 80,0", 101.9, 12550, 0, 4313},
    {"W 250 x 89,0", 113.9, 14237, 0, 4841},
    {"W 250 x 101,0", 128.7, 16352, 0, 5549},
    {"W 250 x 115,0", 146.1, 18920, 0, 6405},
    {"HP 250 x 62,0", 79.6, 8728, 0, 2995},
    {"HP 250 x 85,0", 108.5, 12280, 0, 4225},
    {"W 310 x 21,0", 27.2, 3776, 291.9, 98},
    {"W 310 x 23,8", 30.7, 4346, 333.2, 116},
    {"W 310 x 28,3", 36.5, 5500, 412, 158},
    {"W 310 x 32,7", 42.1, 6570, 485.3, 192},
    {"W 310 x 38,7", 49.7, 8581, 615.4, 727},
    {"W 310 x 44,5", 57.2, 9997, 712.8, 855},
    {"W 310 x 52,0", 67.0, 11909, 842.5, 1026},
    {"HP 310 x 79,0", 100.0, 16316, 1210.1, 5258},
    {"HP 310 x 93,0", 119.2, 19682, 1450.3, 6387},
    {"HP 310 x 110,0", 141.0, 23703, 1730.6, 7707},
    {"HP 310 x 125,0", 159.0, 27076, 1963.3, 8823},
    {"W 360 x 32,9", 42.1, 8358, 547.6, 291},
    {"W 360 x 39,0", 50.2, 10331, 667.7, 375},
    {"W 360 x 44,0", 57.7, 12258, 784.3, 818},
    {"W 360 x 51,0", 64.8, 14222, 899.5, 968},
    {"W 360 x 57,8", 72.5, 16143, 1014.8, 1113},
    {"W 360 x 64,0", 81.7, 17890, 1145.5, 1885},
    {"W 360 x 72,0", 91.3, 20169, 1285.9, 2140},
    {"W 360 x 79,0", 101.2, 22713, 1437.0, 2416},
    {"W 360 x 91,0", 115.9, 26755, 1680.1, 4483},
    {"W 360 x 101,0", 129.5, 30279, 1888.9, 5063},
    {"W 360 x 110,0", 140.6, 33155, 2059.3, 5570},
    {"W 360 x 122,0", 155.3, 36599, 2269.8, 6147},
    {"W 410 x 38,8", 50.3, 12777, 736.8, 404},
    {"W 410 x 46,1", 59.2, 15690, 891.1, 514},
    {"W 410 x 53,0", 68.4, 18734, 1052.2, 1009},
    {"W 410 x 60,0", 76.2, 21707, 1201.5, 1205},
    {"W 410 x 67,0", 86.3, 24678, 1362.7, 1379},
    {"W 410 x 75,0", 95.8, 27616, 1518.6, 1559},
    {"W 410 x 85,0", 108.6, 31658, 1731.7, 1804},
    {"W 460 x 52,0", 66.6, 21370, 1095.9, 634},
    {"W 460 x 60,0", 76.2, 25652, 1292.1, 796},
    {"W 460 x 68,0", 87.6, 29851, 1495.4, 941},
    {"W 460 x 74,0", 94.9, 33415, 1657.4, 1661},
    {"W 460 x 82,0", 104.7, 37157, 1836.4, 1862},
    {"W 460 x 89,0", 114.1, 41105, 2019.4, 2093},
    {"W 460 x 97,0", 123.4, 44658, 2187.4, 2283},
    {"W 460 x 106,0", 135.1, 48978, 2394.6, 2515},
    {"W 530 x 66,0", 83.6, 34971, 1558.0, 857},
    {"W 530 x 72,0", 91.6, 39969, 1755.9, 1615},
    {"W 530 x 74,0", 95.1, 40969, 1804.9, 1041},
    {"W 530 x 82,0", 104.5, 47569, 2058.5, 2028},
    {"W 530 x 85,0", 107.7, 48453, 2099.8, 1263},
    {"W 530 x 92,0", 117.6, 55157, 2359.8, 2379},
    {"W 530 x 101,0", 130.0, 62198, 2640.4, 2693},
    {"W 530 x 109,0", 139.7, 67226, 2847.0, 2952},
    {"W 610 x 101,0", 130.3, 77003, 2922.7, 2951},
    {"W 610 x 113,0", 145.3, 88196, 3312.9, 3426},
    {"W 610 x 125,0", 160.1, 99184, 3697.3, 3933},
    {"W 610 x 140,0", 179.3, 112619, 4173.1, 4515},
    {"W 610 x 155,0", 198.1, 129583, 4749.1, 10783},
    {"W 610 x 174,0", 222.8, 147754, 5383.3, 12374}
};

StructuralModel blank(const model::Section& section, double fy = 345e6) {
    StructuralModel m;
    model::Material s;
    s.name = "Aço", s.e = 200e9, s.poisson = 0.3, s.strengthTension = s.strengthCompression = fy, s.unitWeight = 77e3;
    EXPECT_FALSE(m.putMaterial(s));
    auto own = section;
    own.id = 0;
    EXPECT_FALSE(m.putSection(own));
    return m;
}
model::Section byName(const std::string& name) {
    for (const auto& s : catalog())
        if (s.name == name) return s;
    ADD_FAILURE() << name;
    return {};
}
void join(StructuralModel& m, int a, int b) {
    int id = 0;
    EXPECT_FALSE(m.addElement(a, b, &id));
    EXPECT_FALSE(m.assign({id}, 1, 1));
}
model::Load load(model::LoadType type, double value) {
    model::Load l;
    l.type = type, l.value = value;
    return l;
}
template <class R>
std::vector<MemberDesign> verify(const StructuralModel& m, const R& r, double factor = 1) {
    return designMembers<R>(m, {{&r, factor, "C1"}}, {r.spans, false});
}
const Check* find(const MemberDesign& d, const std::string& name) {
    for (const auto& c : d.checks)
        if (c.name == name) return &c;
    return nullptr;
}
double step(const Capacity& c, const std::string& start) {
    for (const auto& [name, value] : c.steps)
        if (name.starts_with(start)) return value;
    ADD_FAILURE() << start;
    return 0;
}
}

TEST(SteelCatalog, MatchesTheManufacturersTable) {
    int seen = 0;
    double worst = 0;
    for (const auto& row : kListed) {
        const auto p = named(row.name);
        const auto check = [&](double mine, double listed, const char* what) {
            if (!(listed > 0)) return;
            worst = std::max(worst, std::abs(mine / listed - 1));
            EXPECT_NEAR(mine, listed, 0.006 * listed) << row.name << " " << what;
        };
        check(p.area * 1e4, row.a, "A"), check(p.ix * 1e8, row.ix, "Ix"), check(p.zx * 1e6, row.zx, "Zx"), check(p.iy * 1e8, row.iy, "Iy");
        ++seen;
    }
    std::cout << "[perfis] " << seen << " conferidos, maior diferença " << worst * 100 << "%\n";
    EXPECT_GE(seen, 85);
    // Torção e empenamento, de outras fontes.
    within(named("W 310 x 52,0").j * 1e8, 31.81, 0.5, "J do W 310 x 52 (cm4)");
    within(named("HP 310 x 93,0").j * 1e8, 77.33, 0.5, "J do HP 310 x 93 (cm4)");
    within(named("W 150 x 37,1").cw * 1e12, 39930, 0.5, "Cw do W 150 x 37,1 (cm6)");
    for (const auto& s : catalog()) EXPECT_TRUE(profileOf(s)) << s.name;
}

TEST(SteelProfile, PlasticModuliAndWarpingFollowTheGeometry) {
    // Perfis de cantos vivos, somados em fatias finas.
    const auto plastic = [](const std::vector<std::array<double, 4>>& boxes, bool vertical) {  // x0, x1, y0, y1
        const int n = 4000;
        double low = 1e9, high = -1e9;
        for (const auto& b : boxes) low = std::min(low, b[vertical ? 0 : 2]), high = std::max(high, b[vertical ? 1 : 3]);
        std::vector<double> area(n);
        double total = 0;
        const double h = (high - low) / n;
        for (int i = 0; i < n; ++i) {
            const double at = low + (i + 0.5) * h;
            for (const auto& b : boxes)
                if (at > b[vertical ? 0 : 2] && at < b[vertical ? 1 : 3]) area[i] += h * (vertical ? b[3] - b[2] : b[1] - b[0]);
            total += area[i];
        }
        double run = 0, axis = low;
        for (int i = 0; i < n && run < total / 2; ++i) run += area[i], axis = low + (i + 1) * h;
        double z = 0;
        for (int i = 0; i < n; ++i) z += area[i] * std::abs(low + (i + 0.5) * h - axis);
        return z;
    };
    const auto u = *profileOf(shaped("u", {200, 75, 8, 12}));
    const std::vector<std::array<double, 4>> channel{{0, .008, 0, .2}, {.008, .075, 0, .012}, {.008, .075, .188, .2}};
    EXPECT_NEAR(u.zx, plastic(channel, false), 0.003 * u.zx);
    EXPECT_NEAR(u.zy, plastic(channel, true), 0.003 * u.zy);
    // U de mesas curtas: o eixo plástico cai na alma.
    const auto narrow = *profileOf(shaped("u", {300, 40, 12, 8}));
    EXPECT_NEAR(narrow.zy, plastic({{0, .012, 0, .3}, {.012, .04, 0, .008}, {.012, .04, .292, .3}}, true), 0.003 * narrow.zy);
    const auto i = *profileOf(shaped("i", {300, 150, 8, 12}));
    const std::vector<std::array<double, 4>> beam{{0, .15, 0, .012}, {0, .15, .288, .3}, {.071, .079, .012, .288}};
    EXPECT_NEAR(i.zx, plastic(beam, false), 0.003 * i.zx);
    EXPECT_NEAR(i.zy, plastic(beam, true), 0.003 * i.zy);
    const auto box = *profileOf(shaped("rectangular_tube", {100, 200, 8}));
    EXPECT_NEAR(box.zx, plastic({{0, .1, 0, .008}, {0, .1, .192, .2}, {0, .008, .008, .192}, {.092, .1, .008, .192}}, false), 0.003 * box.zx);
    EXPECT_NEAR(box.zy, plastic({{0, .1, 0, .008}, {0, .1, .192, .2}, {0, .008, .008, .192}, {.092, .1, .008, .192}}, true), 0.003 * box.zy);
    // U: empenamento e centro de cisalhamento integrando a área setorial na linha média.
    const double b = .071, h = .188, tf = .012, tw = .008, e = 3 * b * b * tf / (6 * b * tf + h * tw);
    double cw = 0;
    const int n = 20000;
    for (int k = 0; k < n; ++k) {
        const double s = (k + 0.5) / n;
        const double web = e * h / 2 * s, flange = h / 2 * (e - b * s);  // meia alma e uma mesa
        cw += 2 * (web * web * tw * (h / 2) / n + flange * flange * tf * b / n);
    }
    EXPECT_NEAR(u.cw, cw, 1e-3 * cw);
    // Cantoneira de abas iguais: a menor inércia é a do eixo da diagonal.
    const auto l = *profileOf(shaped("l", {100, 100, 10}));
    EXPECT_NEAR(std::sqrt(l.imin / l.area), 0.0196, 0.0004);
}

TEST(SteelStrength, CompressionMatchesPublishedExamples) {
    const auto w150 = named("W 150 x 37,1");
    const auto a = compression(w150, kA36, 3, 0, 3), b = compression(w150, kA36, 3, 3, 3);
    within(a.value / 1e3, 958.2, 0.3, "W 150 x 37,1 A36, 3 m, travado em y (kN)");
    EXPECT_EQ(a.mode, "flambagem por torção");
    within(b.value / 1e3, 786.5, 0.3, "W 150 x 37,1 A36, 3 m (kN)");
    within(compression(named("W 310 x 21,0"), kA36, 3, 3, 3).value / 1e3, 171.4, 0.6, "W 310 x 21 A36, 3 m (kN)");
    // Alma esbelta: largura efetiva da edição de 2024.
    const auto w610 = *profileOf(shaped("w", {599, 178, 10, 12.8, 16.2}));
    const auto c = compression(w610, kA36, 1, 1, 1);
    within(step(c, "Área efetiva") * 1e4, 96.87, 0.3, "W 610 x 82 A36, área efetiva (cm2)");
    within(c.value / 1e3, 2102.5, 0.3, "W 610 x 82 A36, 1 m (kN)");
    within(compression(named("HP 310 x 93,0"), kG50, 3.2, 3.2, 3.2).value / 1e3, 3248.8, 0.3, "HP 310 x 93 grau 50, 3,2 m (kN)");
    // Euler puro nas esbeltas, e o aço deixa de importar.
    const auto thin = compression(named("W 310 x 21,0"), kG50, 3, 5, 0);
    const auto p = named("W 310 x 21,0");
    EXPECT_NEAR(thin.value, 0.877 * kPi * kPi * kModulus * p.iy / 25 / kGammaYield, 1);
}

TEST(SteelStrength, ChannelsAnglesAndTubesInCompression) {
    // U: a flexo-torção manda abaixo de Nex e de Nez.
    const auto u = *profileOf(shaped("u", {200, 75, 8, 12}));
    const auto c = compression(u, kA36, 4, 0, 4);
    EXPECT_EQ(c.mode, "flambagem por flexo-torção");
    const double r0 = (u.ix + u.iy) / u.area + u.x0 * u.x0;
    const double nex = kPi * kPi * kModulus * u.ix / 16, nez = (kPi * kPi * kModulus * u.cw / 16 + kShearModulus * u.j) / r0;
    const double ne = u.area * kA36.fy / std::pow(step(c, "Esbeltez reduzida"), 2);
    // Raiz da equação do segundo grau do equilíbrio.
    EXPECT_NEAR((ne - nex) * (ne - nez) - ne * ne * u.x0 * u.x0 / r0, 0, 1e-6 * nex * nez);
    EXPECT_LT(ne, std::min(nex, nez));
    // Cantoneira por uma aba: comprimento equivalente 72 r + 0,75 L e, passando de L/r = 80, 32 r + 1,25 L.
    const auto l = *profileOf(shaped("l", {76.2, 76.2, 7.9}));
    const double r = l.rx();
    EXPECT_NEAR(step(compression(l, kA36, 60 * r, 60 * r, 0, true), "Comprimento"), (72 + 45) * r, 1e-9);
    EXPECT_NEAR(step(compression(l, kA36, 100 * r, 100 * r, 0, true), "Comprimento"), (32 + 125) * r, 1e-9);
    EXPECT_LT(compression(l, kA36, 60 * r, 60 * r, 0, true).value, compression(l, kA36, 60 * r, 60 * r, 0, false).value);
    // Tubo sem flambagem local: só a curva.
    const auto tube = *profileOf(shaped("circular_tube", {114.3, 6.3}));
    const auto t = compression(tube, kG50, 3, 3, 3);
    const double slender = std::sqrt(tube.area * kG50.fy * 9 / (kPi * kPi * kModulus * tube.ix));
    EXPECT_NEAR(t.value, std::pow(0.658, slender * slender) * tube.area * kG50.fy / kGammaYield, 1);
    EXPECT_FALSE(compression(*profileOf(shaped("circular_tube", {1000, 3})), kG50, 3, 3, 3).error.empty());
    // Mais comprida nunca resiste mais, em nenhuma família.
    for (const auto& p : {u, l, tube, named("W 200 x 26,6"), *profileOf(shaped("rectangular_tube", {100, 200, 4}))}) {
        double last = 1e30;
        for (double length = 0.1; length < 12; length += 0.1) {
            const double now = compression(p, kG50, length, length, length).value;
            ASSERT_LE(now, last * (1 + 1e-9)) << length;
            last = now;
        }
    }
}

TEST(SteelStrength, BendingMatchesPublishedExamples) {
    within(bendingStrong(named("W 360 x 32,9"), kG50, 0, 1).value / 1e3, 171.7, 0.3, "W 360 x 32,9 grau 50, travado (kN.m)");
    within(bendingStrong(named("W 460 x 52,0"), kG50, 0, 1).value / 1e3, 343.7, 0.3, "W 460 x 52 grau 50, travado (kN.m)");
    // VS 650 x 98: o exemplo divide por kc onde a expressão multiplica (λr 43,6 em vez de 19,7) e chega a 844 kN.m;
    // com o λr certo dá menos.
    const auto vs = *profileOf(shaped("i", {650, 300, 8, 12.5}));
    const auto v = bendingStrong(vs, {300e6, 400e6}, 0, 1);
    within(step(v, "Momento de plastificação") / 1e3, 951.6, 0.1, "VS 650 x 98, Mpl (kN.m)");
    EXPECT_LT(v.value / 1e3, 844.2);
    EXPECT_GT(v.value / 1e3, 780);
    // Mesa não compacta: reta entre Mpl e 0,7 W fy, com a conta feita à parte (λ 11,76, λp 9,15, λr 23,89).
    const auto hp = bendingStrong(named("HP 310 x 93,0"), kG50, 0, 1);
    EXPECT_EQ(hp.mode, "flambagem da mesa (FLM)");
    EXPECT_NEAR(hp.value / 1e3, 424.8, 0.5);
}

TEST(SteelStrength, LateralBucklingIsContinuousAndFollowsTheory) {
    const auto p = named("W 310 x 38,7");
    const double g = kShearModulus;
    for (double cb : {1.0, 1.3, 2.3}) {
        const auto c = bendingStrong(p, kG50, 4, cb);
        const double lr = step(c, "Lr"), lp = step(c, "Lp");
        ASSERT_GT(lr, lp);
        // No comprimento Lr, o momento crítico elástico é o de início de escoamento.
        const double critical = cb * kPi / lr * std::sqrt(kModulus * p.iy * (g * p.j + kPi * kPi * kModulus * p.cw / (lr * lr)));
        EXPECT_NEAR(critical, 0.7 * kG50.fy * p.wx, 0.01 * critical) << cb;
        const double before = bendingStrong(p, kG50, lr * 0.9999, cb).value, after = bendingStrong(p, kG50, lr * 1.0001, cb).value;
        EXPECT_NEAR(before, after, 0.01 * before);
        // Bem além: a solução elástica exata.
        const double lb = 2 * lr, exact = cb * kPi / lb * std::sqrt(kModulus * p.iy * (g * p.j + kPi * kPi * kModulus * p.cw / (lb * lb)));
        EXPECT_NEAR(bendingStrong(p, kG50, lb, cb).value, exact / kGammaYield, 0.01 * exact);
        EXPECT_NEAR(bendingStrong(p, kG50, lp * 0.99, cb).value, p.zx * kG50.fy / kGammaYield, 1);
    }
    EXPECT_NEAR(momentFactor(10, 10, 10, 10), 1, 1e-12);
    EXPECT_NEAR(momentFactor(1, 0.75, 1, 0.75), 1.136, 0.001) << "carga uniforme em viga biapoiada";
    EXPECT_NEAR(momentFactor(1, 0.5, 1, 0.5), 1.316, 0.001) << "carga no meio";
    // Nunca aumenta com o comprimento.
    for (const auto& q : {p, *profileOf(shaped("u", {200, 75, 8, 12})), *profileOf(shaped("rectangular_tube", {60, 200, 5})), *profileOf(shaped("l", {76.2, 76.2, 6.4}))}) {
        double last = 1e30;
        for (double lb = 0; lb < 15; lb += 0.1) {
            const double now = bendingStrong(q, kG50, lb, 1).value;
            ASSERT_LE(now, last * (1 + 1e-9)) << lb;
            ASSERT_GT(now, 0);
            last = now;
        }
    }
}

TEST(SteelStrength, ShearTensionAndInteraction) {
    within(shearStrong(named("HP 310 x 93,0"), kG50).value / 1e3, 747, 0.3, "HP 310 x 93 grau 50, cortante (kN)");
    within(shearStrong(named("W 360 x 32,9"), kG50).value / 1e3, 380.9, 0.3, "W 360 x 32,9 grau 50, cortante (kN)");
    // Alma esbelta: 691,6 kN com kv = 5,0 (2008); 5,34 em 2024.
    const auto vs = *profileOf(shaped("i", {650, 300, 8, 12.5}));
    within(shearStrong(vs, {300e6, 400e6}).value / 1e3 * std::sqrt(5.0 / 5.34), 691.6, 0.3, "VS 650 x 98 com o kv de 2008 (kN)");
    const auto l = *profileOf(shaped("l", {50.8, 50.8, 6.4}));
    EXPECT_NEAR(tension(l, kA36, 1).value, l.area * 250e6 / 1.10, 1);
    EXPECT_NEAR(tension(l, kA36, 0.6).value, 0.6 * l.area * 400e6 / 1.35, 1);
    EXPECT_EQ(tension(l, kA36, 0.6).mode, "ruptura da seção líquida");
    EXPECT_NEAR(interaction(20, 100, 45, 100, 9, 100), 0.2 + 8.0 / 9 * 0.54, 1e-12);
    EXPECT_NEAR(interaction(10, 100, 45, 100, 9, 100), 0.05 + 0.54, 1e-12);
    EXPECT_EQ(steelOf(250e6).fu, 400e6);
    EXPECT_EQ(steelOf(345e6).fu, 450e6);
}

TEST(SteelMember, SimpleBeamByHand) {
    auto m = blank(byName("W 310 x 38,7"));
    for (double x : {0.0, 2.0, 6.0}) ASSERT_FALSE(m.addNode(x, false));
    join(m, 1, 2), join(m, 2, 3);
    ASSERT_FALSE(m.setSupport(1, model::kPinned));
    ASSERT_FALSE(m.setSupport(3, model::kRoller));
    ASSERT_FALSE(m.addLoad(load(model::LoadType::Distributed, -20e3), {0, 0}, {6, 0}));
    const auto r = solver::analyze(m, {});
    ASSERT_TRUE(r.results);
    const auto all = verify(m, *r.results);
    ASSERT_EQ(all.size(), 1u) << "dois trechos em linha são uma barra só";
    const auto& d = all[0];
    EXPECT_EQ(d.elements, (std::vector<int>{1, 2}));
    EXPECT_NEAR(d.length, 6, 1e-9);
    EXPECT_NEAR(d.lb, 6, 1e-9);
    const auto* bend = find(d, "Flexão em torno de x");
    ASSERT_TRUE(bend);
    EXPECT_NEAR(bend->demand, 20e3 * 36 / 8, 1);
    EXPECT_NEAR(bend->capacity, bendingStrong(named("W 310 x 38,7"), kG50, 6, 1.136).value, 0.005 * bend->capacity);
    const auto* cut = find(d, "Cortante na alma");
    ASSERT_TRUE(cut);
    EXPECT_NEAR(cut->demand, 60e3, 1);
    const auto* sag = find(d, "Flecha");
    ASSERT_TRUE(sag);
    EXPECT_NEAR(sag->demand, 5 * 20e3 * std::pow(6, 4) / (384 * 200e9 * named("W 310 x 38,7").ix), 1e-5);
    // Travada a cada 2 m, a mesma barra resiste mais; mesa travada inteira, plastifica.
    m.setSteelRules(1, {0, 0, 2}), m.setSteelRules(2, {0, 0, 2});
    const auto braced = verify(m, *r.results);
    EXPECT_GT(find(braced[0], "Flexão em torno de x")->capacity, 1.2 * bend->capacity);
    m.setSteelRules(1, {0, 0, -1}), m.setSteelRules(2, {0, 0, -1});
    EXPECT_NEAR(find(verify(m, *r.results)[0], "Flexão em torno de x")->capacity, named("W 310 x 38,7").zx * 345e6 / 1.1, 1);
    // Os dados da verificação não pedem outro cálculo.
    auto plain = m;
    plain.setSteelRules(1, {}), plain.setSteelRules(2, {});
    EXPECT_TRUE(plain.sameAnalysis(m));
    EXPECT_FALSE(plain == m);
}

TEST(SteelMember, BracingComesFromTheModel) {
    // Viga de 6 m com vigas transversais a cada 2 m; pilares de dois lances.
    auto m = blank(byName("W 310 x 38,7"));
    for (double x : {0.0, 2.0, 4.0, 6.0}) ASSERT_FALSE(m.addNode3d({x, 0, 3}, false));
    ASSERT_FALSE(m.addNode3d({0, 0, 0}, false));
    ASSERT_FALSE(m.addNode3d({6, 0, 0}, false));
    ASSERT_FALSE(m.addNode3d({2, 3, 3}, false));
    ASSERT_FALSE(m.addNode3d({4, 3, 3}, false));
    ASSERT_FALSE(m.addNode3d({0, 0, 7}, false));
    join(m, 1, 2), join(m, 2, 3), join(m, 3, 4), join(m, 5, 1), join(m, 6, 4), join(m, 2, 7), join(m, 3, 8), join(m, 1, 9);
    for (int node : {5, 6, 7, 8}) ASSERT_FALSE(m.setSupport(node, model::kFixed3d));
    ASSERT_FALSE(m.addLoadOnElement(load(model::LoadType::Distributed, -20e3), 1, 0, 2));
    model::Load push = load(model::LoadType::PointForce, -100e3);
    ASSERT_FALSE(m.addLoadOnNode(push, 9));
    const auto r = solver::analyze(m, {});
    ASSERT_TRUE(r.spatial) << (r.errors.empty() ? "" : r.errors.front());
    const auto all = verify(m, *r.spatial);
    const auto of = [&](int element) -> const MemberDesign& {
        for (const auto& d : all)
            if (std::find(d.elements.begin(), d.elements.end(), element) != d.elements.end()) return d;
        ADD_FAILURE();
        return all.front();
    };
    EXPECT_EQ(of(1).elements.size(), 3u);
    EXPECT_NEAR(of(1).lb, 2, 1e-9) << "travada pelas transversais";
    EXPECT_NEAR(of(1).lx, 6, 1e-9) << "elas não seguram na vertical";
    const auto& column = of(4);
    EXPECT_EQ(column.elements.size(), 2u);
    EXPECT_NEAR(column.length, 7, 1e-9);
    EXPECT_NEAR(std::max(column.lx, column.ly), 14, 1e-9) << "ponta de cima solta: K = 2 onde nada segura";
    EXPECT_NEAR(std::min(column.lx, column.ly), 8, 1e-9) << "a viga segura na direção dela; em cima, 4 m em balanço";
    ASSERT_TRUE(find(column, "Compressão"));
    EXPECT_NEAR(find(column, "Compressão")->demand, 100e3, 6e4);
}

TEST(SteelMember, SlabHoldsTheTopFlange) {
    auto m = blank(byName("W 310 x 38,7"));
    model::Material c;
    c.name = "C25", c.e = 28e9, c.poisson = 0.2, c.strengthCompression = 25e6;
    ASSERT_FALSE(m.putMaterial(c));
    for (const auto& p : std::vector<model::Point3>{{0, 0, 3}, {6, 0, 3}, {6, 3, 3}, {0, 3, 3}, {0, 0, 0}, {6, 0, 0}, {6, 3, 0}, {0, 3, 0}}) ASSERT_FALSE(m.addNode3d(p, false));
    join(m, 1, 2), join(m, 2, 3), join(m, 4, 3), join(m, 1, 4);
    for (int i = 1; i <= 4; ++i) {
        join(m, i + 4, i);
        ASSERT_FALSE(m.setSupport(i + 4, model::kFixed3d));
    }
    model::Slab slab;
    slab.corners = {1, 2, 3, 4}, slab.material = 2, slab.thickness = 0.10;
    ASSERT_FALSE(m.putSlab(slab));
    ASSERT_FALSE(m.addLoadOnElement(load(model::LoadType::Distributed, -20e3), 1, 0, 6));
    solver::Options o;
    o.diaphragm = true;
    const auto r = solver::analyze(m, o);
    ASSERT_TRUE(r.spatial);
    const auto all = verify(m, *r.spatial);
    ASSERT_TRUE(all[0].slab);
    // Onde o momento comprime a mesa de baixo (nos apoios), o comprimento destravado continua o vão.
    const auto* bend = find(all[0], "Flexão em torno de x");
    ASSERT_TRUE(bend);
    EXPECT_NEAR(all[0].lb, 6, 1e-9);
    StructuralModel bare = m;
    bare.removeSlab(1);
    const auto without = verify(bare, *r.spatial);
    EXPECT_FALSE(without[0].slab);
    EXPECT_GE(find(without[0], "Flexão em torno de x")->ratio, bend->ratio);
    const auto& column = all[4];
    EXPECT_NEAR(column.lx, 3, 1e-9);
}

TEST(SteelMember, SecondOrderInsideTheBar) {
    // Barra comprimida com carga transversal: B1 = 1/(1 − N/Ne); perto da solução exata (secante).
    auto m = blank(byName("W 200 x 35,9"));
    ASSERT_FALSE(m.addNode(0, false));
    ASSERT_FALSE(m.addNode(5, false));
    join(m, 1, 2);
    ASSERT_FALSE(m.setSupport(1, model::kPinned));
    ASSERT_FALSE(m.setSupport(2, model::kRoller));
    ASSERT_FALSE(m.addLoad(load(model::LoadType::Distributed, -10e3), {0, 0}, {5, 0}));
    model::Load axial = load(model::LoadType::PointForce, -600e3);
    axial.direction = model::LoadDirection::X;
    if (const auto refused = m.addLoad(axial, {5, 0}, {5, 0})) FAIL() << *refused;
    const auto r = solver::analyze(m, {});
    ASSERT_TRUE(r.results);
    const auto one = designMembers<solver::Results>(m, {{&*r.results, 1, "C1"}}, {{}, false}), two = designMembers<solver::Results>(m, {{&*r.results, 1, "C1"}}, {{}, true});
    const double ne = kPi * kPi * kModulus * named("W 200 x 35,9").ix / 25;
    ASSERT_TRUE(find(one[0], "Compressão"));
    EXPECT_NEAR(find(one[0], "Compressão")->demand, 600e3, 1);
    EXPECT_NEAR(find(one[0], "Flexão em torno de x")->demand, 31250 / (1 - 600e3 / ne), 5);
    EXPECT_NEAR(find(two[0], "Flexão em torno de x")->demand, 31250, 5) << "a análise P-Delta já o traz";
    const auto* both = find(one[0], "Esforços combinados");
    ASSERT_TRUE(both);
    EXPECT_GT(both->ratio, find(one[0], "Compressão")->ratio);
    EXPECT_FALSE(one[0].notes.empty());
}

TEST(SteelMember, LightestProfileIsTheLightest) {
    auto m = blank(byName("W 610 x 101,0"));
    ASSERT_FALSE(m.addNode(0, false));
    ASSERT_FALSE(m.addNode(8, false));
    join(m, 1, 2);
    ASSERT_FALSE(m.setSupport(1, model::kPinned));
    ASSERT_FALSE(m.setSupport(2, model::kRoller));
    ASSERT_FALSE(m.addLoad(load(model::LoadType::Distributed, -25e3), {0, 0}, {8, 0}));
    m.setSteelRules(1, {0, 0, 2});
    std::vector<model::Section> list;
    for (const auto& s : catalog())
        if (s.shape == "w") list.push_back(s);
    const auto state = [&](const model::Section& s) {
        auto trial = m;
        auto own = s;
        own.id = 1;
        EXPECT_FALSE(trial.putSection(own));
        const auto r = solver::analyze(trial, {});
        return verify(trial, *r.results)[0];
    };
    const auto r = solver::analyze(m, {});
    const auto* best = lightest<solver::Results>(m, {{&*r.results, 1, "C1"}}, {r.results->spans, false}, {{1}}, list);
    ASSERT_TRUE(best);
    std::cout << "[mais leve] " << best->name << "\n";
    EXPECT_TRUE(state(*best).ok());
    for (const auto& s : list) {
        if (massPerMetre(s) >= massPerMetre(*best) - 1e-9) continue;
        EXPECT_FALSE(state(s).ok()) << s.name;
    }
}

TEST(SteelMember, WhatIsNotAProfileSaysSo) {
    model::Section custom{0, "livre", 30e-4, 4000e-8};
    auto m = blank(custom);
    ASSERT_FALSE(m.addNode(0, false));
    ASSERT_FALSE(m.addNode(4, false));
    join(m, 1, 2);
    ASSERT_FALSE(m.setSupport(1, model::kFixed));
    ASSERT_FALSE(m.addLoad(load(model::LoadType::PointForce, 1e3), {4, 0}, {4, 0}));
    const auto r = solver::analyze(m, {});
    const auto all = verify(m, *r.results);
    ASSERT_EQ(all.size(), 1u);
    EXPECT_FALSE(all[0].verified());
    // Concreto não entra.
    model::Material c;
    c.id = 1, c.name = "C25", c.e = 28e9, c.strengthCompression = 25e6;
    ASSERT_FALSE(m.putMaterial(c));
    EXPECT_TRUE(steelMembers(m).empty());
}

TEST(SteelMember, CrossBracingCountsOnlyInTension) {
    // Quadro articulado com X: a força horizontal vai para as duas diagonais; a que traciona tem de levar tudo.
    auto m = blank(shaped("l", {76.2, 76.2, 6.4}));
    ASSERT_FALSE(m.putSection(byName("W 200 x 35,9")));
    for (const auto& p : std::vector<model::Point>{{0, 0}, {4, 0}, {0, 3}, {4, 3}}) ASSERT_FALSE(m.addNodeAt(p.x, p.y, false));
    for (const auto& [a, b, section] : std::vector<std::array<int, 3>>{{1, 3, 2}, {2, 4, 2}, {3, 4, 2}, {1, 4, 1}, {2, 3, 1}}) {
        int id = 0;
        ASSERT_FALSE(m.addElement(a, b, &id));
        ASSERT_FALSE(m.assign({id}, 1, section));
        ASSERT_FALSE(m.setReleases(id, model::kReleaseMoment, model::kReleaseMoment));
    }
    // Pelas pontas, e não pela ordem de criação.
    const auto between = [&m](int a, int b) {
        for (const auto& [id, e] : m.elements())
            if ((e.start == a && e.end == b) || (e.start == b && e.end == a)) return id;
        return 0;
    };
    const int up = between(1, 4), down = between(2, 3);
    ASSERT_TRUE(up > 0 && down > 0 && up != down);
    ASSERT_FALSE(m.setSupport(1, model::kPinned));
    ASSERT_FALSE(m.setSupport(2, model::kPinned));
    auto push = load(model::LoadType::PointForce, 80e3);
    push.direction = model::LoadDirection::X;
    ASSERT_FALSE(m.addLoad(push, {0, 3}, {0, 3}));
    const auto r = solver::analyze(m, {});
    ASSERT_TRUE(r.results) << (r.errors.empty() ? "" : r.errors.front());
    std::string numbers = "diagonais " + std::to_string(up) + " e " + std::to_string(down) + "; ";  // para a mensagem, se algo não bater
    for (const auto& p : r.results->pieces) numbers += "N" + std::to_string(p.element) + " = " + std::to_string(p.axial((p.s0 + p.s1) / 2)) + "; ";
    const auto free = verify(m, *r.results);
    ASSERT_EQ(free.size(), 5u) << numbers;
    for (const auto& d : free) {
        numbers += d.name + " [" + std::to_string(d.elements.front()) + "] " + d.skipped + ": ";
        for (const auto& c : d.checks) numbers += c.name + " " + std::to_string(c.demand) + "; ";
    }
    // Uma diagonal traciona e a outra comprime.
    const auto at = [](const std::vector<MemberDesign>& all, int id) {
        const MemberDesign* found = nullptr;
        for (const auto& d : all)
            if (d.elements.front() == id) found = &d;
        return found;
    };
    const auto *rising = at(free, up), *falling = at(free, down);
    ASSERT_TRUE(rising && falling) << numbers;
    ASSERT_TRUE(find(*rising, "Tração")) << numbers;
    ASSERT_TRUE(find(*falling, "Compressão")) << numbers;
    EXPECT_FALSE(falling->ok()) << "sem marcar, a comprimida reprova pela esbeltez";
    m.setSteelRules(up, {2.5, 2.5, 0, 0.75, false, true}), m.setSteelRules(down, {2.5, 2.5, 0, 0.75, false, true});
    // Só com a tracionada, F / cos θ = 80 / 0,8 = 100 kN.
    const auto tied = verify(m, *r.results);
    for (int id : {up, down}) {
        const auto* d = at(tied, id);
        ASSERT_TRUE(d) << numbers;
        ASSERT_TRUE(find(*d, "Tração")) << numbers;
        EXPECT_NEAR(find(*d, "Tração")->demand, 100e3, 6e3);
        EXPECT_FALSE(find(*d, "Compressão"));
        ASSERT_TRUE(find(*d, "Esbeltez L/r")) << numbers;
        EXPECT_NEAR(find(*d, "Esbeltez L/r")->capacity, 300, 1e-9);
        EXPECT_TRUE(d->ok()) << (d->failures.empty() ? "" : d->failures.front());
    }
}

TEST(SteelMember, EveryShapeAndRotationGivesFiniteNumbers) {
    const std::vector<model::Section> shapes{shaped("i", {400, 200, 8, 12.5}), shaped("h", {250, 250, 8, 12.5}), byName("W 310 x 38,7"), shaped("u", {200, 75, 8, 12}),
                                             shaped("l", {101.6, 101.6, 9.5}), shaped("rectangular_tube", {100, 200, 6}), shaped("circular_tube", {168.3, 7.1})};
    for (const auto& s : shapes)
        for (double roll : {0.0, kPi / 6, kPi / 2}) {
            auto m = blank(s);
            for (const auto& p : std::vector<model::Point3>{{0, 0, 0}, {0, 0, 3}, {4, 0, 3}, {4, 3, 3}, {4, 3, 0}}) ASSERT_FALSE(m.addNode3d(p, false));
            for (int i = 1; i < 5; ++i) join(m, i, i + 1), m.setRoll(i, roll);
            ASSERT_FALSE(m.setSupport(1, model::kFixed3d));
            ASSERT_FALSE(m.setSupport(5, model::kFixed3d));
            ASSERT_FALSE(m.addLoadOnElement(load(model::LoadType::Distributed, -5e3), 2, 0, 4));
            const auto r = solver::analyze(m, {});
            ASSERT_TRUE(r.spatial) << s.name;
            const auto all = verify(m, *r.spatial);
            ASSERT_EQ(all.size(), 4u);
            for (const auto& d : all) {
                ASSERT_TRUE(d.verified()) << s.name;
                ASSERT_FALSE(d.checks.empty());
                for (const auto& c : d.checks) {
                    EXPECT_TRUE(std::isfinite(c.demand) && std::isfinite(c.capacity) && std::isfinite(c.ratio)) << s.name << " " << c.name;
                    EXPECT_GT(c.capacity, 0) << s.name << " " << c.name;
                }
            }
            const auto demand = [&](const char* name) { return find(all[1], name) ? find(all[1], name)->demand : 0; };
            const double x = demand("Flexão em torno de x"), y = demand("Flexão em torno de y");
            // Deitada, a carga dobra o eixo fraco.
            EXPECT_TRUE(roll == 0 ? x > y : roll < 1 || y > x) << s.name << " " << roll << ": " << x << " " << y;
        }
}
