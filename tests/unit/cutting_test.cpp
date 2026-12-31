// Plano de corte, relação de aço e preços.
#include "core/concrete/Cutting.h"
#include "core/concrete/Formulas.h"
#include "core/concrete/Purchase.h"
#include <nlohmann/json.hpp>
#include "core/materials/Presets.h"
#include "persistence/ProjectSerializer.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <algorithm>
#include <future>
#include <random>

using namespace viga;
namespace rc = viga::concrete;

namespace {
// Cada medida sai na quantidade pedida, nenhuma barra passa do comprimento.
void expectExact(const std::vector<rc::Cut>& cuts, const rc::CutPlan& plan) {
    std::map<int, int> need, got;
    for (const auto& cut : cuts) need[cut.length] += cut.quantity;
    int bars = 0;
    for (const auto& pattern : plan.patterns) {
        int used = 0;
        for (const auto& cut : pattern.cuts) got[cut.length] += cut.quantity * pattern.times, used += cut.quantity * cut.length;
        EXPECT_EQ(used + pattern.left, plan.stock);
        EXPECT_GE(pattern.left, 0);
        bars += pattern.times;
    }
    EXPECT_EQ(need, got);
    EXPECT_EQ(bars, plan.bars);
    EXPECT_GE(plan.bars, plan.bound);
}
// O ótimo verdadeiro, por enumeração dos subconjuntos (até 12 peças).
int bruteForce(const std::vector<int>& items, int stock) {
    const std::size_t all = std::size_t{1} << items.size();
    std::vector<std::pair<int, int>> best(all, {99, 0});  // barras e ocupação da última
    best[0] = {0, stock};
    for (std::size_t set = 0; set < all; ++set)
        for (std::size_t i = 0; i < items.size(); ++i) {
            if (set >> i & 1) continue;
            auto next = best[set];
            if (next.second + items[i] <= stock) next.second += items[i];
            else ++next.first, next.second = items[i];
            auto& target = best[set | std::size_t{1} << i];
            target = std::min(target, next);
        }
    return best.back().first;
}
rc::Piece piece(double diameter, int quantity, double length, rc::BarUse use = rc::BarUse::Bottom) {
    rc::Piece p;
    p.place = "V1", p.number = 1, p.use = use;
    p.diameter = diameter, p.grade = rc::steelGrade(diameter, 500e6);
    p.quantity = quantity, p.length = length, p.lap = 0.60;
    return p;
}
}

TEST(Cutting, TheExampleOfTheUserFitsInOneBar) {
    // 200 + 160 + 140 + 2 × 150 + 180 numa barra de 10 m: sobram 20 cm.
    const std::vector<rc::Cut> cuts{{200, 1}, {160, 1}, {140, 1}, {150, 2}, {180, 1}};
    const auto plan = rc::planCuts(cuts, 1000);
    expectExact(cuts, plan);
    EXPECT_EQ(plan.bars, 1);
    EXPECT_TRUE(plan.proven());
    EXPECT_EQ(plan.left(), 20);
    EXPECT_EQ(plan.used(), 980);
    EXPECT_EQ(rc::planCuts({}, 1200).bars, 0);
}

TEST(Cutting, MatchesTheTrueOptimumOfSmallLists) {
    std::mt19937 random(11);
    for (int round = 0; round < 300; ++round) {
        const std::size_t count = 3 + random() % 9;
        const int widest = round % 3 == 0 ? 1200 : round % 3 == 1 ? 700 : 450;
        std::vector<int> items;
        std::vector<rc::Cut> cuts;
        for (std::size_t i = 0; i < count; ++i) {
            items.push_back(80 + static_cast<int>(random() % static_cast<unsigned>(widest - 80)));
            cuts.push_back({items.back(), 1});
        }
        const auto plan = rc::planCuts(cuts, 1200);
        expectExact(cuts, plan);
        ASSERT_EQ(plan.bars, bruteForce(items, 1200)) << "lista " << round;
    }
}

TEST(Cutting, LargeListsReachTheLowerBound) {
    // Listas do tamanho de uma obra: no máximo uma barra acima do que é impossível baixar.
    std::mt19937 random(3);
    int proven = 0;
    for (int round = 0; round < 12; ++round) {
        std::vector<rc::Cut> cuts;
        for (int i = 0; i < 20; ++i) cuts.push_back({90 + static_cast<int>(random() % 700), 1 + static_cast<int>(random() % 60)});
        const auto plan = rc::planCuts(cuts, 1200);
        expectExact(cuts, plan);
        EXPECT_LE(plan.bars, plan.bound + 1);
        proven += plan.proven();
    }
    EXPECT_GE(proven, 10);
}

TEST(Cutting, LongBarsAreSplicedWithTheLap) {
    // 20,18 m com traspasse de 90: uma inteira e 20,18 − 12 + 0,90.
    auto bar = piece(0.008, 2, 20.18);
    bar.lap = 0.90;
    EXPECT_EQ(rc::pieces(bar, 1200), (std::vector<int>{1200, 908}));
    bar.length = 40;
    const auto parts = rc::pieces(bar, 1200);
    int sum = 0;
    for (int part : parts) {
        EXPECT_LE(part, 1200);
        sum += part;
    }
    EXPECT_EQ(sum - 90 * (static_cast<int>(parts.size()) - 1), 4000);
    bar.length = 12;
    EXPECT_EQ(rc::pieces(bar, 1200), std::vector<int>{1200});
    // Arredonda para o centímetro de cima.
    bar.length = 3.2001;
    EXPECT_EQ(rc::pieces(bar, 1200), std::vector<int>{321});
    // α0t = 2 sobre a ancoragem básica: φ10 em C25, boa aderência, 37,7φ.
    const double basic = rc::anchorageLength({}, 0.010, true);
    EXPECT_NEAR(rc::lapLength({}, 0.010, true), std::ceil(2 * basic * 20 - 1e-6) / 20, 1e-12);
}

TEST(Cutting, SeparatesDiameterGradeAndStirrups) {
    auto other = piece(0.010, 3, 4.0);
    other.place = "V2";
    const std::vector<rc::Piece> list{piece(0.010, 4, 4.0), other, piece(0.005, 50, 1.2, rc::BarUse::Stirrup),
                                      piece(0.010, 10, 1.0, rc::BarUse::Stirrup)};
    const auto groups = rc::cutting(list, 12);
    ASSERT_EQ(groups.size(), 2u);
    EXPECT_EQ(groups[0].grade, 600);  // até 5 mm só se vende CA-60
    EXPECT_EQ(groups[0].plan.bars, 5);
    EXPECT_TRUE(groups[0].bars.empty());
    const auto& ten = groups[1];
    EXPECT_EQ(ten.grade, 500);
    ASSERT_EQ(ten.bars.size(), 1u);
    EXPECT_EQ(ten.bars[0].quantity, 7);
    EXPECT_EQ(ten.bars[0].marks, (std::vector<std::string>{"V1 N1", "V2 N1"}));
    ASSERT_EQ(ten.stirrups.size(), 1u);
    // 7 × 4 m + 10 × 1 m = 38 m: 4 barras, com os estribos nas sobras.
    EXPECT_EQ(ten.plan.bars, 4);
    EXPECT_NEAR(ten.netMass, 38 * rc::barMass(0.010), 1e-9);
    EXPECT_NEAR(ten.boughtMass, 48 * rc::barMass(0.010), 1e-9);
}

TEST(Purchase, CostsFollowThePricesOfEachMaterial) {
    model::StructuralModel m;
    int c25 = 0, steel = 0;
    for (const auto& item : model::presetMaterials()) {
        if (item.name.find("C25") != std::string::npos) ASSERT_FALSE(m.putMaterial(item, &c25));
        if (item.name.find("A36") != std::string::npos) ASSERT_FALSE(m.putMaterial(item, &steel));
    }
    EXPECT_TRUE(rc::pricedByVolume(m, c25));
    EXPECT_FALSE(rc::pricedByVolume(m, steel));
    rc::MaterialVolume concrete{c25, m.materials().at(c25).name, 1, 0, 0, 2.5, 6000}, profile{steel, m.materials().at(steel).name, 1, 0, 0, 0.1, 785};
    rc::Purchase p;
    EXPECT_FALSE(rc::materialCost(m, concrete, p));  // sem preço não há custo, e não zero
    EXPECT_FALSE(rc::steelCost(0.010, 500, 100, p));
    p.materials[concrete.name] = 480, p.materials[profile.name] = 9;
    p.steel[rc::steelKey(0.010, 500)] = 7.5;
    EXPECT_NEAR(*rc::materialCost(m, concrete, p), 1200, 1e-9);
    EXPECT_NEAR(*rc::materialCost(m, profile, p), 7065, 1e-9);
    EXPECT_NEAR(*rc::steelCost(0.010, 500, 100, p), 750, 1e-9);
    EXPECT_FALSE(rc::steelCost(0.010, 600, 100, p));
    EXPECT_TRUE(rc::checkPurchase(p).empty());
    p.stock = 0;
    EXPECT_FALSE(rc::checkPurchase(p).empty());
    p.stock = 12, p.steel[rc::steelKey(0.008, 500)] = -1;
    EXPECT_FALSE(rc::checkPurchase(p).empty());
}

// O plano parava por tempo: num prédio grande, mudava de um cálculo para outro.
TEST(Cutting, TheSamePlanEveryTimeEvenWhenTheListIsLarge) {
    std::mt19937 random(11);
    std::vector<rc::Cut> cuts;
    for (int i = 0; i < 260; ++i) cuts.push_back({60 + static_cast<int>(random() % 1100), 1 + static_cast<int>(random() % 40)});
    const auto first = rc::planCuts(cuts, 1200);
    // Em paralelo, com a máquina ocupada e a ordem trocada: antes, menos tempo dava outro plano.
    std::vector<std::future<rc::CutPlan>> others;
    for (int i = 0; i < 4; ++i) others.push_back(std::async(std::launch::async, [cuts, i]() mutable {
        std::mt19937 shuffle(static_cast<unsigned>(i));
        std::shuffle(cuts.begin(), cuts.end(), shuffle);
        return rc::planCuts(cuts, 1200);
    }));
    for (auto& f : others) {
        const auto again = f.get();
        ASSERT_EQ(again.bars, first.bars);
        ASSERT_EQ(again.patterns.size(), first.patterns.size());
        for (std::size_t i = 0; i < first.patterns.size(); ++i) {
            EXPECT_EQ(again.patterns[i].times, first.patterns[i].times);
            EXPECT_EQ(again.patterns[i].left, first.patterns[i].left);
        }
    }
    EXPECT_GE(first.bars, first.bound);
    EXPECT_LE(first.bars, first.bound + 3) << "e continua perto do mínimo possível";
}

TEST(Purchase, PricesAreSavedInTheProject) {
    persistence::Project p;
    EXPECT_EQ(persistence::toJson(p).find("purchase"), std::string::npos);  // só quando há o que lembrar
    p.purchase.stock = 10, p.purchase.useful = 0.3, p.purchase.profileStock = 12;
    p.purchase.materials["Concreto C25"] = 512.35;
    p.purchase.steel[rc::steelKey(0.0125, 500)] = 7.89;
    p.purchase.steel[rc::steelKey(0.005, 600)] = 8.1;
    p.purchase.region = "RJ", p.purchase.wallType = 6, p.purchase.typedWalls = true;
    p.purchase.work["Concreto C25"] = 70, p.purchase.steelWork[rc::steelKey(0.010, 500)] = 3.5;
    const auto text = persistence::toJson(p);
    EXPECT_TRUE(persistence::fromJson(text).purchase == p.purchase);
    // Projeto da versão 0.40 com preços próprios: nada da tabela entra sem o usuário pedir. Sem preços, entra.
    const auto old = [&](bool priced) {
        auto j = nlohmann::json::parse(text);
        auto& w = j["settings"]["purchase"];
        for (const char* key : {"region", "work", "steelWork", "wallType", "typedWalls"}) w.erase(key);
        if (!priced) w["materials"] = w["steel"] = nlohmann::json::array();
        return persistence::fromJson(j.dump()).purchase.region;
    };
    EXPECT_EQ(old(true), "");
    EXPECT_EQ(old(false), "SP");
}
