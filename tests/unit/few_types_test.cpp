// Poucas seções diferentes (0.35.0): a escolha rápida contra todas as combinações.
#include "core/concrete/Section.h"
#include "core/sizing/Sizing.h"

#include <gtest/gtest.h>

#include <cmath>
#include <random>

using namespace viga::sizing;

namespace {
std::vector<Member> random(unsigned seed, int members, int shapes) {
    std::mt19937 g(seed);
    std::vector<Member> out(static_cast<std::size_t>(members));
    for (auto& m : out) {
        const double need = 1 + 9.0 * (g() % 1000) / 1000;
        for (int k = 0; k < shapes; ++k) {
            // A seção k resiste até k + 1,5: quanto maior, mais concreto e menos aço.
            const double size = k + 1.5;
            Trial t{{0.2, 0.2 + 0.05 * k}, size >= need, {}, {size, 0, 0}};
            t.use.steel = 0.05 * need * need / size * (1 + 0.3 * (g() % 100) / 100);
            m.trials.push_back(t);
        }
    }
    return out;
}
double total(const std::vector<Member>& members, const std::vector<int>& picks, const Prices& p) {
    double sum = 0;
    for (std::size_t i = 0; i < members.size(); ++i)
        if (picks[i] >= 0) sum += members[i].trials[static_cast<std::size_t>(picks[i])].use.cost(p);
    return sum;
}
}

TEST(FewTypes, CloseToEveryCombination) {
    const Prices prices;
    double worst = 0;
    int exact = 0, cases = 0;
    for (unsigned seed = 1; seed <= 40; ++seed) {
        const auto members = random(seed, 14, 10);
        const auto list = fewTypes(members, prices);
        ASSERT_FALSE(list.empty());
        for (const auto& few : list) {
            EXPECT_NEAR(few.cost, total(members, few.picks, prices), 1e-6);
            if (few.types > 4) continue;
            const double best = total(members, choose(members, prices, few.types), prices);
            const double gap = few.cost / best - 1;
            EXPECT_GT(gap, -1e-9);
            worst = std::max(worst, gap), exact += gap < 1e-9, ++cases;
        }
    }
    EXPECT_LT(worst, 0.02);
    EXPECT_GT(exact, cases * 8 / 10);
}

TEST(FewTypes, NeverLeavesAMemberWithoutSection) {
    // Duas peças que não servem na mesma seção: o menor número possível é 2.
    std::vector<Member> members(3);
    members[0].trials = {{{0.14, 0.4}, true, {}, {1, 0, 0}}, {{0.20, 0.4}, false, {}, {1, 0, 0}}};
    members[1].trials = {{{0.14, 0.4}, false, {}, {1, 0, 0}}, {{0.20, 0.4}, true, {}, {2, 0, 0}}, {{0.20, 0.5}, true, {}, {1.5, 0, 0}}};
    members[2].trials = {{{0.14, 0.4}, false, {}, {1, 0, 0}}};  // sem solução: não conta
    const auto list = fewTypes(members, {});
    ASSERT_EQ(list.size(), 1u);
    EXPECT_EQ(list[0].types, 2);
    EXPECT_EQ(list[0].picks, (std::vector<int>{0, 2, -1}));
    EXPECT_TRUE(fewTypes({}, {}).empty());
}

// A busca da linha neutra ficou mais rápida; o resultado tem de ser o da bissecção pura.
TEST(SectionSpeed, SameAsPlainBisection) {
    using namespace viga::concrete;
    std::mt19937 g(7);
    const auto between = [&](double a, double b) { return a + (b - a) * static_cast<double>(g() % 100000) / 100000; };
    for (int k = 0; k < 60; ++k) {
        Params p;
        p.fck = (20 + 5 * static_cast<double>(g() % 7)) * 1e6;
        const double b = between(0.15, 0.4), h = between(b, 1.0), area = between(0.8e-4, 4e-4);
        Section2d s = rectangleSection(b, h);
        for (double z : {-1.0, 1.0})
            for (double y : {-1.0, -0.3, 0.3, 1.0}) s.bars.push_back({z * (b / 2 - 0.04), y * (h / 2 - 0.04), area});
        const auto limit = axialLimits(p, s);
        const double n = between(0.7 * limit[1], 0.9 * limit[0]);
        const double mz = between(5e3, 200e3), my = between(5e3, 100e3);
        const auto at = [&](double angle) {
            double low = 0, high = 1 - 1e-12;
            const double depth = std::abs(h * std::cos(angle)) + std::abs(b * std::sin(angle));
            for (int i = 0; i < 100; ++i) {
                const double middle = (low + high) / 2;
                (resultant(p, s, angle, depth * middle / (1 - middle)).n < n ? low : high) = middle;
            }
            return resultant(p, s, angle, depth * low / (1 - low));
        };
        double low = 0, high = std::acos(-1.0) / 2;
        for (int i = 0; i < 40; ++i) {
            const auto r = at((low + high) / 2);
            (std::atan2(std::max(r.my, 0.0), std::max(r.mz, 0.0)) < std::atan2(my, mz) ? low : high) = (low + high) / 2;
        }
        const auto r = at(low);
        const double wanted = std::hypot(mz, my) / std::hypot(r.mz, r.my);
        EXPECT_NEAR(symmetricRatio(p, s, n, mz, my) / wanted, 1, 1e-5) << k;
    }
}
