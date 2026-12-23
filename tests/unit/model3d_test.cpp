// Terceira dimensão no modelo e no arquivo: profundidade, barras no espaço,
// versão 4.0 e recusa do cálculo plano.
#include "core/concrete/Design.h"
#include "core/model/StructuralModel.h"
#include "core/solver/Solver.h"
#include "persistence/ProjectSerializer.h"

#include <gtest/gtest.h>

#include <algorithm>

namespace model = viga::model;
namespace persistence = viga::persistence;
using model::Point3;

namespace {
// Pilar de 3 m em (0,0) com uma viga de 5 m saindo do topo na direção Y.
model::StructuralModel corner() {
    model::StructuralModel m;
    m.addExampleLibrary();
    EXPECT_FALSE(m.addNode3d({0, 0, 0}, false));
    EXPECT_FALSE(m.addNode3d({0, 0, 3}, false));
    EXPECT_FALSE(m.addNode3d({0, 5, 3}, false));
    EXPECT_FALSE(m.addElement(2, 1));
    EXPECT_FALSE(m.addElement(3, 2));
    EXPECT_FALSE(m.assign({1, 2}, 2, 1));
    return m;
}

persistence::Project project(model::StructuralModel m) {
    persistence::Project p;
    p.model = std::move(m);
    return p;
}

std::string replaced(std::string text, const std::string& what, const std::string& with) {
    const auto at = text.find(what);
    EXPECT_NE(at, std::string::npos) << what;
    if (at != std::string::npos) text.replace(at, what.size(), with);
    return text;
}
}

TEST(Model3d, NodesBarsAndLengthsInSpace) {
    auto m = corner();
    EXPECT_FALSE(m.planar());
    EXPECT_EQ(m.point3d(3), (Point3{0, 5, 3}));
    EXPECT_DOUBLE_EQ(m.length(1), 3);
    EXPECT_DOUBLE_EQ(m.length(2), 5);
    // Pilar de baixo para cima; viga em Y da frente para o fundo.
    EXPECT_EQ(m.elements().at(1).start, 1);
    EXPECT_EQ(m.elements().at(2).start, 2);
    EXPECT_TRUE(m.vertical(1));
    EXPECT_FALSE(m.level(1));
    EXPECT_TRUE(m.level(2));
    EXPECT_FALSE(m.vertical(2));
    // Mesma posição na tela 2D, profundidade diferente: não é o mesmo ponto.
    EXPECT_FALSE(m.addNode3d({0, 2, 0}, false));
    EXPECT_TRUE(m.addNode3d({0, 5, 3}, false));
    EXPECT_TRUE(m.addElement(1, 1));
    EXPECT_TRUE(m.validate().empty()) << m.validate().front();
}

TEST(Model3d, SplittingInSpaceKeepsPropertiesAndLoads) {
    auto m = corner();
    viga::model::Load load{1, model::LoadType::Distributed, -1000};
    load.segments = {{2, 0, 5}};
    ASSERT_TRUE(m.insertLoad(load));
    EXPECT_TRUE(m.addNode3d({0, 2, 3}, false));  // sobre a barra: só dividindo
    int node = 0;
    ASSERT_FALSE(m.addNode3d({0, 2, 3}, true, &node));
    ASSERT_EQ(m.elements().size(), 3u);
    EXPECT_DOUBLE_EQ(m.length(2), 2);
    EXPECT_DOUBLE_EQ(m.length(3), 3);
    EXPECT_EQ(m.elements().at(3).section, 1);
    ASSERT_EQ(m.loads().at(1).segments.size(), 2u);
    EXPECT_DOUBLE_EQ(m.loads().at(1).segments[0].b, 2);
    EXPECT_DOUBLE_EQ(m.loads().at(1).segments[1].b, 3);
    // Uma barra não pode passar por cima de um nó, também no espaço.
    ASSERT_FALSE(m.addNode3d({0, 0, 6}, false));
    EXPECT_TRUE(m.addElement(1, m.nodes().rbegin()->first));
}

TEST(Model3d, FlatEditingIgnoresWhatIsBehind) {
    model::StructuralModel m;
    ASSERT_FALSE(m.addNode3d({0, 4, 0}, false));
    ASSERT_FALSE(m.addNode3d({6, 4, 0}, false));
    ASSERT_FALSE(m.addElement(1, 2));
    // O desenho 2D é o plano Y = 0: nem nó sobre barra, nem carga nela.
    EXPECT_FALSE(m.elementContaining(3, 0));
    EXPECT_TRUE(m.addLoad(model::LoadType::Distributed, 0, 6, -1000));
    EXPECT_FALSE(m.addNode(3, false));
    EXPECT_EQ(m.elements().size(), 1u);
    // Mover no desenho 2D não traz o nó de volta para o plano.
    ASSERT_FALSE(m.moveNodeTo(1, -1, 0));
    EXPECT_EQ(m.point3d(1), (Point3{-1, 4, 0}));
}

TEST(Model3d, FileUsesFormat4OnlyWhenThereIsDepth) {
    auto p = project(corner());
    const std::string text = persistence::toJson(p);
    EXPECT_NE(text.find("\"formatVersion\": \"4.0\""), std::string::npos);
    const auto again = persistence::fromJson(text);
    EXPECT_EQ(again.model, p.model);

    // Voltando a ser plano, o arquivo volta à versão que programas antigos abrem.
    auto flat = again;
    flat.model.remove({3}, {});
    EXPECT_TRUE(flat.model.planar());
    EXPECT_NE(persistence::toJson(flat).find("\"formatVersion\": \"3.2\""), std::string::npos);

    // Profundidade num arquivo 3.x é arquivo estragado; versão 5 é de um programa mais novo.
    EXPECT_THROW(persistence::fromJson(replaced(text, "\"4.0\"", "\"3.2\"")), std::runtime_error);
    EXPECT_THROW(persistence::fromJson(replaced(text, "\"4.0\"", "\"6.0\"")), std::runtime_error);
}

TEST(Model3d, ExampleBuildingOpens) {
    const auto p = persistence::load(std::string(VIGA_TESTS_DIR) + "/integration/exemplo_3d.viga");
    EXPECT_EQ(p.model.nodes().size(), 18u);
    EXPECT_EQ(p.model.elements().size(), 26u);
    EXPECT_FALSE(p.model.planar());
}

TEST(Model3d, SpatialStructuresUseTheSpatialResultsAndCannotBeDetailedYet) {
    auto m = corner();
    ASSERT_FALSE(m.setSupport(1, model::kFixed));  // só as travas do plano: gira para fora dele
    auto analysis = viga::solver::analyze(m, {});
    EXPECT_FALSE(analysis.results);
    EXPECT_FALSE(analysis.spatial);
    ASSERT_EQ(analysis.errors.size(), 1u);
    EXPECT_NE(analysis.errors.front().find("mecanismo"), std::string::npos);
    ASSERT_FALSE(m.setSupport(1, model::kFixed3d));
    analysis = viga::solver::analyze(m, {});
    EXPECT_FALSE(analysis.results);
    EXPECT_TRUE(analysis.spatial);
    std::vector<int> beam{2};
    EXPECT_NE(viga::concrete::checkBeam(m, beam).find("3D"), std::string::npos);
}

TEST(Model3d, SpatialSupportsAndLoadsUseFormat5AndComeBackEqual) {
    auto m = corner();
    ASSERT_FALSE(m.setSupport(1, model::kFixed3d));
    model::Load side{0, model::LoadType::PointForce, 5e3};
    side.direction = model::LoadDirection::Depth;
    ASSERT_FALSE(m.addLoadOnNode(side, 3));
    model::Load turn{0, model::LoadType::PointMoment, 2e3};
    turn.axis = model::MomentAxis::X;
    ASSERT_FALSE(m.addLoadOnElement(turn, 2, 1, 1));
    ASSERT_FALSE(m.setRoll({2}, 0.5));
    auto material = m.materials().at(2);
    material.poisson = 0.25;
    ASSERT_FALSE(m.putMaterial(material));
    ASSERT_FALSE(m.putSection({0, "Livre", 50e-4, 800e-8, "cm2", "cm4", "custom", {}, "cm", 200e-8, 100e-8}));

    auto p = project(m);
    const std::string text = persistence::toJson(p);
    EXPECT_NE(text.find("\"formatVersion\": \"5.0\""), std::string::npos);
    const auto again = persistence::fromJson(text);
    EXPECT_EQ(again.model, p.model);
}
