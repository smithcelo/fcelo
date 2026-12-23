// Câmera 3D e travas de coordenadas, comprimento e ângulos.
#include "visualization/Coordinates.h"

#include <gtest/gtest.h>

#include <cmath>

using viga::model::Point3;
namespace view = viga::view;

namespace {
constexpr double kPi = view::Camera3D::kPi;

// Raio de um observador em cima, olhando para baixo, sobre (x, y).
view::Ray down(double x, double y) { return {{x, y, 100}, {0, 0, -1}}; }
// Observador na frente, olhando para +Y, sobre (x, z).
view::Ray front(double x, double z) { return {{x, -100, z}, {0, 1, 0}}; }

void expectPoint(const view::Placed& at, Point3 expected) {
    EXPECT_TRUE(at.ok) << at.problem;
    EXPECT_NEAR(at.point.x, expected.x, 1e-9);
    EXPECT_NEAR(at.point.y, expected.y, 1e-9);
    EXPECT_NEAR(at.point.z, expected.z, 1e-9);
}
}

TEST(Camera3d, PresetsShowTheExpectedAxes) {
    view::Camera3D camera;
    camera.setViewport({800, 600});
    camera.set(view::Preset::Front);  // X para a direita, Z para cima
    EXPECT_GT(camera.toScreen({1, 0, 0}).x(), 400);
    EXPECT_LT(camera.toScreen({0, 0, 1}).y(), 300);
    camera.set(view::Preset::Top);  // X para a direita, Y para cima
    EXPECT_GT(camera.toScreen({1, 0, 0}).x(), 400);
    EXPECT_LT(camera.toScreen({0, 1, 0}).y(), 300);
    camera.set(view::Preset::Side);  // Y para a direita, Z para cima
    EXPECT_GT(camera.toScreen({0, 1, 0}).x(), 400);
    EXPECT_LT(camera.toScreen({0, 0, 1}).y(), 300);
}

TEST(Camera3d, RayPassesThroughTheProjectedPointAndZoomKeepsIt) {
    view::Camera3D camera;
    camera.setViewport({800, 600});
    const Point3 p{2, -3, 4};
    const QPointF screen = camera.toScreen(p);
    const view::Ray ray = camera.ray(screen);
    const Point3 d = p - ray.origin;
    EXPECT_NEAR(view::norm(d - ray.direction * view::dot(d, ray.direction)), 0, 1e-9);
    camera.zoomAt(screen, 3);
    EXPECT_NEAR(camera.toScreen(p).x(), screen.x(), 1e-6);
    EXPECT_NEAR(camera.toScreen(p).y(), screen.y(), 1e-6);
    camera.orbit({50, -20});
    camera.fit({{0, 0, 0}, {10, 8, 6}});
    for (const Point3 corner : {Point3{0, 0, 0}, Point3{10, 8, 6}, Point3{10, 0, 6}}) {
        EXPECT_GE(camera.toScreen(corner).x(), 0);
        EXPECT_LE(camera.toScreen(corner).x(), 800);
        EXPECT_GE(camera.toScreen(corner).y(), 0);
        EXPECT_LE(camera.toScreen(corner).y(), 600);
    }
}

TEST(Coordinates, OneTwoOrThreeLockedAxes) {
    view::Locks locks;
    locks.z = 3;
    expectPoint(view::place(down(2, 5), locks, {}, {}), {2, 5, 3});
    locks.y = 1;
    expectPoint(view::place(down(2, 5), locks, {}, {}), {2, 1, 3});
    locks.x = 7;
    expectPoint(view::place(down(2, 5), locks, {}, {}), {7, 1, 3});
    // Plano visto de perfil: a coordenada travada continua valendo.
    view::Locks level;
    level.z = 0;
    const auto at = view::place(front(4, 9), level, {}, {});
    EXPECT_TRUE(at.ok);
    EXPECT_DOUBLE_EQ(at.point.x, 4);
    EXPECT_DOUBLE_EQ(at.point.z, 0);
    // Reta vertical: a cota vem do mouse.
    view::Locks column;
    column.x = 1;
    column.y = 2;
    expectPoint(view::place(front(8, 5), column, {}, {}), {1, 2, 5});
}

TEST(Coordinates, LengthAloneRotatesAroundTheStart) {
    view::Locks locks;
    locks.z = 0;
    locks.length = 5;
    const Point3 start{1, 1, 0};
    expectPoint(view::place(down(31, 41), locks, start, {}), {4, 5, 0});  // mesma direção de (30, 40)
}

TEST(Coordinates, LengthAndAnglesDefineThePoint) {
    view::Locks locks;
    locks.length = 4;
    locks.azimuth = kPi / 2;
    locks.inclination = 0;
    expectPoint(view::place(down(-7, -9), locks, Point3{1, 0, 3}, {}), {1, 4, 3});
    locks.inclination = kPi / 2;  // pilar
    expectPoint(view::place(down(-7, -9), locks, Point3{1, 0, 3}, {}), {1, 0, 7});
}

TEST(Coordinates, AngleOrSlopeAloneFollowTheMouse) {
    const Point3 start{0, 0, 0};
    view::Locks angle;
    angle.z = 0;
    angle.azimuth = 0;
    expectPoint(view::place(down(6, 2), angle, start, {}), {6, 0, 0});
    expectPoint(view::place(down(-6, 2), angle, start, {}), {0, 0, 0});  // nunca para trás
    // Plano vertical no ângulo travado: o mouse dá a distância e a altura.
    view::Locks upright;
    upright.azimuth = 0;
    expectPoint(view::place(front(3, 2), upright, start, {}), {3, 0, 2});
    upright.length = 5;
    expectPoint(view::place(front(6, 8), upright, start, {}), {3, 0, 4});
    // Inclinação de 45°: com o comprimento, só falta a direção em planta.
    view::Locks slope;
    slope.inclination = kPi / 4;
    slope.z = 2;
    expectPoint(view::place(down(0, 9), slope, start, {}), {0, 2, 2});
}

TEST(Coordinates, ContradictoryLocksAreReported) {
    const Point3 start{0, 0, 0};
    view::Locks locks;
    locks.z = 0;
    locks.inclination = kPi / 2;  // subir sem sair do chão
    locks.length = 3;
    const auto up = view::place(down(1, 1), locks, start, {});
    EXPECT_FALSE(up.ok);
    EXPECT_FALSE(up.problem.empty());
    view::Locks far;
    far.x = 10;
    far.length = 3;
    EXPECT_FALSE(view::place(down(1, 1), far, start, {}).ok);
}
