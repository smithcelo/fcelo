// Solo elástico sob as sapatas: molas no lugar das travas do apoio, e recalques.
#include "core/foundations/FootingDesign.h"
#include "core/materials/Presets.h"
#include "core/solver/Solver.h"
#include "core/solver/Spatial.h"
#include "persistence/ProjectSerializer.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <cmath>
#include <numbers>

using namespace viga;

namespace {
constexpr double kModulus = 25e9, kSide = 0.30, kHeight = 4.0;
const double kInertia = std::pow(kSide, 4) / 12, kArea = kSide * kSide;

void library(model::StructuralModel& m) {
    model::Material c;
    c.name = "Concreto", c.e = kModulus, c.poisson = 0.2, c.strengthCompression = 25e6, c.unitWeight = 25e3;
    ASSERT_FALSE(m.putMaterial(c));
    ASSERT_FALSE(m.putSection({0, "P", 0, 0, "cm2", "cm4", "square", {kSide}, "cm"}));
    ASSERT_FALSE(m.putSection({0, "V", 0, 0, "cm2", "cm4", "rectangle", {0.20, 0.50}, "cm"}));
}
model::Footing footing(int node, double a, double b, double subgrade) {
    model::Footing f;
    f.node = node, f.material = 1, f.a = a, f.b = b, f.h = 0.5, f.subgrade = subgrade;
    return f;
}
// Pilar engastado de 4 m sobre uma sapata de 1,2 × 1,8 m.
model::StructuralModel column(double subgrade) {
    model::StructuralModel m;
    library(m);
    EXPECT_FALSE(m.addNode3d({0, 0, 0}, false));
    EXPECT_FALSE(m.addNode3d({0, 0, kHeight}, false));
    EXPECT_FALSE(m.addElement(1, 2));
    EXPECT_FALSE(m.assign({1}, 1, 1));
    EXPECT_FALSE(m.setSupport(1, model::kFixed3d));
    EXPECT_FALSE(m.putFooting(footing(1, 1.2, 1.8, subgrade)));
    return m;
}
void force(model::StructuralModel& m, int node, double value, model::LoadDirection direction) {
    model::Load load{0, model::LoadType::PointForce, value};
    load.direction = direction;
    const auto error = m.addLoadOnNode(load, node);
    EXPECT_FALSE(error) << *error;
}
solver::Results3d solve(const model::StructuralModel& m) {
    const auto analysis = solver::analyzeSpatial(m);
    EXPECT_TRUE(analysis.results) << (analysis.errors.empty() ? "" : analysis.errors.front());
    return analysis.results.value_or(solver::Results3d{});
}
solver::Six moved(const solver::Results3d& r, int node) {
    for (const auto& d : r.displacements)
        if (d.node == node) return d.value;
    return {};
}
// Pórtico plano de dois vãos: três pilares, vigas no topo, carga distribuída. A sapata do
// meio cede.
model::StructuralModel frame(double subgrade, bool pinned = false) {
    model::StructuralModel m;
    library(m);
    for (int i = 0; i < 3; ++i) {
        EXPECT_FALSE(m.addNodeAt(5.0 * i, 0, false));
        EXPECT_FALSE(m.addNodeAt(5.0 * i, 3, false));
    }
    for (int i = 0; i < 3; ++i) EXPECT_FALSE(m.addElement(2 * i + 1, 2 * i + 2));
    EXPECT_FALSE(m.addElement(2, 4));
    EXPECT_FALSE(m.addElement(4, 6));
    EXPECT_FALSE(m.assign({1, 2, 3}, 1, 1));
    EXPECT_FALSE(m.assign({4, 5}, 1, 2));
    for (int i = 0; i < 3; ++i) EXPECT_FALSE(m.setSupport(2 * i + 1, pinned ? model::kPinned : model::kFixed));
    model::Load load{0, model::LoadType::Distributed, -30e3};
    load.segments = {{4, 0, 5}, {5, 0, 5}};
    EXPECT_FALSE(m.addLoad(load, {0, 3}, {10, 3}));
    for (int i = 0; i < 3; ++i) EXPECT_FALSE(m.putFooting(footing(2 * i + 1, 1.2, 1.2, i == 1 ? subgrade : 0)));
    return m;
}
double reaction(const solver::Results& r, int node) {
    for (const auto& q : r.reactions)
        if (q.node == node) return q.force;
    return 0;
}
double sunk(const solver::Results& r, int node) {
    for (const auto& d : r.displacements)
        if (d.node == node) return d.v;
    return 0;
}
}

TEST(Soil, SettlementAndRockingOfAColumnMatchTheClosedForms) {
    const double kv = 40e6, a = 1.2, b = 1.8, P = 20e3, N = 500e3;
    auto m = column(kv);
    force(m, 2, -N, model::LoadDirection::Y);
    force(m, 2, P, model::LoadDirection::X);
    force(m, 2, 0.5 * P, model::LoadDirection::Depth);
    const auto r = solve(m);
    const auto base = moved(r, 1), top = moved(r, 2);
    const double sink = N / (kv * a * b);
    EXPECT_NEAR(base[2], -sink, 1e-9);
    EXPECT_NEAR(top[2], -sink - N * kHeight / (kModulus * kArea), 1e-9);
    // A base gira com o momento e o topo acompanha: PL³/3EI + PL²/kθ, em cada direção.
    const double bend = std::pow(kHeight, 3) / (3 * kModulus * kInertia);
    const double aboutY = kv * b * a * a * a / 12, aboutX = kv * a * b * b * b / 12;
    EXPECT_NEAR(top[0], P * (bend + kHeight * kHeight / aboutY), 1e-8);
    EXPECT_NEAR(top[1], 0.5 * P * (bend + kHeight * kHeight / aboutX), 1e-8);
    // As reações continuam em equilíbrio com as cargas.
    ASSERT_EQ(r.reactions.size(), 1u);
    const auto& q = r.reactions.front().value;
    EXPECT_NEAR(q[0], -P, 1e-3);
    EXPECT_NEAR(q[1], -0.5 * P, 1e-3);
    EXPECT_NEAR(q[2], N, 1e-2);
    EXPECT_NEAR(std::abs(q[4]), P * kHeight, 1e-1);
    EXPECT_NEAR(std::abs(q[3]), 0.5 * P * kHeight, 1e-1);
    // Sem coeficiente, o apoio não cede; as reações têm os mesmos sinais.
    auto rigid = column(0);
    for (const auto& [id, load] : m.loads()) ASSERT_TRUE(rigid.insertLoad(load));
    const auto s = solve(rigid);
    EXPECT_DOUBLE_EQ(moved(s, 1)[2], 0);
    for (std::size_t i = 0; i < 6; ++i) EXPECT_NEAR(s.reactions.front().value[i], q[i], 0.5) << i;
}

TEST(Soil, RockingBaseLowersTheCriticalLoad) {
    // Coluna livre no topo com mola na base: kL·tan(kL) = kθ·L/EI.
    const double kv = 30e6, N = 100e3;
    auto m = column(kv);
    force(m, 2, -N, model::LoadDirection::Y);
    solver::Options options;
    options.type = solver::AnalysisType::Buckling;
    const auto plane = solver::analyze(m, options);
    ASSERT_TRUE(plane.results && !plane.results->modes.empty());
    solver::SpatialSettings settings;
    settings.type = options.type;
    const auto space = solver::analyzeSpatial(m, settings);
    ASSERT_TRUE(space.results && !space.results->modes.empty());
    const double ei = kModulus * kInertia, spring = kv * 1.8 * std::pow(1.2, 3) / 12 * kHeight / ei;
    double lo = 1e-6, hi = std::numbers::pi / 2 - 1e-9;
    for (int i = 0; i < 100; ++i) {
        const double x = (lo + hi) / 2;
        (x * std::tan(x) < spring ? lo : hi) = x;
    }
    const double critical = lo * lo * ei / (kHeight * kHeight);
    EXPECT_NEAR(plane.results->modes.front().factor * N / critical, 1, 2e-3);
    EXPECT_NEAR(space.results->modes.front().factor * N / critical, 1, 2e-3);
    EXPECT_LT(critical, 0.95 * std::numbers::pi * std::numbers::pi * ei / (4 * kHeight * kHeight));
}

TEST(Soil, SettlementMovesLoadToTheNeighbours) {
    solver::Options options;
    const auto stiff = solver::analyze(frame(0), options), soft = solver::analyze(frame(20e6), options);
    ASSERT_TRUE(stiff.results && soft.results);
    const double before = reaction(*stiff.results, 3), after = reaction(*soft.results, 3);
    EXPECT_LT(after, 0.97 * before);
    EXPECT_GT(reaction(*soft.results, 1), reaction(*stiff.results, 1));
    // Equilíbrio, e o recalque é a reação sobre a rigidez.
    EXPECT_NEAR(after + 2 * reaction(*soft.results, 1), 300e3, 1e-2);
    EXPECT_NEAR(sunk(*soft.results, 3), -after / (20e6 * 1.44), 1e-9);
    // Solo muito rígido devolve o apoio fixo.
    const auto hard = solver::analyze(frame(1e10), options);
    EXPECT_NEAR(reaction(*hard.results, 3), before, 2e-3 * before);
    // P-Delta e grandes deslocamentos usam a mesma mola, com quase os mesmos números.
    for (const auto type : {solver::AnalysisType::PDelta, solver::AnalysisType::LargeDisplacement}) {
        options.type = type;
        const auto other = solver::analyze(frame(20e6), options);
        ASSERT_TRUE(other.results) << (other.errors.empty() ? "" : other.errors.front());
        EXPECT_NEAR(reaction(*other.results, 3), after, 5e-3 * after);
        EXPECT_NEAR(sunk(*other.results, 3), -reaction(*other.results, 3) / (20e6 * 1.44), 1e-7);
    }
    // Apoio articulado continua livre para girar: a mola de giro só vale no engaste.
    options.type = solver::AnalysisType::Linear;
    const auto hinged = solver::analyze(frame(20e6, true), options);
    ASSERT_TRUE(hinged.results);
    for (const auto& q : hinged.results->reactions) EXPECT_DOUBLE_EQ(q.moment, 0);
}

TEST(Soil, SettlementsAndDistortionAreReported) {
    model::StructuralModel m;
    library(m);
    for (double x : {0.0, 4.0, 10.0}) {
        int base = 0, top = 0;
        ASSERT_FALSE(m.addNode3d({x, 0, 0}, false, &base));
        ASSERT_FALSE(m.addNode3d({x, 0, 3}, false, &top));
        int bar = 0;
        ASSERT_FALSE(m.addElement(base, top, &bar));
        ASSERT_FALSE(m.assign({bar}, 1, 1));
        ASSERT_FALSE(m.setSupport(base, model::kFixed3d));
        ASSERT_FALSE(m.putFooting(footing(base, 1.5, 1.5, 24e6)));
    }
    std::map<int, foundations::FootingDesign> designs;
    const double loads[3][2] = {{400e3, 300e3}, {250e3, 380e3}, {300e3, 300e3}};
    int i = 0;
    for (const auto& [id, f] : m.footings()) {
        foundations::Loads own;
        for (int c = 0; c < 2; ++c) own.soil.push_back({"caso " + std::to_string(c), {0, 0, loads[i][c], 0, 0, 0}});
        own.ultimate.push_back({"x", {0, 0, 1.4 * loads[i][0], 0, 0, 0}});
        designs[id] = foundations::designFooting(m, f, own);
        ASSERT_TRUE(designs[id].errors.empty());
        ++i;
    }
    const double k = 24e6 * 2.25;
    EXPECT_NEAR(designs[2].settlement, 380e3 / k, 1e-12);
    EXPECT_EQ(designs[2].settlementCase, "caso 1");
    const auto pairs = foundations::distortions(m, designs);
    ASSERT_EQ(pairs.size(), 3u);
    // No caso 0: (400 − 250)/k em 4 m; os outros pares são menores.
    EXPECT_EQ(pairs.at(1).first, 1);
    EXPECT_EQ(pairs.at(1).second, 2);
    EXPECT_NEAR(pairs.at(1).value(), 150e3 / k / 4, 1e-12);
    EXPECT_NEAR(foundations::estimatedSubgrade(200e3), 24e6, 1e-6);
    // Sem coeficiente de reação não há recalque nem par.
    auto rigid = m.footings().at(1);
    rigid.subgrade = 0;
    foundations::Loads own{{{"x", {0, 0, 300e3, 0, 0, 0}}}, {{"x", {0, 0, 420e3, 0, 0, 0}}}, 0};
    const auto still = foundations::designFooting(m, rigid, own);
    EXPECT_TRUE(still.settlements.empty());
    EXPECT_TRUE(foundations::distortions(m, {{1, still}, {2, designs[2]}}).empty());
}

TEST(Soil, SubgradeIsSavedAndInvalidatesTheAnalysis) {
    persistence::Project p;
    p.model = column(35e6);
    const auto back = persistence::fromJson(persistence::toJson(p));
    EXPECT_DOUBLE_EQ(back.model.footings().begin()->second.subgrade, 35e6);
    EXPECT_TRUE(back.model.sameAnalysis(p.model));
    // Só com solo elástico as medidas da sapata mudam a análise.
    auto other = p.model;
    auto f = other.footings().begin()->second;
    f.a = 1.5;
    ASSERT_FALSE(other.putFooting(f));
    EXPECT_FALSE(other.sameAnalysis(p.model));
    auto rigid = column(0), larger = rigid;
    f = larger.footings().begin()->second;
    f.a = 1.5;
    ASSERT_FALSE(larger.putFooting(f));
    EXPECT_TRUE(larger.sameAnalysis(rigid));
    f.subgrade = 5;
    EXPECT_TRUE(larger.putFooting(f));
}

TEST(Soil, IgnoringTheSoilGivesTheRigidSupportResults) {
    solver::Options options;
    options.soil = false;
    const auto sprung = frame(20e6);
    const auto off = solver::analyze(sprung, options), rigid = solver::analyze(frame(0), {});
    ASSERT_TRUE(off.results && rigid.results);
    for (int node : {1, 3, 5}) EXPECT_DOUBLE_EQ(reaction(*off.results, node), reaction(*rigid.results, node));
    EXPECT_DOUBLE_EQ(sunk(*off.results, 3), 0);
    for (const auto& note : off.results->notes) EXPECT_EQ(note.find("Solo elástico"), std::string::npos) << note;
    EXPECT_DOUBLE_EQ(sprung.footings().at(2).subgrade, 20e6) << "o kv fica guardado no projeto";
    // No espaço também.
    auto m = column(35e6);
    force(m, 2, -400e3, model::LoadDirection::Y);
    force(m, 2, 10e3, model::LoadDirection::Depth);  // fora do plano: cálculo 3D
    options.type = solver::AnalysisType::Linear;
    const auto spatial = solver::analyze(m, options);
    ASSERT_TRUE(spatial.spatial);
    EXPECT_DOUBLE_EQ(moved(*spatial.spatial, 1)[2], 0);
}

TEST(Soil, TheSwitchIsSavedOnlyWhenItSaysSomething) {
    const auto field = [](const std::string& text) {
        const auto j = nlohmann::json::parse(text);
        const auto& a = j.at("settings").at("analysis");
        return a.contains("soil") ? std::optional<bool>(a.at("soil").get<bool>()) : std::nullopt;
    };
    const auto version = [](const std::string& text) {
        return nlohmann::json::parse(text).at("formatVersion").get<std::string>();
    };
    persistence::Project p;
    p.model = column(35e6);
    // Com kv e o solo considerado, o arquivo fica como sempre foi, e um antigo abre assim.
    const std::string as_before = persistence::toJson(p);
    EXPECT_FALSE(field(as_before));
    EXPECT_NE(version(as_before), "16.0");
    EXPECT_TRUE(persistence::fromJson(as_before).analysis.soil);
    // Ignorado: versões anteriores não podem abrir e pendurar o prédio em molas.
    p.analysis.soil = false;
    const std::string off = persistence::toJson(p);
    EXPECT_EQ(field(off), false);
    EXPECT_EQ(version(off), "16.0");
    EXPECT_FALSE(persistence::fromJson(off).analysis.soil);
    // Sem kv: ignorado é o natural; considerar é o que se escreve.
    persistence::Project plain;
    plain.model = column(0);
    plain.analysis.soil = false;
    EXPECT_FALSE(field(persistence::toJson(plain)));
    EXPECT_NE(version(persistence::toJson(plain)), "16.0");
    EXPECT_FALSE(persistence::fromJson(persistence::toJson(plain)).analysis.soil);
    plain.analysis.soil = true;
    EXPECT_EQ(field(persistence::toJson(plain)), true);
    EXPECT_TRUE(persistence::fromJson(persistence::toJson(plain)).analysis.soil);
}
