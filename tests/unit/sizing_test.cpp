// Sugestão de seções e padronização: escolha das mais baratas e dos tipos comuns.
#include "core/materials/Presets.h"
#include "core/sizing/Sizing.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <set>

using namespace viga;
using sizing::Member;
using sizing::Shape;
using sizing::Trial;

namespace {
Trial trial(double b, double h, bool ok, double concrete, double steel) {
    return {{b, h}, ok, {}, {concrete, steel, 0}};
}
Member member(std::vector<Trial> trials) {
    Member out;
    out.current = trials.front().shape;
    out.trials = std::move(trials);
    return out;
}
int preset(model::StructuralModel& m, const char* piece) {
    int id = 0;
    for (const auto& item : model::presetMaterials())
        if (item.name.find(piece) != std::string::npos) EXPECT_FALSE(m.putMaterial(item, &id));
    return id;
}
// n pilares de 3 m, o i-ésimo com seção b x h, sobre engastes afastados 6 m.
model::StructuralModel columns(const std::vector<Shape>& shapes) {
    model::StructuralModel m;
    const int c25 = preset(m, "C25");
    for (std::size_t i = 0; i < shapes.size(); ++i) {
        const double x = 6.0 * static_cast<double>(i);
        int base = 0, top = 0, bar = 0;
        EXPECT_FALSE(m.addNode3d({x, 0, 0}, false, &base));
        EXPECT_FALSE(m.addNode3d({x, 0, 3}, false, &top));
        EXPECT_FALSE(m.addElement(base, top, &bar));
        const int section = sizing::sectionFor(m, shapes[i]);
        EXPECT_FALSE(m.assign({bar}, c25, section));
        EXPECT_FALSE(m.setSupport(base, model::kFixed3d));
        model::Footing f;
        f.node = base, f.material = c25;
        EXPECT_FALSE(m.putFooting(f));
    }
    return m;
}
}

TEST(Sizing, ChoosesTheCheapestThatPassesByTheGivenPrices) {
    const std::vector<Member> list{
        member({trial(.15, .60, true, 0.54, 40), trial(.15, .40, true, 0.36, 70), trial(.15, .30, false, 0.27, 0),
                trial(.15, .50, true, 0.45, 50)})};
    // 600/12: 804, 1056, —, 870. Aço barato inverte a ordem.
    EXPECT_EQ(sizing::choose(list, {600, 12, 0}), std::vector<int>{0});
    EXPECT_EQ(sizing::choose(list, {3000, 12, 0}), std::vector<int>{1});
    // A que não atende nunca é escolhida, mesmo sendo a mais barata; sem nenhuma, −1.
    EXPECT_EQ(sizing::choose({member({trial(.15, .30, false, 0.1, 1)})}, {}), std::vector<int>{-1});
    EXPECT_NEAR((sizing::Consumption{2, 100, 30}.cost({600, 12, 90})), 1200 + 1200 + 2700, 1e-9);
}

TEST(Sizing, FewTypesCostTheLeastTogether) {
    // Três vigas: a leve quer 40, a média 50, a pesada só aceita 60.
    const auto light = member({trial(.15, .30, false, 0, 0), trial(.15, .40, true, 1.0, 0), trial(.15, .50, true, 1.3, 0),
                               trial(.15, .60, true, 1.5, 0)});
    const auto medium = member({trial(.15, .40, false, 0, 0), trial(.15, .50, true, 1.2, 0), trial(.15, .60, true, 1.4, 0)});
    const auto heavy = member({trial(.15, .50, false, 0, 0), trial(.15, .60, true, 1.6, 0)});
    const std::vector<Member> list{light, medium, heavy};
    const auto shapes = [&](const std::vector<int>& picked) {
        std::vector<double> out;
        for (std::size_t i = 0; i < picked.size(); ++i)
            out.push_back(picked[i] < 0 ? 0 : list[i].trials[static_cast<std::size_t>(picked[i])].shape.h);
        return out;
    };
    EXPECT_EQ(shapes(sizing::choose(list, {})), (std::vector<double>{.40, .50, .60}));
    EXPECT_EQ(shapes(sizing::choose(list, {}, 3)), (std::vector<double>{.40, .50, .60}));
    // Dois tipos: 40+60 custa 4,0 e 50+60 custa 4,1.
    EXPECT_EQ(shapes(sizing::choose(list, {}, 2)), (std::vector<double>{.40, .60, .60}));
    EXPECT_EQ(shapes(sizing::choose(list, {}, 1)), (std::vector<double>{.60, .60, .60}));
    // Uma peça sem solução não impede as outras.
    auto more = list;
    more.push_back(member({trial(.15, .30, false, 0, 0)}));
    const auto picked = sizing::choose(more, {}, 1);
    EXPECT_EQ(picked.back(), -1);
    EXPECT_GE(picked.front(), 0);
    // Sem um tipo que sirva a todas, vale o que atende mais peças.
    const std::vector<Member> apart{member({trial(.20, .30, true, 1, 0)}), member({trial(.20, .40, true, 1, 0)}),
                                    member({trial(.20, .30, true, 1, 0)})};
    EXPECT_EQ(sizing::choose(apart, {}, 1), (std::vector<int>{0, -1, 0}));
}

TEST(Sizing, FindsWholeBeamsAndColumnsAndReusesSections) {
    model::StructuralModel m;
    const int c25 = preset(m, "C25"), steel = preset(m, "A36");
    const int beam = sizing::sectionFor(m, {0.15, 0.40}), column = sizing::sectionFor(m, {0.20, 0.40});
    EXPECT_EQ(sizing::sectionFor(m, {0.15, 0.40}), beam);
    EXPECT_EQ(m.sections().at(beam).name, "Retangular 15x40 cm");
    // Dois pavimentos, dois vãos em X.
    std::vector<int> id;
    for (int k = 0; k <= 2; ++k)
        for (int i = 0; i <= 2; ++i) {
            id.push_back(0);
            ASSERT_FALSE(m.addNode3d({5.0 * i, 0, 3.0 * k}, false, &id.back()));
        }
    std::vector<int> beams, pillars;
    for (int k = 1; k <= 2; ++k)
        for (int i = 0; i < 2; ++i) {
            beams.push_back(0);
            ASSERT_FALSE(m.addElement(id[3 * k + i], id[3 * k + i + 1], &beams.back()));
        }
    for (int i = 0; i <= 2; ++i)
        for (int k = 0; k < 2; ++k) {
            pillars.push_back(0);
            ASSERT_FALSE(m.addElement(id[3 * k + i], id[3 * k + 3 + i], &pillars.back()));
        }
    ASSERT_FALSE(m.assign(beams, c25, beam));
    ASSERT_FALSE(m.assign(pillars, c25, column));
    auto found = sizing::members(m, false, {});
    ASSERT_EQ(found.size(), 2u);
    EXPECT_EQ(found[0].detail.elements, (std::vector<int>{beams[0], beams[1]}));
    EXPECT_NEAR(found[0].length, 10, 1e-9);
    EXPECT_DOUBLE_EQ(found[0].detail.params.fck, 25e6);
    found = sizing::members(m, true, {pillars[1]});
    ASSERT_EQ(found.size(), 1u);
    EXPECT_EQ(found[0].detail.elements, (std::vector<int>{pillars[0], pillars[1]}));
    // Fôrma e concreto: 15x40 com 10 m de viga, 20x40 com 6 m de pilar.
    const auto use = sizing::consumption(sizing::members(m, false, {})[0], {0.15, 0.40}, false, 55);
    EXPECT_NEAR(use.concrete, 0.6, 1e-9);
    EXPECT_NEAR(use.form, 9.5, 1e-9);
    EXPECT_NEAR(sizing::consumption(found[0], {0.20, 0.40}, true, 0).form, 7.2, 1e-9);
    // Pilar que afina: o consumo de hoje é o de cada trecho, e a janela sabe que varia.
    auto tapered = m;
    ASSERT_FALSE(tapered.assign({pillars[1]}, std::nullopt, sizing::sectionFor(tapered, {0.20, 0.30})));
    const auto varied = sizing::members(tapered, true, {pillars[0]});
    ASSERT_EQ(varied.size(), 1u);
    EXPECT_EQ(varied[0].detail.elements.size(), 2u);
    EXPECT_TRUE(varied[0].mixed);
    EXPECT_NEAR(varied[0].now.concrete, 0.20 * 0.40 * 3 + 0.20 * 0.30 * 3, 1e-9);
    EXPECT_FALSE(found[0].mixed);
    // Trocar a seção não mexe no modelo de origem.
    const auto next = sizing::withShape(m, {beams[0]}, {0.15, 0.55});
    EXPECT_TRUE(sizing::hasShape(next, beams[0], {0.15, 0.55}));
    EXPECT_TRUE(sizing::hasShape(m, beams[0], {0.15, 0.40}));
    // O que não é concreto fica de fora, e é dito.
    ASSERT_FALSE(m.assign({beams[2], beams[3]}, steel, std::nullopt));
    std::vector<int> skipped;
    EXPECT_EQ(sizing::members(m, false, {}, &skipped).size(), 1u);
    EXPECT_EQ(skipped.size(), 2u);
}

TEST(Sizing, FootingsShareTheMeasuresOfTheLargestOfTheGroup) {
    const auto m = columns({{.20, .40}, {.20, .40}, {.40, .20}, {.30, .30}, {.20, .60}});
    const double axial[] = {200e3, 260e3, 270e3, 900e3, 950e3};
    const auto loads = [&](int id) {
        foundations::Loads out;
        const double n = axial[id - 1];
        out.soil.push_back({"serviço", {0, 0, n, 0, 0, 0}});
        out.ultimate.push_back({"cálculo", {0, 0, 1.4 * n, 0, 0, 0}});
        return out;
    };
    const auto kinds = [](const std::map<int, model::Footing>& list) {
        std::set<std::tuple<long, long, long>> out;
        for (const auto& [id, f] : list)
            out.insert({std::lround(100 * std::max(f.a, f.b)), std::lround(100 * std::min(f.a, f.b)), std::lround(100 * f.h)});
        return out.size();
    };
    const auto volume = [](const std::map<int, model::Footing>& list) {
        double out = 0;
        for (const auto& [id, f] : list) out += f.a * f.b * f.h;
        return out;
    };
    std::string why;
    double previous = 1e30;
    for (int types : {1, 2, 3, 0}) {
        const auto list = sizing::standardFootings(m, {}, types, loads, &why);
        ASSERT_EQ(list.size(), 5u) << why;
        if (types) EXPECT_LE(kinds(list), static_cast<std::size_t>(types));
        EXPECT_LE(volume(list), previous + 1e-9);
        previous = volume(list);
        for (const auto& [id, f] : list)
            EXPECT_TRUE(foundations::designFooting(m, f, loads(id)).ok()) << "S" << id << ", " << types << " tipos";
    }
    // Com dois tipos, as leves ficam juntas e as pesadas juntas.
    const auto two = sizing::standardFootings(m, {}, 2, loads);
    EXPECT_DOUBLE_EQ(two.at(1).h, two.at(3).h);
    EXPECT_GT(two.at(4).a * two.at(4).b, 2 * two.at(1).a * two.at(1).b);
    // O pilar girado leva a mesma sapata, girada.
    EXPECT_DOUBLE_EQ(two.at(1).a, two.at(3).b);
    EXPECT_DOUBLE_EQ(two.at(1).b, two.at(3).a);
    // Sem solução, diz qual é a sapata.
    const auto none = sizing::standardFootings(m, {}, 1, [&](int id) {
        auto out = loads(id);
        if (id == 2) out.soil[0].reaction[2] = -1e8;
        return out;
    }, &why);
    EXPECT_TRUE(none.empty());
    EXPECT_NE(why.find("S2"), std::string::npos) << why;
}

TEST(Sizing, StartingPricesComeFromTheProjectAndTheStateTable) {
    viga::model::StructuralModel m;
    int c30 = 0;
    for (auto material : model::presetMaterials())
        if (material.name == "Concreto C30 (Ecs, granito)") ASSERT_FALSE(m.putMaterial(material, &c30));
    concrete::Takeoff t;
    t.materials.push_back({c30, "Concreto C30 (Ecs, granito)", 1, 0, 0, 10, 0, 0});
    t.steel = {{0.010, 500, 0, 300}, {0.0125, 500, 0, 100}};
    concrete::Purchase p;  // São Paulo
    const auto sp = sizing::startingPrices(m, p, t);
    EXPECT_EQ(sp.region, "SP");
    EXPECT_FALSE(sp.own);
    // SINAPI 11/2026, SP: C25 543,76 e C40 593,94; C30 560,48 mais 56,79 de lançamento.
    EXPECT_NEAR(sp.classStep, (593.94 - 543.76) / 3, 0.006);
    EXPECT_NEAR(sp.prices.concrete, 560.48 + 56.79 - 16.73, 0.02);
    // Aço armado: 9,97 na bitola de 10 e 8,25 na de 12,5, pela massa.
    EXPECT_NEAR(sp.prices.steel, (300 * 9.97 + 100 * 8.25) / 400, 0.006);
    EXPECT_DOUBLE_EQ(sp.prices.form, 143.52);
    EXPECT_DOUBLE_EQ(sp.prices.forColumns().form, 80.24);
    EXPECT_DOUBLE_EQ(sp.prices.forSlabs().form, 49.02);
    EXPECT_DOUBLE_EQ(sp.prices.forFootings().form, 157.21);
    p.region = "RJ";
    EXPECT_DOUBLE_EQ(sizing::startingPrices(m, p, t).prices.form, 170.17);
    // O preço do usuário vale mais.
    p.materials["Fôrma de viga"] = 100;
    const auto mine = sizing::startingPrices(m, p, t);
    EXPECT_TRUE(mine.own);
    EXPECT_DOUBLE_EQ(mine.prices.form, 100);
    EXPECT_DOUBLE_EQ(mine.prices.forColumns().form, 94.20);
    // Sem tabela e sem preços, os valores de partida de sempre.
    p = {};
    p.region = "";
    const auto none = sizing::startingPrices(m, p, {});
    EXPECT_TRUE(none.region.empty() && !none.own);
    EXPECT_EQ(none.prices, sizing::Prices{});
    // Sem preço próprio, a fôrma dos pilares é a das vigas.
    EXPECT_DOUBLE_EQ(sizing::Prices{}.forColumns().form, sizing::Prices{}.form);
}
