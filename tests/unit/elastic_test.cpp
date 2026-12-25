// Vigas e placas sobre base elástica, contra as soluções fechadas de Hetényi (viga) e de Hertz
// (placa infinita), e contra a base rígida.
#include "core/foundations/Elastic.h"
#include "core/foundations/FootingDesign.h"

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>

using namespace viga;
using namespace viga::foundations::elastic;

TEST(Elastic, BeamMatchesHetenyi) {
    // Viga de 10 m com extremos livres e a carga no meio. k por metro e EI dão λL = 2,4: ela não descola.
    const double length = 10, force = 1000e3, ei = 25e9 * 0.4 * 0.6 * 0.6 * 0.6 / 12;
    const double lambda = 0.24, line = 4 * ei * std::pow(lambda, 4), t = lambda * length;
    const auto ts = grid(-length / 2, length / 2, {0}, 0.05);
    const auto field = solveBeam(ts, ei, line, {{0, 0, 0.01, 0}}, {{{force, 0, 0}}, 0});
    ASSERT_TRUE(field);
    const std::size_t mid = ts.size() / 2;
    ASSERT_NEAR(ts[mid], 0, 1e-9);
    const double below = force * lambda / (2 * line) * (std::cosh(t) + std::cos(t) + 2) / (std::sinh(t) + std::sin(t));
    EXPECT_NEAR(field->w[mid], below, 0.005 * below);
    // Momento no meio, pela reação do solo de um lado.
    double moment = 0, up = 0;
    for (std::size_t i = 1; i < ts.size(); ++i) {
        const double q = line * (field->w[i] + field->w[i - 1]) / 2 * (ts[i] - ts[i - 1]), at = (ts[i] + ts[i - 1]) / 2;
        up += q;
        if (at > 0) moment += q * at;
    }
    EXPECT_NEAR(up, force, 1e-3 * force);
    const double theory = force / (4 * lambda) * (std::cosh(t) - std::cos(t)) / (std::sinh(t) + std::sin(t));
    EXPECT_NEAR(moment, theory, 0.01 * theory);
    EXPECT_EQ(field->share, 1);
}

TEST(Elastic, LargePlateMatchesHertz) {
    // w0 = P / (8·√(k·D)), com a correção de Westergaard para a carga espalhada num círculo; a placa
    // tem 12 raios de rigidez relativa de lado.
    const double h = 0.40, e = 28e9, poisson = 0.2, k = 30e6, force = 1500e3;
    const double rigidity = e * h * h * h / 12 / (1 - poisson * poisson), radius = std::pow(rigidity / k, 0.25);
    const auto lines = grid(-6 * radius, 6 * radius, {0}, 0.25);
    const Plate plate(lines, lines, slabs::PlateStiffness::isotropic(rigidity, poisson), k);
    const double side = 0.5;
    const auto field = plate.solve({{0, 0, side, side}}, {{{force, 0, 0}}, 24000});
    ASSERT_TRUE(field);
    const std::size_t n = lines.size(), mid = n / 2 * n + n / 2;
    const double sunk = field->w[mid] - 24000 / k, a = side / std::sqrt(std::numbers::pi), ratio = a / radius;
    const double spread = 1 + (std::log(ratio / 2) + 0.5772 - 1.25) * ratio * ratio / (2 * std::numbers::pi);
    EXPECT_NEAR(sunk, force / (8 * std::sqrt(k * rigidity)) * spread, 0.01 * sunk);
    // Momento sob a carga (Westergaard, carga interna).
    const double moment = force * (1 + poisson) / (4 * std::numbers::pi) * (std::log(2 * radius / a) + 0.5 - 0.5772);
    EXPECT_NEAR(field->mx[mid], moment, 0.04 * moment);
    EXPECT_NEAR(field->mx[mid], field->my[mid], 1e-6 * moment);
    double up = 0;
    for (std::size_t j = 0; j < n; ++j)
        for (std::size_t i = 0; i < n; ++i) up += k * field->w[j * n + i] * plate.tributary(i, j);
    EXPECT_NEAR(up, force + 24000 * std::pow(12 * radius, 2), 1e-6 * up);
}

TEST(Elastic, StiffPlateFollowsTheRigidBaseEvenWhenItLifts) {
    // Placa muito rígida com carga fora do núcleo central: mesma tensão e mesma área comprimida da
    // solução fechada das sapatas rígidas.
    const double a = 3, b = 2, force = 600e3, k = 20e6;
    const Plate plate(grid(-a / 2, a / 2, {0}, 0.05), grid(-b / 2, b / 2, {0}, 0.1), slabs::PlateStiffness::isotropic(1e12, 0.2), k);
    for (const double ex : {0.2, 0.5, 0.8}) {
        const auto field = plate.solve({{0, 0, 0.4, 0.4}}, {{{force, force * ex, 0}}, 0});
        const auto rigid = foundations::contact(a, b, force, ex, 0);
        ASSERT_TRUE(field && rigid);
        EXPECT_NEAR(k * *std::max_element(field->w.begin(), field->w.end()), rigid->peak, 0.01 * rigid->peak) << ex;
        EXPECT_NEAR(field->share, rigid->share, 0.03) << ex;
    }
    EXPECT_FALSE(plate.solve({{0, 0, 0.4, 0.4}}, {{{force, force * 1.6, 0}}, 0}));  // resultante fora da base
}
