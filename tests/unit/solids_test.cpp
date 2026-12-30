// Volumes da vista 3D: contornos das seções, posição das peças e quem cobre quem.
#include "core/model/StructuralModel.h"
#include "core/sections/Shapes.h"
#include "visualization/Solids.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>

using namespace viga;
using model::Point3;
using view::SolidKind;

namespace {
struct Box {
    Point3 low{1e9, 1e9, 1e9}, high{-1e9, -1e9, -1e9};
};
Box boxOf(const view::Solid& solid) {
    Box b;
    for (const auto& face : solid.faces)
        for (const auto& p : face.corners) {
            b.low = {std::min(b.low.x, p.x), std::min(b.low.y, p.y), std::min(b.low.z, p.z)};
            b.high = {std::max(b.high.x, p.x), std::max(b.high.y, p.y), std::max(b.high.z, p.z)};
        }
    return b;
}
int section(model::StructuralModel& m, const char* name, const char* shape, std::vector<double> d) {
    int id = 0;
    EXPECT_FALSE(m.putSection({0, name, 0, 0, "cm2", "cm4", shape, std::move(d), "cm"}, &id));
    return id;
}
int bar(model::StructuralModel& m, int a, int b, int used) {
    int id = 0;
    EXPECT_FALSE(m.addElement(a, b, &id));
    EXPECT_FALSE(m.assign({id}, 2, used));
    return id;
}
// Pilar 20x60 em (0,0), viga 15x50 em X com 5 m e uma laje de 12 cm.
struct Corner {
    model::StructuralModel m;
    int column = 0, beam = 0, slab = 0;
    Corner() {
        m.addExampleLibrary();
        const int pillar = section(m, "P", "rectangle", {0.2, 0.6}), rib = section(m, "V", "rectangle", {0.15, 0.5});
        for (const Point3 p : {Point3{0, 0, 0}, {0, 0, 3}, {5, 0, 3}, {5, 4, 3}, {0, 4, 3}}) EXPECT_FALSE(m.addNode3d(p, false));
        column = bar(m, 1, 2, pillar), beam = bar(m, 2, 3, rib);
        bar(m, 3, 4, rib), bar(m, 4, 5, rib), bar(m, 5, 2, rib);
        model::Slab panel;
        panel.corners = {2, 3, 4, 5}, panel.material = 2, panel.thickness = 0.12;
        EXPECT_FALSE(m.putSlab(panel, &slab));
    }
};
}

TEST(Solids, OutlineAreaMatchesTheSectionProperties) {
    const std::vector<std::pair<std::string, std::vector<double>>> all = {
        {"rectangle", {0.2, 0.5}}, {"square", {0.3}}, {"rectangular_tube", {0.1, 0.2, 0.01}}, {"i", {0.3, 0.15, 0.01, 0.015}},
        {"h", {0.2, 0.2, 0.01, 0.015}}, {"u", {0.2, 0.08, 0.01, 0.012}}, {"l", {0.1, 0.08, 0.01}},
        {"t", {0.5, 0.6, 0.15, 0.1}}, {"t_inverted", {0.5, 0.6, 0.15, 0.1}}, {"circle", {0.4}}, {"circular_tube", {0.4, 0.02}}};
    for (const auto& [shape, d] : all) {
        const auto outline = view::outlineOf(shape, d);
        const auto known = sections::compute(shape, d);
        ASSERT_TRUE(known) << shape;
        // O círculo é desenhado com 32 lados: 0,7% a menos.
        const bool round = shape.starts_with("circ");
        EXPECT_NEAR(outline.area(), known->area, (round ? 0.01 : 1e-9) * known->area) << shape;
        // Altura acima do centro de gravidade, a mesma do cálculo.
        EXPECT_NEAR(outline.top(), known->top, 1e-9) << shape;
    }
    EXPECT_TRUE(view::outlineOf("custom", {}).empty());
}

TEST(Solids, BarsKeepTheRealSizeAndPosition) {
    const Corner c;
    const Box column = boxOf(view::barSolid(c.m, c.column));
    EXPECT_NEAR(column.high.z - column.low.z, 3, 1e-9);
    const double a = column.high.x - column.low.x, b = column.high.y - column.low.y;
    EXPECT_NEAR(std::min(a, b), 0.2, 1e-9);
    EXPECT_NEAR(std::max(a, b), 0.6, 1e-9);
    // Viga com o topo na cota do piso; numa ponta há pilar, na outra um canto só de vigas.
    const Box beam = boxOf(view::barSolid(c.m, c.beam));
    EXPECT_NEAR(beam.high.z, 3, 1e-9);
    EXPECT_NEAR(beam.low.z, 2.5, 1e-9);
    EXPECT_NEAR(beam.high.y - beam.low.y, 0.15, 1e-9);
    EXPECT_NEAR(beam.low.x, 0, 1e-9);
    EXPECT_NEAR(beam.high.x, 5.075, 1e-9);
    const Box slab = boxOf(view::slabSolid(c.m, c.slab));
    EXPECT_NEAR(slab.high.z, 3, 1e-9);
    EXPECT_NEAR(slab.low.z, 2.88, 1e-9);
    // Girar o pilar 90° troca os lados.
    auto turned = c.m;
    ASSERT_FALSE(turned.setRoll(c.column, std::acos(-1.0) / 2));
    const Box other = boxOf(view::barSolid(turned, c.column));
    EXPECT_NEAR(other.high.x - other.low.x, b, 1e-9);
    // Sem medidas não há volume.
    auto plain = c.m;
    int loose = 0;
    ASSERT_FALSE(plain.addElement(1, 3, &loose));
    EXPECT_TRUE(view::barSolid(plain, loose).faces.empty());
}

TEST(Solids, NearestPieceCoversTheOthers) {
    const Corner c;
    view::Camera3D camera;
    camera.setViewport({400, 300});
    camera.set(view::Preset::Top);
    camera.fit({{0, 0, 0}, {5, 4, 3}});
    view::SolidImage image;
    const auto kindAt = [&](Point3 p) {
        const auto* item = image.at(camera.toScreen(p));
        return item ? std::optional(item->kind) : std::nullopt;
    };
    const auto render = [&](bool slabFirst) {
        image.begin(800, 600, 2);
        std::vector<view::Solid> all;
        if (slabFirst) all.push_back(view::slabSolid(c.m, c.slab));
        for (const auto& [id, e] : c.m.elements()) all.push_back(view::barSolid(c.m, id));
        if (!slabFirst) all.push_back(view::slabSolid(c.m, c.slab));
        image.draw(all, camera);
    };
    // A ordem de desenho não importa.
    for (const bool slabFirst : {true, false}) {
        render(slabFirst);
        EXPECT_EQ(kindAt({2.5, 2, 3}), SolidKind::Slab);
        EXPECT_EQ(kindAt({2.5, 0.03, 3}), SolidKind::Beam);  // no mesmo plano, a viga aparece
        EXPECT_EQ(kindAt({0.05, 0.05, 3}), SolidKind::Column);
        EXPECT_FALSE(kindAt({2.5, -1, 3}));
    }
    // Por baixo da laje, a base do pilar está coberta por ele mesmo só até a folga.
    EXPECT_TRUE(image.covers({2.5, 2, 0}, camera));
    EXPECT_FALSE(image.covers({2.5, 2, 3}, camera));
    // De frente, a viga da frente esconde a de trás.
    camera.set(view::Preset::Front);
    camera.fit({{0, 0, 0}, {5, 4, 3}});
    render(true);
    const auto* item = image.at(camera.toScreen({2.5, 0, 2.75}));
    ASSERT_NE(item, nullptr);
    EXPECT_EQ(item->id, c.beam);
}

TEST(Solids, StairStepsRiseToTheLanding) {
    stairs::Layout layout;
    layout.panels = {{0, 2.8, 0, 1.2, 0, 1.87, 0, 10}, {2.8, 4, 0, 1.2, 1.87, 1.87, -1, 0}};
    const auto solid = view::stairSolid(1, layout, 0.15);
    const Box b = boxOf(solid);
    EXPECT_NEAR(b.high.z, 1.87, 1e-9);
    // Dez pisos e onze espelhos de 17 cm: o primeiro piso fica a 17 cm do chão.
    double lowest = 1e9;
    for (const auto& face : solid.faces)
        if (std::all_of(face.corners.begin(), face.corners.end(), [&](const Point3& p) { return std::abs(p.z - face.corners[0].z) < 1e-9; }))
            lowest = std::min(lowest, face.corners[0].z);
    EXPECT_NEAR(lowest, 0.17, 1e-9);
    EXPECT_NEAR(b.low.z, -0.15 * std::sqrt(1 + std::pow(1.87 / 2.8, 2)), 1e-9);
}
