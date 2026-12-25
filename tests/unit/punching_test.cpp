// Punção conferida com os exemplos resolvidos por Melges (EESC-USP, 1995): laje de 10 cm, d = 8,5 cm,
// pilar de 20 cm em X por 15 em Y, fck 25 MPa, taxa 0,0188.
#include "core/slabs/Punching.h"

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>

using namespace viga::slabs;

namespace {
PunchingInput melges(double force, double mx, double my) {
    PunchingInput in;
    in.column.hull = {{-0.10, -0.075}, {0.10, -0.075}, {0.10, 0.075}, {-0.10, 0.075}};
    in.h = 0.10, in.d = 0.085, in.fck = 25e6, in.cover = 0.01, in.rho = 0.0188;
    in.cases = {{"exemplo", force, {mx, my}}};
    return in;
}
constexpr double kMpa = 1e6;
}

TEST(Punching, InnerColumnMatchesThePublishedExample) {
    const auto r = checkPunching(melges(135e3, 10e3, 12e3));
    EXPECT_EQ(r.place, ColumnPlace::Inner);
    EXPECT_NEAR(r.critical.length, 1.7681, 2e-4);
    EXPECT_NEAR(r.critical.modulus[0], 0.323414, 2e-5);
    EXPECT_NEAR(r.critical.modulus[1], 0.304961, 2e-5);
    EXPECT_NEAR(r.share[0], 0.633, 1e-3);
    EXPECT_NEAR(r.share[1], 0.525, 1e-3);
    EXPECT_NEAR(r.tau / kMpa, 1.372, 1e-3);
    EXPECT_TRUE(r.needsStuds());
}

TEST(Punching, EdgeColumnMatchesThePublishedExample) {
    auto in = melges(100e3, 10e3, 12e3);
    in.inside = [](double x, double) { return x > -0.10 - 1e-9; };  // borda livre em −X, na face do pilar
    const auto r = checkPunching(in);
    EXPECT_EQ(r.place, ColumnPlace::Edge);
    EXPECT_TRUE(r.freeSides[0]);
    EXPECT_NEAR(r.critical.length, 0.8841, 2e-3);
    EXPECT_NEAR(r.critical.modulus[0], 0.171707, 3e-4);
    EXPECT_NEAR(r.critical.modulus[1], 0.201480, 5e-4);
    EXPECT_NEAR(r.critical.offset[0], 0.1829, 4e-4);
    EXPECT_NEAR(r.moment[0], 0, 1e-6);        // F·e* passa do momento: nada sobra
    EXPECT_NEAR(r.share[1], 0.45, 1e-9);      // c2/(2·c1) = 0,375: o menor da tabela
    EXPECT_NEAR(r.tau / kMpa, 1.646, 4e-3);
    // O momento que puxa para fora da borda não ganha o alívio.
    in.cases[0].moment = {-10e3, 0};
    EXPECT_NEAR(checkPunching(in).moment[0], 10e3, 1e-6);
}

TEST(Punching, CornerColumnMatchesThePublishedExample) {
    auto in = melges(50e3, 10e3, 12e3);
    in.inside = [](double x, double y) { return x > -0.10 - 1e-9 && y > -0.075 - 1e-9; };
    const auto r = checkPunching(in);
    EXPECT_EQ(r.place, ColumnPlace::Corner);
    EXPECT_NEAR(r.critical.length, 0.4420, 2e-3);
    EXPECT_NEAR(r.critical.modulus[0], 0.106104, 3e-4);
    EXPECT_NEAR(r.critical.modulus[1], 0.103553, 3e-4);
    EXPECT_NEAR(r.critical.offset[0], 0.1829, 4e-4);
    EXPECT_NEAR(r.critical.offset[1], 0.1725, 4e-4);
    EXPECT_NEAR(r.moment[1], 3375, 25);       // cada borda sozinha: manda a de Y
    EXPECT_NEAR(r.tau / kMpa, 1.532, 4e-3);
}

TEST(Punching, RoundColumnAndOpeningsFollowTheGeometry) {
    PunchingInput in;
    in.column.hull = {{0, 0}}, in.column.radius = 0.20;
    in.h = 0.20, in.d = 0.16, in.fck = 30e6, in.rho = 0.005;
    in.cases = {{"", 300e3, {20e3, 0}}};
    const auto r = checkPunching(in);
    const double whole = std::numbers::pi * (0.40 + 4 * 0.16);
    EXPECT_NEAR(r.critical.length, whole, 1e-3);
    EXPECT_NEAR(r.critical.modulus[0], (0.40 + 4 * 0.16) * (0.40 + 4 * 0.16), 1e-3);  // Wp = (D + 4d)²
    EXPECT_NEAR(r.share[0], 0.60, 1e-9);
    // Abertura vista do centro sob um ângulo de 2·atan(0,3/0,6): esse pedaço do contorno sai.
    in.openings = {{{0.6, -0.3}, {0.9, -0.3}, {0.9, 0.3}, {0.6, 0.3}}};
    const double angle = 2 * std::atan(0.3 / 0.6);
    EXPECT_NEAR(checkPunching(in).critical.length, whole * (1 - angle / (2 * std::numbers::pi)), 0.02);
    // A mais de 8d do pilar, não conta.
    in.openings = {{{1.6, -0.3}, {1.9, -0.3}, {1.9, 0.3}, {1.6, 0.3}}};
    EXPECT_NEAR(checkPunching(in).critical.length, whole, 1e-3);
}

TEST(Punching, StudsCoverTheStressUntilTheSlabCanDoWithoutThem) {
    // 40 × 40, laje de 20 cm, C30: contas à mão.
    PunchingInput in;
    in.column.hull = {{-0.2, -0.2}, {0.2, -0.2}, {0.2, 0.2}, {-0.2, 0.2}};
    in.h = 0.20, in.d = 0.16, in.fck = 30e6, in.rho = 0.008;
    in.cases = {{"", 600e3, {0, 0}}};
    const auto r = checkPunching(in);
    const double u = 1.6 + 4 * std::numbers::pi * 0.16, rd1 = 0.13 * 2 * std::cbrt(100 * 0.008 * 30);
    EXPECT_NEAR(r.plain / kMpa, rd1, 1e-6);  // 1 + √(20/16) passa de 2: vale 2
    EXPECT_NEAR(r.limitFace / kMpa, 0.27 * 0.88 * 30 / 1.4, 1e-6);
    EXPECT_NEAR(r.tauFace / kMpa, 0.6 / (1.6 * 0.16), 1e-3);
    EXPECT_NEAR(r.tau / kMpa, 0.6 / (u * 0.16), 1e-3);
    ASSERT_TRUE(r.needsStuds());
    ASSERT_TRUE(r.failures.empty());
    const auto& s = r.studs;
    EXPECT_NEAR(s.first, 0.08, 1e-9);
    EXPECT_NEAR(s.spacing, 0.12, 1e-9);
    EXPECT_NEAR(s.fywd / kMpa, 300 + 135 * 0.25, 1e-6);
    EXPECT_NEAR(s.required, (r.tau - rd1 * 1e6 / 1.3) * u * 0.12 / (1.5 * s.fywd), 1e-6);
    EXPECT_GE(s.provided, s.required);
    EXPECT_GE(r.tauStuds, r.tau);
    EXPECT_LE(r.tauOuter, r.plain * (1 + 1e-9));
    // Uma linha a menos não bastaria, salvo no mínimo de três.
    if (s.layers > 3) {
        const double shorter = u + 2 * std::numbers::pi * (s.reach() - s.spacing);
        EXPECT_GT(0.6 / (shorter * 0.16), r.plain / kMpa);
    }
    EXPECT_LE((1.6 + 2 * std::numbers::pi * s.reach()) / s.each, 2 * 0.16 + 1e-6);
    EXPECT_EQ(static_cast<int>(studPlaces(in, r).size()), s.count());
    // O limite publicado pelo TQS para laje de 19 cm.
    EXPECT_NEAR(studStrength(0.19) / kMpa, 327, 0.5);
}

TEST(Punching, OverhangLeadsFromTheEdgeToTheInnerColumn) {
    // Quanto mais laje além do pilar de borda, menor a tensão, até a do pilar interno.
    PunchingInput in;
    in.column.hull = {{-0.2, -0.2}, {0.2, -0.2}, {0.2, 0.2}, {-0.2, 0.2}};
    in.h = 0.50, in.d = 0.45, in.fck = 30e6, in.rho = 0.004;
    in.cases = {{"C", 800e3, {20e3, 0}, 0}};
    double last = 1e300;
    for (const double beyond : {0.0, 0.2, 0.5, 0.7, 0.85, 2.0, 6.0}) {
        in.inside = [beyond](double x, double) { return x >= -0.2 - beyond; };
        const auto r = checkPunching(in);
        EXPECT_LE(r.tau, last * (1 + 1e-6)) << beyond;
        last = r.tau;
        // Contorno aberto: dois trechos retos do pilar à borda, o lado do pilar e dois quartos de círculo.
        if (r.open) {
            EXPECT_NEAR(r.critical.length, 2 * (0.4 + beyond) + 0.4 + 2 * std::numbers::pi * 0.45, 0.02) << beyond;
        }
EXPECT_EQ(r.open, beyond > 0.6 && beyond < 0.9) << beyond;  // com 0,5 m o contorno da norma ainda dá menos
    }
    in.inside = {};
    EXPECT_NEAR(checkPunching(in).tau, last, 1e-6 * last);
}

TEST(Punching, SoilInsideTheContourRelievesARaft) {
    // Força menos a pressão dentro do contorno; perto do pilar o concreto resiste 2d/a vezes mais.
    PunchingInput in;
    in.column.hull = {{-0.2, -0.2}, {0.2, -0.2}, {0.2, 0.2}, {-0.2, 0.2}};
    in.h = 0.50, in.d = 0.45, in.fck = 30e6, in.rho = 0.004;
    in.cases = {{"C", 1500e3, {}, 0}};
    const auto plain = checkPunching(in);
    in.cases[0].relief = 150e3;
    const auto held = checkPunching(in);
    double worst = 0;
    for (double a = 0.5 * 0.45; a <= 0.901; a += 0.25 * 0.45) {
        const double area = 0.16 + 4 * 0.4 * a + std::numbers::pi * a * a, u = 1.6 + 2 * std::numbers::pi * a;
        worst = std::max(worst, (1500e3 - 150e3 * area) / (u * 0.45) * a / 0.9);
    }
    EXPECT_NEAR(held.tau, worst, 0.01 * worst);
    EXPECT_LT(held.tau, plain.tau);
    EXPECT_DOUBLE_EQ(held.tauFace, plain.tauFace);  // na face do pilar não há alívio
}
