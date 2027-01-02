// Borda do concreto sob a força horizontal dos chumbadores e da barra de cisalhamento: exemplos publicados, contas à mão e estribos do topo.
#include "core/concrete/Column.h"
#include "core/joints/JointDesign.h"
#include "core/materials/Presets.h"
#include "core/solver/Solver.h"
#include "core/solver/Spatial.h"

#include <gtest/gtest.h>

#include <cmath>
#include <iostream>
#include <random>

using namespace viga;
using namespace viga::joints;
using model::Joint;
using model::JointKind;
using model::StructuralModel;

namespace {
constexpr double kInch = 0.0254, kKip = 4448.22, kSafety = 1.96;
void within(double value, double published, double percent, const char* what) {
    std::cout << "[publicado] " << what << ": " << published << " · SIGMA " << value << "\n";
    EXPECT_NEAR(value, published, percent / 100 * published) << what;
}
const Check* find(const JointDesign& d, const std::string& part) {
    for (const auto& c : d.checks)
        if (c.name.find(part) != std::string::npos) return &c;
    return nullptr;
}
bool says(const JointDesign& d, const std::string& part) {
    return std::any_of(d.notes.begin(), d.notes.end(), [&](const auto& n) { return n.find(part) != std::string::npos; });
}
// Pilar de aço engastado, com forças no topo: strong na altura do perfil, weak na largura, down para baixo.
struct Post {
    StructuralModel m;
    int foot = 0, bar = 0;
    std::shared_ptr<solver::Results3d> results;
    Post(double strong, double weak, double down) {
        int steel = 0, section = 0, top = 0;
        for (const auto& item : model::presetMaterials())
            if (item.name.find("A572") != std::string::npos) EXPECT_FALSE(m.putMaterial(item, &steel));
        for (const auto& item : model::presetSections())
            if (item.name == "W 200 x 35,9") EXPECT_FALSE(m.putSection(item, &section));
        EXPECT_FALSE(m.addNode3d({0, 0, 0}, false, &foot));
        EXPECT_FALSE(m.addNode3d({0, 0, 0.5}, false, &top));
        EXPECT_FALSE(m.addElement(foot, top, &bar));
        EXPECT_FALSE(m.assign({bar}, steel, section));
        EXPECT_FALSE(m.setSupport(foot, model::kFixed3d));
        const bool straight = std::abs(solver::localAxes(m, bar).y.x) > 0.7;  // a altura do perfil corre em x?
        for (const auto& [value, direction] : {std::pair{straight ? strong : weak, model::LoadDirection::X}, std::pair{straight ? weak : strong, model::LoadDirection::Depth}}) {
            if (value == 0) continue;
            model::Load l;
            l.type = model::LoadType::PointForce, l.value = value, l.direction = direction;
            EXPECT_FALSE(m.addLoadOnNode(l, top));
        }
        model::Load l;
        l.type = model::LoadType::PointForce, l.value = -down;
        EXPECT_FALSE(m.addLoadOnNode(l, top));
        const auto r = solver::analyzeSpatial(m, {});
        EXPECT_TRUE(r.results);
        results = std::make_shared<solver::Results3d>(*r.results);
    }
    Ends ends() const { return Ends(m, std::vector<concrete::LoadCase<solver::Results3d>>{{results.get(), 1, "C1"}}); }
    Joint base() const {
        Joint j;
        j.kind = JointKind::Base, j.node = foot, j.bar = bar, j.outside = true, j.anchors = 4, j.anchorSize = 3, j.offset = 0.050, j.edge = 0.050, j.gauge = 0.160;
        j.embedment = 0.40, j.plate = 0.025, j.blockX = 0.50, j.blockY = 0.60, j.fck = 25e6, j.width = 0.30, j.height = 0.42;
        return j;
    }
    JointDesign design(const Joint& j) const { return designJoint(m, j, ends()); }
};
}

// Caltrans, BDM 5.51, tabela do caso 2 (longe dos lados, f'c de 3600 psi, φ = 0,70): cinco diâmetros, contra a borda.
TEST(ConcreteEdge, MatchesTheCaltransTable) {
    const double fck = 3600 * 6894.76;
    for (const auto& [d, c, kips] : {std::tuple{0.5, 4.0, 2.5}, {0.625, 4.5, 3.4}, {0.75, 5.0, 4.2}, {0.875, 6.0, 5.6}, {1.0, 6.5, 6.3}}) {
        const EdgeRow one{c * kInch, 10 * c * kInch, 0, 1, (8 * d + 2) * kInch, d * kInch, 8 * d * kInch};
        within(edgeBreak(one, fck) * kSafety / kKip, kips / 0.70, 4, "borda, um chumbador (kip)");
    }
}

// CivilBay, exemplo de base com barra de cisalhamento de 32 pol num pedestal de 58 pol, f'c de 4,4 ksi: contra a borda da frente, em peça
// estreita, e contra a do lado. Sem o 1,20 da armadura, que o SIGMA não conta.
TEST(ConcreteEdge, MatchesAPublishedShearLug) {
    const double fck = 4400 * 6894.76;
    const EdgeRow ahead{28.626 * kInch, 13.001 * kInch, 32 * kInch, 1, 40 * kInch, 0, 0, 1.5 * kInch};
    within(edgeBreak(ahead, fck) * kSafety / kKip, 2272.0 / 3200 * 0.798 * 81.74, 3, "borda da frente, barra (kip)");
    const EdgeRow side{13.001 * kInch, 100 * kInch, 0, 1, 40 * kInch};
    within(edgeBreak(side, fck) * kSafety / kKip, 27.82, 3, "borda do lado, por metro de barra curta (kip)");
}

// Duas filas: afastadas, a da frente leva metade e a de trás segura tudo; juntas, a da frente leva tudo.
TEST(ConcreteEdge, RowsShareTheForceByTheirDistance) {
    EdgeRow row{0, 0.30, 0.10, 2, 1.0, 0.020, 0.30};
    const auto at = [&](double front) { auto r = row; return r.front = front, edgeBreak(r, 25e6); };
    const auto apart = rowsAgainstEdge(row, 25e6, 40e3, 0.25, 2, 0.30);  // 10 cm da borda, 30 cm entre elas
    const double first = 20e3 / at(0.10), last = 40e3 / at(0.40);
    EXPECT_NEAR(apart.ratio(), std::max(first, last), 1e-9);
    const auto close = rowsAgainstEdge(row, 25e6, 40e3, 0.25, 2, 0.10);  // 20 cm da borda, 10 cm entre elas
    EXPECT_NEAR(close.ratio(), 40e3 / at(0.20), 1e-9);
    EXPECT_NEAR(rowsAgainstEdge(row, 25e6, 40e3, 0.25, 1, 0).ratio(), 40e3 / at(0.25), 1e-9);
    // Conta à mão da fila a 10 cm da borda: 30 + 10 cm de largura, 15 de altura; 0,58·8^0,2·√20 = 3,93, vale 3,7.
    EXPECT_NEAR(at(0.10), 0.40 * 0.15 / (4.5 * 0.01) * 3.7 * 5 * 1000 / kSafety, 5);
}

TEST(ConcreteEdge, NeverNegativeAndGrowsWithTheConcrete) {
    std::mt19937 random(67);
    const auto between = [&](double a, double b) { return std::uniform_real_distribution<>(a, b)(random); };
    for (int i = 0; i < 20000; ++i) {
        EdgeRow w{between(0.02, 0.8), between(0.02, 0.8), between(0, 0.5), 1 + i % 4, between(0.1, 1.2), i % 3 ? between(0.012, 0.05) : 0, between(0.1, 1), i % 3 ? 0 : between(0.01, 0.15)};
        if (w.count > 1 && w.lug > 0) w.lug = 0;
        const double v = edgeBreak(w, 25e6);
        ASSERT_TRUE(std::isfinite(v) && v >= 0) << i;
        EXPECT_NEAR(edgeBreak(w, 36e6), v * 1.2, 1e-6 * v);
        // Mais concreto embaixo nunca enfraquece mais do que o arredondamento da regra da peça estreita.
        auto wide = w;
        wide.side += 0.1;
        EXPECT_GE(edgeBreak(wide, 25e6), v * (1 - 1e-9)) << i << " " << w.front << " " << w.side << " " << w.deep;
    }
    EXPECT_EQ(edgeBreak({0, 0.1}, 25e6), 0);
    EXPECT_EQ(edgeBreak({0.1, -0.1}, 25e6), 0);
}

// Base com a barra de cisalhamento. Força só na altura do perfil: uma chapa. Nos dois sentidos: em cruz, cada chapa com a sua.
TEST(ConcreteEdge, ShearLugByHandAndInCross) {
    const Post one(30e3, 0, 200e3);
    auto j = one.base();
    j.lug = 0.075;
    const auto d = one.design(j);
    ASSERT_TRUE(d.errors.empty());
    const double deep = 0.050, wide = 0.165, limit = 25e6 / kSafety;
    const auto* press = find(d, "Barra de cisalhamento, pressão");
    const auto* edge = find(d, "ruptura da borda pela barra");
    ASSERT_TRUE(press && edge);
    EXPECT_NEAR(press->demand, 30e3, 30);
    EXPECT_NEAR(press->capacity, limit * deep * wide, 1);
    EXPECT_NEAR(edge->demand, 30e3, 30);
    // c1 = 30 − 1,25 = 28,75 cm; lados de 25 − 8,25 = 16,75 cm; fundo 45 cm: não é rasa (1,5 c1 = 43,1).
    const double c = 0.2875, r = 1.5 * c, side = 0.1675, face = 0.50 * 0.45 - wide * deep;
    EXPECT_NEAR(edge->capacity, face / (4.5 * c * c) * (0.7 + 0.3 * side / r) * std::sqrt((r + deep) / 0.45) * 3.7 * 5 * std::pow(287.5, 1.5) / kSafety, 20);
    EXPECT_FALSE(says(d, "em cruz"));
    // Na largura, além do atrito (0,385 × 50 kN): a chapa atravessada não segura; entra a outra.
    const Post both(30e3, 25e3, 50e3);
    const auto x = both.design(j);
    EXPECT_TRUE(says(x, "em cruz"));
    press = find(x, "Barra de cisalhamento, pressão");
    ASSERT_TRUE(press);
    // A mais solicitada das duas: 30 kN em 165 mm, contra 25 kN nos 201 mm da altura do perfil.
    EXPECT_NEAR(press->demand, 30e3, 30);
    EXPECT_NEAR(press->capacity, limit * deep * wide, 1);
    const auto plates = [](const JointDesign& q) { return std::count_if(q.parts.begin(), q.parts.end(), [](const auto& p) { return p.kind == Part::Kind::Plate; }); };
    EXPECT_EQ(plates(x), plates(d) + 1);
    EXPECT_EQ(x.blocks.size(), d.blocks.size() + 2);
    EXPECT_GT(x.mass, d.mass);
    // O atrito segura a da largura: volta a ser uma só.
    EXPECT_FALSE(says(Post(30e3, 25e3, 100e3).design(j), "em cruz"));
    // Contra a borda da frente, mais metade da que corre ao lado dela.
    edge = find(x, "ruptura da borda pela barra");
    ASSERT_TRUE(edge);
    EXPECT_TRUE(std::abs(edge->demand - std::hypot(30e3, 12.5e3)) < 50 || std::abs(edge->demand - std::hypot(25e3, 15e3)) < 50) << edge->demand;
}

// Chumbadores com o corte: borda, arrancamento por trás e os dois com a tração; com a armadura, só os estribos.
TEST(ConcreteEdge, AnchorsInShearByHand) {
    const Post p(20e3, 0, 20e3);
    auto j = p.base();
    j.anchorShear = true;
    const auto d = p.design(j);
    ASSERT_TRUE(d.errors.empty());
    const auto* edge = find(d, "ruptura da borda pelo corte");
    const auto* behind = find(d, "arrancamento por trás");
    ASSERT_TRUE(edge && behind);
    EXPECT_NEAR(behind->demand, 20e3, 20);
    // Filas a 100,5 + 50 = 150,5 mm do centro: 149,5 mm da borda, 301 entre elas. Separadas: metade na da frente, ou tudo na de trás.
    const double half = 0.30, arm = 0.1505, side = 0.25 - 0.08, diameter = anchorSizes()[3].diameter;
    const EdgeRow front{half - arm, side, 0.16, 2, 0.45, diameter, 0.40}, back{half + arm, side, 0.16, 2, 0.45, diameter, 0.40};
    const double a = 10e3 / edgeBreak(front, 25e6), b = 20e3 / edgeBreak(back, 25e6);
    EXPECT_NEAR(edge->ratio, std::max(a, b), 0.003 * std::max(a, b));
    EXPECT_TRUE(find(d, "corte com tração"));
    EXPECT_EQ(d.ties, 0);
    j.blockSteel = true;
    const auto tied = p.design(j);
    EXPECT_FALSE(find(tied, "ruptura da borda"));
    EXPECT_FALSE(find(tied, "arrancamento por trás"));
    // 20 kN, com o braço de 25 + 12,5 mm acima do concreto e 75 mm até o meio dos estribos, e 0,85 × 2 × 149,5 mm.
    EXPECT_NEAR(tied.ties, 20e3 * ((0.0375 + 0.075) / (0.85 * 0.299) + 1) / (500e6 / 1.15), 2e-7);
    EXPECT_TRUE(says(tied, "estribos do topo"));
    for (const auto* q : {&d, &tied}) EXPECT_FALSE(says(*q, "não é verificada"));
}

// Bloco apertado: a borda não segura nenhuma barra, e a sugestão vai direto para a armadura, sem chumbador ou barra maiores à toa.
TEST(ConcreteEdge, SuggestionTurnsToTheTies) {
    const Post p(45e3, 0, 30e3);
    auto j = p.base();
    j.blockX = 0.35, j.blockY = 0.50;
    ASSERT_TRUE(suggestJoint(p.m, j, p.ends()));
    EXPECT_TRUE(j.blockSteel);
    const auto d = p.design(j);
    EXPECT_TRUE(d.ok());
    EXPECT_GT(d.ties, 1e-4);
    // Com bloco largo e força pequena, o concreto basta e nada muda.
    const Post light(8e3, 0, 60e3);
    auto k = light.base();
    k.blockX = k.blockY = 0.80;
    ASSERT_TRUE(suggestJoint(light.m, k, light.ends()));
    EXPECT_FALSE(k.blockSteel);
}

// Os estribos do topo: três nos 15 cm de cima, na bitola que basta.
TEST(ConcreteEdge, TopTiesOfTheColumn) {
    concrete::ColumnDesign c;
    concrete::Lance l;
    l.z0 = 0, l.z1 = 1.2, l.b = 0.4, l.h = 0.5, l.phi = 0.0125, l.phiStirrup = 0.005, l.spacing = 0.15, l.stirrups = 9, l.stirrupMass = 2.7;
    c.lances = {l}, c.stirrupMass = 2.7;
    EXPECT_EQ(concrete::tieTop(c, 0), 0);
    EXPECT_TRUE(c.notes.empty());
    // φ5: três estribos de dois ramos dão 1,18 cm². Não basta para 1,5: φ6,3, com 1,87.
    EXPECT_NEAR(concrete::tieTop(c, 1.5e-4), 0.0063, 1e-9);
    EXPECT_EQ(c.lances[0].stirrups, 9) << "sem a bitola, nada muda";
    EXPECT_EQ(concrete::tieTop(c, 1.1e-4), 0);
    EXPECT_NEAR(c.lances[0].closeTop, 0.15, 1e-12);
    EXPECT_NEAR(c.lances[0].closeSpacing, 0.05, 1e-12);
    EXPECT_EQ(c.lances[0].stirrups, 7 + 3 + 1);
    EXPECT_NEAR(c.stirrupMass, 11 * 0.3, 1e-9);
    EXPECT_EQ(c.notes.size(), 1u);
    EXPECT_EQ(concrete::tieTop(c, 1), -1) << "nem o mais grosso";
}
