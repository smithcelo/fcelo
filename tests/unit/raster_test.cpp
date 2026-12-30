// O pintor rápido da vista 3D: cobertura exata, ordem, traços e resultado igual com qualquer número de faixas.
#include "visualization/Raster.h"

#include <gtest/gtest.h>

#include <cmath>
#include <random>

using viga::view::Raster;

namespace {
double alphaSum(const std::vector<std::uint32_t>& pixels) {
    double sum = 0;
    for (const auto p : pixels) sum += (p >> 24) / 255.0;
    return sum;
}
}

TEST(FastRaster, CoverageIsTheAreaOfTheShape) {
    Raster r;
    std::mt19937 random(7);
    std::uniform_real_distribution<double> at(5, 95);
    for (int k = 0; k < 200; ++k) {
        const std::vector<QPointF> triangle{{at(random), at(random)}, {at(random), at(random)}, {at(random), at(random)}};
        const QPointF u = triangle[1] - triangle[0], v = triangle[2] - triangle[0];
        const double area = std::abs(u.x() * v.y() - u.y() * v.x()) / 2;
        r.begin(100, 100, 1);
        r.polygon(triangle, 0xff000000u);
        const auto& pixels = r.finish();
        // Cada pixel arredonda a 1/255: o erro não passa de meio nível por pixel da borda.
        EXPECT_NEAR(alphaSum(pixels), area, 0.3 + 0.005 * area);
    }
    // Com o dobro de pixels por ponto, quatro vezes a área.
    r.begin(100, 100, 2);
    r.polygon({{10, 10}, {60, 10}, {60, 40}, {10, 40}}, 0xff000000u);
    EXPECT_EQ(r.width(), 200);
    EXPECT_NEAR(alphaSum(r.finish()), 4 * 50 * 30, 1e-6);
}

TEST(FastRaster, BothLobesOfACrossedShapeAreFilled) {
    // Diagrama que troca de sinal: a curva cruza o eixo no meio.
    Raster r;
    r.begin(100, 100, 1);
    r.polygon({{10, 50}, {10, 30}, {90, 70}, {90, 50}}, 0xff000000u);
    const auto& pixels = r.finish();
    EXPECT_NEAR(alphaSum(pixels), 2 * (40 * 20 / 2.0), 3);
    EXPECT_EQ(pixels[45 * 100 + 15] >> 24, 255u);
    EXPECT_EQ(pixels[55 * 100 + 85] >> 24, 255u);
    EXPECT_EQ(pixels[55 * 100 + 15] >> 24, 0u);
}

TEST(FastRaster, ColoursBlendInOrder) {
    Raster r;
    r.begin(10, 10, 1);
    const std::vector<QPointF> all{{0, 0}, {10, 0}, {10, 10}, {0, 10}};
    r.polygon(all, 0xffff0000u);
    r.polygon(all, 0x800000ffu);
    const auto p = r.finish()[55];
    EXPECT_EQ(p >> 24, 255u);
    EXPECT_NEAR((p >> 16) & 0xff, 127, 1);
    EXPECT_NEAR(p & 0xff, 128, 1);
    // Sobre o nada, a cor fica multiplicada pelo alfa.
    r.begin(10, 10, 1);
    r.polygon(all, 0x80ff0000u);
    const auto q = r.finish()[55];
    EXPECT_EQ(q >> 24, 128u);
    EXPECT_NEAR((q >> 16) & 0xff, 128, 1);
}

TEST(FastRaster, LinesDashesAndWhatLeavesTheScreen) {
    Raster r;
    r.begin(200, 50, 1);
    const QPointF straight[] = {{10, 20}, {60, 20}, {110, 20}};
    r.polyline(straight, 3, 2, 0xff000000u);
    EXPECT_EQ(r.shapes(), 1u) << "pontos alinhados viram um traço só";
    EXPECT_NEAR(alphaSum(r.finish()), 200, 1e-3);
    r.begin(200, 50, 1);
    r.polyline(straight, 3, 2, 0xff000000u, true);
    EXPECT_NEAR(alphaSum(r.finish()), 200 * 2.0 / 3, 8 * 2);  // traço de 8, vão de 4
    // Fora da tela, metade fora, com coordenadas enormes ou inválidas: nada quebra.
    r.begin(200, 50, 1);
    r.line({300, 10}, {400, 10}, 3, 0xff000000u);
    EXPECT_TRUE(r.empty());
    r.line({-1e7, 25}, {1e7, 25}, 2, 0xff000000u);
    r.line({std::nan(""), 0}, {10, 10}, 2, 0xff000000u);
    r.line({5, 5}, {5, 5}, 2, 0xff000000u);
    EXPECT_NEAR(alphaSum(r.finish()), 400, 20);
    r.begin(0, 0, 1);
    r.line({0, 0}, {5, 5}, 1, 0xff000000u);
    EXPECT_TRUE(r.finish().empty());
}
