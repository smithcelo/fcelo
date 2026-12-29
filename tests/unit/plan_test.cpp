// Planta de arquitetura em DXF: leitura, posição e pontos em que o cursor gruda.
#include "core/drawing/Plan.h"
#include "core/drawing/Underlay.h"
#include "helpers/DxfSample.h"
#include "persistence/ProjectSerializer.h"

#include <gtest/gtest.h>

#include <cmath>
#include <map>
#include <numbers>
#include <random>

using namespace viga;
using namespace viga::drawing;
using tests::DxfSample;

namespace {
const PlanLayer* layer(const Plan& p, const std::string& name) {
    for (const auto& l : p.layers)
        if (l.name == name) return &l;
    return nullptr;
}
double length(const Plan& p, const std::string& name) {
    double sum = 0;
    for (const auto& l : p.lines)
        if (p.layers[static_cast<std::size_t>(l.layer)].name == name)
            for (std::size_t i = 1; i < l.points.size(); ++i) sum += std::hypot(l.points[i][0] - l.points[i - 1][0], l.points[i][1] - l.points[i - 1][1]);
    return sum;
}
std::string why(const std::string& content) {
    try {
        readPlan(content);
    } catch (const std::runtime_error& e) {
        return e.what();
    }
    return "";
}
}

TEST(Plan, ReadsLinesBlocksTextsAndLayers) {
    const auto p = readPlan(DxfSample().text());
    EXPECT_DOUBLE_EQ(p.metres, 0.01);
    EXPECT_FALSE(p.guessed);
    EXPECT_NEAR(length(p, "PILARES"), 3 * 120, 1e-9);
    EXPECT_NEAR(length(p, "EIXOS"), 1100 + 600, 1e-9);
    // O que está na camada 0 do bloco vai para a camada em que ele foi inserido.
    EXPECT_NEAR(length(p, "ESQUADRIAS"), 80 + 80 * std::numbers::pi / 2, 0.2);
    ASSERT_EQ(p.texts.size(), 1u);
    EXPECT_EQ(p.texts[0].text, "SALÃO");
    ASSERT_NE(layer(p, "RASCUNHO"), nullptr);
    EXPECT_FALSE(layer(p, "RASCUNHO")->shown);
    EXPECT_TRUE(layer(p, "PILARES")->shown);
    // A camada desligada, enorme, não entra no tamanho.
    EXPECT_NEAR(p.high[0] - p.low[0], 1100, 1e-6);
    // Girada 90°, a folha da porta fica na horizontal, para a esquerda da dobradiça.
    bool leaf = false;
    for (const auto& l : p.lines)
        if (l.points.size() == 2 && std::abs(l.points[0][0] - 250200) < 1e-6 && std::abs(l.points[1][0] - 250120) < 1e-6 && std::abs(l.points[1][1] - 700500) < 1e-6) leaf = true;
    EXPECT_TRUE(leaf);
}

TEST(Plan, GuessesTheUnitWhenTheFileDoesNotSayOrSaysNonsense) {
    for (const auto& [k, metres] : {std::pair{1000.0, 0.001}, {100.0, 0.01}, {1.0, 1.0}})
        for (int said : {0, 1}) {  // nada, ou polegadas (o padrão do AutoCAD em inglês)
            DxfSample s;
            s.k = k, s.units = said;
            const auto p = readPlan(s.text());
            EXPECT_TRUE(p.guessed) << k;
            EXPECT_DOUBLE_EQ(p.metres, metres) << k;
        }
}

TEST(Plan, CurvesBulgesMirrorsArraysAndOldPolylines) {
    using D = DxfSample;
    D s;
    s.units = 6, s.k = 1, s.x = s.y = 0;
    // Meia-volta por bulge 1: comprimento π.
    s.more = D::write({{0, "LWPOLYLINE"}, {8, "A"}, {70, "0"}, {10, "0"}, {20, "0"}, {42, "1"}, {10, "2"}, {20, "0"}});
    // A mesma, no formato antigo, com a volta fechada.
    s.more += D::write({{0, "POLYLINE"}, {8, "B"}, {66, "1"}, {70, "1"}, {0, "VERTEX"}, {8, "B"}, {10, "0"}, {20, "0"}, {42, "1"}, {0, "VERTEX"}, {8, "B"}, {10, "2"}, {20, "0"}, {42, "1"}, {0, "SEQEND"}});
    s.more += D::write({{0, "CIRCLE"}, {8, "C"}, {10, "5"}, {20, "3"}, {40, "1"}});
    s.more += D::write({{0, "ELLIPSE"}, {8, "D"}, {10, "5"}, {20, "3"}, {11, "2"}, {21, "0"}, {40, "0.5"}, {41, "0"}, {42, D::n(2 * std::numbers::pi)}});
    // Reta como curva B-spline de grau 1.
    s.more += D::write({{0, "SPLINE"}, {8, "E"}, {71, "1"}, {40, "0"}, {40, "0"}, {40, "1"}, {40, "1"}, {10, "0"}, {20, "0"}, {10, "3"}, {20, "4"}});
    // Desenhada pelo avesso: o X é espelhado.
    s.more += D::write({{0, "ARC"}, {8, "F"}, {10, "-7"}, {20, "2"}, {40, "1"}, {50, "0"}, {51, "90"}, {210, "0"}, {220, "0"}, {230, "-1"}});
    s.more += D::write({{0, "INSERT"}, {8, "G"}, {2, "PORTA"}, {10, "0"}, {20, "0"}, {41, "2"}, {42, "2"}, {70, "3"}, {71, "2"}, {44, "1"}, {45, "1"}});
    s.more += D::write({{0, "LINE"}, {67, "1"}, {8, "PAPEL"}, {10, "0"}, {20, "0"}, {11, "9"}, {21, "9"}});
    const auto p = readPlan(s.text());
    const double pi = std::numbers::pi;
    EXPECT_NEAR(length(p, "A"), pi, 0.01);
    EXPECT_NEAR(length(p, "B"), 2 * pi, 0.02);
    EXPECT_NEAR(length(p, "C"), 2 * pi, 0.02);
    EXPECT_NEAR(length(p, "D"), 9.6884, 0.03);  // elipse de semieixos 2 e 1
    EXPECT_NEAR(length(p, "E"), 5, 1e-6);
    EXPECT_NEAR(length(p, "G"), 6 * 2 * 0.8 * (1 + pi / 2), 0.05);
    EXPECT_EQ(layer(p, "PAPEL"), nullptr) << "a folha de impressão não é a planta";
    for (const auto& l : p.lines)
        if (p.layers[static_cast<std::size_t>(l.layer)].name == "F")
            for (const auto& q : l.points) EXPECT_TRUE(q[0] <= 7 + 1e-9 && q[0] >= 6 - 1e-9 && q[1] >= 2 - 1e-9);
}

TEST(Plan, AxisNamesComeFromTheBlockAttributesInTheRightPlace) {
    using D = DxfSample;
    D s;
    s.units = 6, s.k = 1, s.x = s.y = 0;
    const auto name = [](const char* text, const char* hidden) {
        return D::write({{0, "ATTRIB"}, {8, "EIXOS"}, {10, "4"}, {20, "7.5"}, {40, "0.3"}, {1, text}, {2, "EIXO"}, {70, hidden}});
    };
    s.more = D::write({{0, "INSERT"}, {8, "EIXOS"}, {66, "1"}, {2, "PORTA"}, {10, "4"}, {20, "7"}}) + name("B", "0") + name("INTERNO", "1") + D::write({{0, "SEQEND"}});
    // Centrado, gravado só com o ponto do alinhamento: a largura estimada é 0,6 da altura por letra.
    s.more += D::write({{0, "TEXT"}, {8, "TEXTOS"}, {10, "5"}, {20, "2"}, {11, "5"}, {21, "2"}, {40, "1"}, {1, "ÁREA"}, {72, "1"}, {73, "2"}});
    const auto p = readPlan(s.text());
    std::map<std::string, PlanPoint> at;
    for (const auto& t : p.texts) at[t.text] = t.at;
    ASSERT_TRUE(at.count("B"));
    EXPECT_EQ(at["B"], (PlanPoint{4, 7.5}));
    EXPECT_FALSE(at.count("INTERNO"));
    ASSERT_TRUE(at.count("ÁREA"));
    EXPECT_NEAR(at["ÁREA"][0], 5 - 4 * 0.6 / 2, 1e-9);
    EXPECT_NEAR(at["ÁREA"][1], 1.5, 1e-9);
}

TEST(Plan, CursorFindsEndsCrossingsAndColumnCentres) {
    const DxfSample s;
    const auto p = readPlan(s.text());
    const PlanSnap snap(p, 250);
    using Kind = PlanSnap::Kind;
    const auto at = [&](double x, double y, const std::set<std::string>& hidden = {}) { return snap.nearest({s.x + x * 100, s.y + y * 100}, 15, hidden); };
    const auto column = at(4.21, 0.03);
    ASSERT_TRUE(column);
    EXPECT_EQ(column->kind, Kind::Centre);
    EXPECT_NEAR(column->at[0], s.x + 420, 1e-6);
    EXPECT_NEAR(column->at[1], s.y, 1e-6);
    const auto crossing = at(4.25, 4.95);
    ASSERT_TRUE(crossing);
    EXPECT_EQ(crossing->kind, Kind::Crossing);
    EXPECT_NEAR(crossing->at[0], s.x + 420, 1e-6);
    EXPECT_NEAR(crossing->at[1], s.y + 500, 1e-6);
    const auto end = at(4.22, 6.95);
    ASSERT_TRUE(end);
    EXPECT_EQ(end->kind, Kind::End);
    // Camada escondida não segura o cursor; no meio de uma linha, nada.
    EXPECT_FALSE(at(4.21, 0.03, {"PILARES"}));
    EXPECT_FALSE(at(7, 5));
}

TEST(Plan, ScaleAndPositionAreSetFromKnownPoints) {
    Underlay u;
    u.metres = 0.01, u.base = {1000, 2000};
    EXPECT_EQ(u.toProject({1420, 2000}), (PlanPoint{4.2, 0}));
    // A medida que devia dar 5 m dá 4,2: a escala muda e o primeiro ponto não sai do lugar.
    u.calibrate({0, 0}, {4.2, 0}, 5);
    EXPECT_NEAR(u.toProject({1420, 2000})[0], 5, 1e-12);
    EXPECT_NEAR(u.toProject({1000, 2000})[0], 0, 1e-12);
    u.moveTo({5, 0}, {10, 3});
    EXPECT_NEAR(u.toProject({1420, 2000})[0], 10, 1e-12);
    EXPECT_NEAR(u.toProject({1420, 2000})[1], 3, 1e-12);
    u.turn({10, 3}, std::numbers::pi / 2);
    EXPECT_NEAR(u.toProject({1420, 2000})[0], 10, 1e-12);
    EXPECT_NEAR(u.toProject({1000, 2000})[1], -2, 1e-12);
    const auto back = u.toDrawing(u.toProject({1234, 2345}));
    EXPECT_NEAR(back[0], 1234, 1e-9);
    EXPECT_NEAR(back[1], 2345, 1e-9);
}

TEST(Plan, ThePlacementIsSavedAndNeverChangesTheFormat) {
    persistence::Project p;
    const auto plain = persistence::toJson(p);
    EXPECT_EQ(plain.find("underlays"), std::string::npos);
    Underlay u;
    u.file = "/obra/térreo.dxf", u.relative = "térreo.dxf", u.level = 3.0, u.metres = 0.01, u.base = {1, 2}, u.at = {3, 4}, u.angle = 0.5, u.hidden = {"MÓVEIS"};
    p.underlays = {u, u};
    p.underlays[1].level.reset(), p.underlays[1].shown = false;
    const auto text = persistence::toJson(p);
    const auto back = persistence::fromJson(text);
    EXPECT_EQ(back.underlays, p.underlays);
    const auto version = [](const std::string& t) { return t.substr(t.find("formatVersion"), 24); };
    EXPECT_EQ(version(text), version(plain));
    auto fewer = back;
    fewer.underlays.clear();
    EXPECT_EQ(persistence::toJson(fewer).find("underlays"), std::string::npos) << "tirada a planta, o arquivo volta a ser como era";
}

TEST(Plan, BadFilesAreExplainedAndNeverCrash) {
    EXPECT_NE(why("AC1032 qualquer coisa").find("DWG"), std::string::npos);
    EXPECT_NE(why("AutoCAD Binary DXF\r\n\x1a").find("binário"), std::string::npos);
    EXPECT_NE(why("uma carta\ncom duas linhas\n").find("danificado"), std::string::npos);
    EXPECT_FALSE(why("").empty());
    EXPECT_NE(why(DxfSample::write({{0, "SECTION"}, {2, "ENTITIES"}, {0, "ENDSEC"}, {0, "EOF"}})).find("não tem linhas"), std::string::npos);
    // Bloco que insere a si mesmo.
    DxfSample s;
    s.more = DxfSample::write({{0, "INSERT"}, {8, "0"}, {2, "NADA"}, {10, "0"}, {20, "0"}});
    EXPECT_EQ(why(s.text()), "");
    const std::string loop = DxfSample::write({{0, "SECTION"}, {2, "BLOCKS"}, {0, "BLOCK"}, {2, "X"}, {10, "0"}, {20, "0"}, {0, "LINE"}, {8, "0"}, {10, "0"}, {20, "0"}, {11, "1"}, {21, "0"},
                                               {0, "INSERT"}, {2, "X"}, {10, "1"}, {20, "0"}, {0, "INSERT"}, {2, "X"}, {10, "0"}, {20, "1"}, {0, "ENDBLK"}, {0, "ENDSEC"}, {0, "SECTION"},
                                               {2, "ENTITIES"}, {0, "INSERT"}, {2, "X"}, {10, "0"}, {20, "0"}, {0, "ENDSEC"}, {0, "EOF"}});
    EXPECT_EQ(why(loop), "");
    const std::string good = DxfSample().text();
    std::mt19937 random(5);
    for (int i = 0; i < 300; ++i) {
        std::string bad = i % 3 ? good : good.substr(0, random() % good.size());
        for (int k = 0; k < i % 12 && !bad.empty(); ++k) bad[random() % bad.size()] = static_cast<char>(random());
        try {
            const auto p = readPlan(bad);
            PlanSnap(p, 2.5 / p.metres).nearest(p.low, 10, {});
        } catch (const std::runtime_error&) {
        }
    }
}
