// Vento (NBR 6123) e paredes (NBR 6120), contra os valores das tabelas e um
// exemplo publicado.
#include "core/actions/Walls.h"
#include "core/actions/Wind.h"

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <map>

namespace {
using namespace viga;
using model::Action;
using model::NodeId;
using model::Point3;
using model::StructuralModel;

// Prédio aporticado: xs e ys são as linhas de pilares; zs, os níveis (o primeiro é a base).
StructuralModel building(const std::vector<double>& xs, const std::vector<double>& ys, const std::vector<double>& zs) {
    StructuralModel m;
    EXPECT_FALSE(m.putMaterial({0, "C25", 25e9, "GPa", 2.6e6, 25e6, 25e3, 0.2}));
    model::Section s{0, "20x50", 0.1, 0.2 * 0.125 / 12};
    s.shape = "rectangle";
    s.dimensions = {0.2, 0.5};
    EXPECT_FALSE(m.putSection(s));
    const auto node = [&](double x, double y, double z) {
        if (const auto found = m.nodeAtPoint({x, y, z})) return *found;
        NodeId id = 0;
        EXPECT_FALSE(m.addNode3d({x, y, z}, false, &id));
        return id;
    };
    const auto bar = [&](Point3 a, Point3 b) {
        int id = 0;
        const NodeId from = node(a.x, a.y, a.z), to = node(b.x, b.y, b.z);  // numerados nesta ordem
        EXPECT_FALSE(m.addElement(from, to, &id));
        EXPECT_FALSE(m.assign({id}, 1, 1));
    };
    for (std::size_t k = 1; k < zs.size(); ++k)
        for (double x : xs)
            for (double y : ys) bar({x, y, zs[k - 1]}, {x, y, zs[k]});
    for (std::size_t k = 1; k < zs.size(); ++k) {
        for (double y : ys)
            for (std::size_t i = 1; i < xs.size(); ++i) bar({xs[i - 1], y, zs[k]}, {xs[i], y, zs[k]});
        for (double x : xs)
            for (std::size_t j = 1; j < ys.size(); ++j) bar({x, ys[j - 1], zs[k]}, {x, ys[j], zs[k]});
    }
    for (double x : xs)
        for (double y : ys) EXPECT_FALSE(m.setSupport(node(x, y, zs[0]), ys.size() > 1 ? model::kFixed3d : model::kFixed));
    return m;
}
// Soma das forças de uma natureza, em X e em Y.
std::pair<double, double> sum(const StructuralModel& m, Action action) {
    double x = 0, y = 0;
    for (const auto& [id, l] : m.loads()) {
        if (l.action != action) continue;
        (l.direction == model::LoadDirection::X ? x : y) += l.value;
    }
    return {x, y};
}
}

TEST(Wind, S2MatchesTheNormTable) {
    // Valores da tabela de S2 da norma, com duas casas.
    const auto rounded = [](int category, char size, double z) {
        return std::round(actions::s2Factor(category, size, z) * 100) / 100;
    };
    EXPECT_DOUBLE_EQ(rounded(1, 'A', 10), 1.10);
    EXPECT_DOUBLE_EQ(rounded(2, 'A', 10), 1.00);
    EXPECT_DOUBLE_EQ(rounded(2, 'B', 10), 0.98);
    EXPECT_DOUBLE_EQ(rounded(3, 'C', 10), 0.88);
    EXPECT_DOUBLE_EQ(rounded(4, 'A', 5), 0.79);
    EXPECT_DOUBLE_EQ(rounded(4, 'B', 5), 0.76);
    EXPECT_DOUBLE_EQ(rounded(4, 'C', 5), 0.73);
    EXPECT_DOUBLE_EQ(rounded(4, 'B', 20), 0.91);
    EXPECT_DOUBLE_EQ(rounded(5, 'A', 10), 0.74);
    EXPECT_DOUBLE_EQ(rounded(5, 'C', 10), 0.67);
    // Abaixo de 5 m vale 5 m; na categoria V, 10 m.
    EXPECT_EQ(actions::s2Factor(4, 'B', 2), actions::s2Factor(4, 'B', 5));
    EXPECT_EQ(actions::s2Factor(5, 'B', 3), actions::s2Factor(5, 'B', 10));
}

TEST(Wind, FacadeCoefficientsFromTheTable) {
    using Pair = std::vector<double>;
    EXPECT_EQ(actions::facadeCoefficients(30, 15, 12), (Pair{0.7, 0.6}));  // na fachada maior
    EXPECT_EQ(actions::facadeCoefficients(15, 30, 12), (Pair{0.7, 0.3}));  // na menor
    EXPECT_EQ(actions::facadeCoefficients(10, 10, 5), (Pair{0.7, 0.4}));
    EXPECT_EQ(actions::facadeCoefficients(10, 10, 40), (Pair{0.8, 0.6}));
    EXPECT_NEAR(actions::facadeCoefficients(17.5, 10, 4).at(1), 0.45, 1e-12);  // a/b = 1,75: metade do caminho
    EXPECT_TRUE(actions::facadeCoefficients(10, 10, 61).empty());
    EXPECT_TRUE(actions::facadeCoefficients(41, 10, 20).empty());
}

TEST(Wind, PublishedExample) {
    // calculacivil.com, "Wind loads to NBR 6123:2023": 30 x 15 x 12 m, categoria IV,
    // V0 = 40 m/s, S1 = S3 = 1. Forças: 67,0; 70,1; 77,6; 41,7 kN; total 256 kN; 1820 kN·m.
    const auto m = building({0, 5, 10, 15}, {0, 10, 20, 30}, {0, 3, 6, 9, 12});
    actions::WindSettings s;
    s.v0 = 40, s.category = 4;
    const auto wind = actions::computeWind(m, s);
    ASSERT_TRUE(wind.errors.empty()) << wind.errors.front();
    ASSERT_EQ(wind.cases.size(), 2u);
    const auto& x = wind.cases[0];  // vento em X bate na fachada de 30 m
    EXPECT_TRUE(x.alongX);
    EXPECT_EQ(x.buildingClass, 'B');
    EXPECT_NEAR(x.coefficient, 1.3, 1e-12);
    ASSERT_EQ(x.levels.size(), 4u);
    const double published[] = {67.0, 70.1, 77.6, 41.7};
    for (int i = 0; i < 4; ++i) EXPECT_NEAR(x.levels[i].force / 1e3, published[i], 0.15);
    EXPECT_NEAR(x.levels[3].s2, 0.852, 5e-4);
    EXPECT_NEAR(x.levels[3].speed, 34.1, 0.05);
    EXPECT_NEAR(x.total / 1e3, 256, 1);
    EXPECT_NEAR(x.moment / 1e3, 1820, 6);

    // Ca informado substitui a tabela.
    s.drag = {1.0, 0};
    EXPECT_NEAR(actions::computeWind(m, s).cases[0].total, x.total / 1.3, 1);
}

TEST(Wind, NodalForcesAddUpAndAreReplaced) {
    auto m = building({0, 4, 8}, {0, 5, 11}, {0, 3, 6});
    model::Load mine;  // carga do usuário: nunca é tocada
    mine.value = -7e3, mine.action = Action::WindXPlus;
    ASSERT_FALSE(m.addLoadOnNode(mine, *m.nodeAtPoint({0, 0, 6})));
    actions::WindSettings s;
    const auto wind = actions::computeWind(m, s);
    ASSERT_TRUE(wind.errors.empty());
    const int created = actions::applyWind(m, wind, s);
    EXPECT_EQ(created, 4 * 2 * 3 * 2);  // sentidos, níveis, filas, barlavento e sotavento
    const auto total = [&](Action a) {
        const auto [x, y] = sum(m, a);
        return std::pair{x, y};
    };
    EXPECT_NEAR(total(Action::WindXPlus).first, wind.cases[0].total, 1);
    EXPECT_NEAR(total(Action::WindXMinus).first, -wind.cases[0].total, 1);
    EXPECT_NEAR(total(Action::WindYPlus).second, wind.cases[1].total, 1);
    EXPECT_NEAR(total(Action::WindYMinus).second, -wind.cases[1].total, 1);
    // A fila do meio (y = 5) recebe metade da fachada; a de y = 0, 2,5/11.
    double middle = 0, edge = 0;
    for (const auto& [id, l] : m.loads()) {
        if (l.action != Action::WindXPlus || l.origin != model::LoadOrigin::Wind) continue;
        const auto at = m.point3d(l.node);
        if (at.z != 6) continue;
        if (at.y == 5) middle += l.value;
        if (at.y == 0) edge += l.value;
    }
    EXPECT_NEAR(middle / edge, 5.5 / 2.5, 1e-9);
    // Refazer não acumula; remover deixa só a carga do usuário.
    s.directions = {true, false, false, false};
    actions::applyWind(m, wind, s);
    EXPECT_EQ(m.loads().size(), 1u + 12u);
    actions::Wind nothing;
    nothing.errors.push_back("remover");
    actions::applyWind(m, nothing, s);
    EXPECT_EQ(m.loads().size(), 1u);
}

// Viga de patamar entre dois pilares, na meia altura do andar: os pilares passam a ter um nó
// no meio e surge um nível que não é piso.
void addLanding(StructuralModel& m, double x, double y0, double y1, double z0, double z1) {
    std::array<NodeId, 2> middle{};
    int k = 0;
    for (double y : {y0, y1}) {
        const NodeId low = *m.nodeAtPoint({x, y, z0}), high = *m.nodeAtPoint({x, y, z1});
        std::vector<int> old;
        for (const auto& [id, e] : m.elements())
            if ((e.start == low && e.end == high) || (e.start == high && e.end == low)) old.push_back(id);
        ASSERT_EQ(old.size(), 1u);
        m.remove({}, old, {});
        ASSERT_FALSE(m.addNode3d({x, y, (z0 + z1) / 2}, false, &middle[k]));
        for (auto [a, b] : {std::pair{low, middle[k]}, std::pair{middle[k], high}}) {
            int id = 0;
            ASSERT_FALSE(m.addElement(a, b, &id));
            ASSERT_FALSE(m.assign({id}, 1, 1));
        }
        ++k;
    }
    int id = 0;
    ASSERT_FALSE(m.addElement(middle[0], middle[1], &id));
    ASSERT_FALSE(m.assign({id}, 1, 1));
}

TEST(Wind, LandingBeamDoesNotTakeTheFacade) {
    // Erro da 0.22 à 0.28: o nível do patamar levava uma faixa de fachada com a largura só
    // dele (4 m de 20 m), e o prédio inteiro perdia vento.
    const auto plain = building({0, 6, 12}, {0, 4, 12, 20}, {0, 3, 6, 9});
    auto stairs = plain;
    for (double z : {0.0, 3.0, 6.0}) addLanding(stairs, 6, 0, 4, z, z + 3);
    actions::WindSettings s;
    const auto expected = actions::computeWind(plain, s), wind = actions::computeWind(stairs, s);
    ASSERT_TRUE(expected.errors.empty());
    ASSERT_TRUE(wind.errors.empty());
    for (std::size_t c = 0; c < 2; ++c) {
        ASSERT_EQ(wind.cases[c].levels.size(), 3u);
        EXPECT_NEAR(wind.cases[c].total, expected.cases[c].total, 1e-6);
        EXPECT_NEAR(wind.cases[c].moment, expected.cases[c].moment, 1e-6);
    }
    // As forças lançadas somam o mesmo e nenhuma cai no nó do patamar.
    actions::applyWind(stairs, wind, s);
    EXPECT_NEAR(sum(stairs, Action::WindXPlus).first, expected.cases[0].total, 1);
    EXPECT_NEAR(sum(stairs, Action::WindYPlus).second, expected.cases[1].total, 1);
    for (const auto& [id, l] : stairs.loads()) EXPECT_NEAR(std::fmod(stairs.point3d(l.node).z, 3.0), 0, 1e-9);
}

TEST(Wind, SetbackUsesTheWidthOfEachStorey) {
    // Dois andares de 20 m de frente e uma torre de 5 m por cima, com 3 m por andar.
    auto m = building({0, 6, 12}, {0, 5, 10, 15, 20}, {0, 3, 6});
    std::map<std::pair<double, double>, NodeId> below;
    for (double x : {0.0, 6.0})
        for (double y : {0.0, 5.0}) below[{x, y}] = *m.nodeAtPoint({x, y, 6});
    for (double z : {9.0, 12.0}) {
        std::map<std::pair<double, double>, NodeId> here;
        const auto bar = [&](NodeId a, NodeId b) {
            int id = 0;
            ASSERT_FALSE(m.addElement(a, b, &id));
            ASSERT_FALSE(m.assign({id}, 1, 1));
        };
        for (const auto& [at, id] : below) {
            ASSERT_FALSE(m.addNode3d({at.first, at.second, z}, false, &here[at]));
            bar(id, here[at]);
        }
        bar(here[{0, 0}], here[{6, 0}]), bar(here[{0, 5}], here[{6, 5}]);
        bar(here[{0, 0}], here[{0, 5}]), bar(here[{6, 0}], here[{6, 5}]);
        below = here;
    }
    actions::WindSettings s;
    s.drag = {1.0, 1.0};
    const auto wind = actions::computeWind(m, s);
    ASSERT_TRUE(wind.errors.empty());
    // Fachada de cada nível no vento em X (m²): 3·20; 1,5·20 + 1,5·5; 3·5; 1,5·5.
    const double area[] = {60, 37.5, 15, 7.5};
    ASSERT_EQ(wind.cases[0].levels.size(), 4u);
    for (int i = 0; i < 4; ++i) {
        const auto& level = wind.cases[0].levels[i];
        EXPECT_NEAR(level.width * level.height, area[i], 1e-9) << i;
        EXPECT_NEAR(level.force, level.pressure * area[i], 1e-6) << i;
    }
}

TEST(Wind, PlaneFrameUsesTheGivenStrip) {
    auto m = building({0, 6}, {0}, {0, 3, 6});
    actions::WindSettings s;
    s.influence = 5, s.facade = 20;
    const auto wind = actions::computeWind(m, s);
    ASSERT_TRUE(wind.errors.empty());
    ASSERT_EQ(wind.cases.size(), 1u);
    EXPECT_EQ(wind.cases[0].across, 20);
    EXPECT_EQ(wind.cases[0].levels[0].width, 5);
    actions::applyWind(m, wind, s);
    EXPECT_FALSE(m.spatial());
    EXPECT_NEAR(sum(m, Action::WindXPlus).first, wind.cases[0].total, 1);
    // Fora das proporções da tabela, pede o Ca em vez de inventar.
    s.facade = 40;
    EXPECT_FALSE(actions::computeWind(m, s).errors.empty());
    s.drag = {1.1, 0};
    EXPECT_TRUE(actions::computeWind(m, s).errors.empty());
}

TEST(Walls, WeightTimesHeight) {
    auto m = building({0, 4}, {0, 5}, {0, 3, 6});
    std::vector<int> first, top;
    for (const auto& [id, e] : m.elements()) {
        if (!m.level(id)) continue;
        (m.point3d(e.start).z < 4 ? first : top).push_back(id);
    }
    ASSERT_EQ(first.size(), 4u);
    // Bloco cerâmico de 14 cm com 2 cm por face: 1,9 kN/m² (NBR 6120, tabela 2).
    const auto& block = actions::masonryTable().at(2);
    EXPECT_EQ(block.thickness, 14);
    EXPECT_EQ(block.weight[2], 1900);
    actions::WallSettings s;
    s.weight = block.weight[2];
    // 3 m entre eixos menos 50 cm de viga.
    EXPECT_NEAR(*actions::wallHeight(m, first[0]), 2.5, 1e-9);
    auto report = actions::applyWalls(m, first, s);
    ASSERT_TRUE(report.errors.empty());
    EXPECT_EQ(report.created, 4);
    EXPECT_NEAR(report.total, 1900 * 2.5 * 18, 1e-6);
    for (const auto& [id, l] : m.loads()) {
        EXPECT_NEAR(l.value, -4750, 1e-9);
        EXPECT_EQ(l.action, Action::Permanent);
        EXPECT_EQ(l.origin, model::LoadOrigin::Wall);
    }
    // Refazer troca; descontar vãos reduz.
    s.height = 2, s.openings = 0.25;
    report = actions::applyWalls(m, {first[0]}, s);
    EXPECT_EQ(m.loads().size(), 4u);
    EXPECT_NEAR(m.loads().rbegin()->second.value, -1900 * 2 * 0.75, 1e-9);

    // Na cobertura não há viga acima: pede a altura, e nada muda.
    s = {};
    s.weight = 1900;
    const auto before = m;
    EXPECT_FALSE(actions::applyWalls(m, {first[0], top[0]}, s).errors.empty());
    EXPECT_FALSE(actions::applyWalls(m, {1}, s).errors.empty());  // pilar
    EXPECT_EQ(m, before);
    EXPECT_EQ(actions::removeWalls(m, first), 4);
    EXPECT_TRUE(m.loads().empty());
}
