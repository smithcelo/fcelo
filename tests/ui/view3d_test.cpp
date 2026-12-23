// Vista 3D na tela: coordenadas digitadas e travadas, barras com comprimento e
// ângulo, vistas por plano e a convivência com o desenho 2D.
#include "ui/MainWindow.h"

#include <QAction>
#include <QApplication>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QTest>
#include <gtest/gtest.h>

#include <cmath>
#include <cstdlib>

using namespace viga::ui;
using viga::model::Point3;

namespace {
struct Screen {
    MainWindow w{"inexistente"};
    Screen() {
        w.confirmDiscard = [] { return true; };
        doc().confirm = [](const QString&) { return true; };
        w.resize(1400, 850);
        w.show();
        w.activateWindow();
        EXPECT_TRUE(QTest::qWaitForWindowExposed(&w));
    }
    Document& doc() { return *w.document(); }
    Canvas3D& view() { return *w.view3d()->canvas(); }
    void action(const char* name) { w.findChild<QAction*>(name)->trigger(); }
    QLineEdit* edit(const char* name) { return w.findChild<QLineEdit*>(name); }
    void open3d(const char* tool) {
        action("actionView3d");
        action(tool);
        view().setFocus();
    }
    // Escreve num campo como o usuário: clica nele, digita e segue.
    void type(const char* name, const QString& text, Qt::Key then = Qt::Key_Tab) {
        auto* field = edit(name);
        field->setFocus();
        field->selectAll();
        QTest::keyClicks(field, text);
        QTest::keyClick(field, then);
    }
    void click(Point3 at) {
        QTest::mouseClick(&view(), Qt::LeftButton, Qt::NoModifier, view().screenOf(at).toPoint());
    }
    // Nó mais novo.
    Point3 last() { return doc().model().point3d(doc().model().nodes().rbegin()->first); }
    bool example() {
        return w.openProject(QString(VIGA_TESTS_DIR) + "/integration/exemplo_3d.viga");
    }
};

void expectNear(Point3 a, Point3 b, double tolerance = 1e-9) {
    EXPECT_NEAR(a.x, b.x, tolerance);
    EXPECT_NEAR(a.y, b.y, tolerance);
    EXPECT_NEAR(a.z, b.z, tolerance);
}

void shot(QWidget* widget, const char* name) {
    if (const char* folder = std::getenv("VIGA_SHOTS"))
        widget->grab().save(QString("%1/%2.png").arg(folder, name));
}
}

TEST(View3dUi, ButtonSwitchesViewsAndAFlatProjectGoesBack) {
    Screen s;
    s.doc().addNode(0, 0);
    s.doc().addNode(4, 0);
    s.doc().addElement(1, 2);
    EXPECT_FALSE(s.w.spatialView());
    s.action("actionView3d");
    EXPECT_TRUE(s.w.spatialView());
    s.action("plotStructure");
    EXPECT_TRUE(s.w.spatialView()) << "a estrutura continua em 3D";
    s.action("actionView3d");
    EXPECT_FALSE(s.w.spatialView());
}

TEST(View3dUi, TypedCoordinatesCreateANodeWithoutTheMouse) {
    Screen s;
    s.open3d("toolNode");
    EXPECT_TRUE(s.view().lock(Canvas3D::Z)) << "começa com Z travado em 0";
    s.type("coordX", "4");
    s.type("coordY", "2,5");
    s.type("coordZ", "3", Qt::Key_Return);
    ASSERT_EQ(s.doc().model().nodes().size(), 1u);
    expectNear(s.last(), {4, 2.5, 3});
    EXPECT_FALSE(s.doc().model().planar());
    EXPECT_TRUE(s.w.findChild<QLabel*>("spatialBanner")->isVisible());
    // Estrutura 3D não tem desenho 2D, e apoios ainda não são lançados nela.
    s.action("actionView3d");
    EXPECT_TRUE(s.w.spatialView());
    s.action("toolSupport");
    EXPECT_TRUE(s.w.spatialView());
    EXPECT_TRUE(s.w.findChild<QAction*>("toolSelect")->isChecked());
}

TEST(View3dUi, TypingOverTheDrawingGoesToTheCoordinatesNotToTheShortcuts) {
    Screen s;
    s.open3d("toolNode");
    s.view().setFocus();
    QTest::keyClick(&s.view(), Qt::Key_2);  // no desenho 2D seria o DEC
    EXPECT_TRUE(s.w.spatialView());
    EXPECT_EQ(s.edit("coordX")->text(), "2");
    QTest::keyClick(s.edit("coordX"), Qt::Key_Tab);
    ASSERT_TRUE(s.view().lock(Canvas3D::X));
    EXPECT_DOUBLE_EQ(*s.view().lock(Canvas3D::X), 2);
    // X, Y e Z travam e destravam.
    s.view().setFocus();
    QTest::keyClick(&s.view(), Qt::Key_X);
    EXPECT_FALSE(s.view().lock(Canvas3D::X));
    QTest::keyClick(&s.view(), Qt::Key_Z);
    EXPECT_FALSE(s.view().lock(Canvas3D::Z));
    QTest::keyClick(&s.view(), Qt::Key_Z);
    EXPECT_TRUE(s.view().lock(Canvas3D::Z));
}

TEST(View3dUi, WithoutObjectSnapTheHeightLockWins) {
    Screen s;
    s.open3d("toolNode");
    s.doc().addNode3d({0, 0, 0});
    s.doc().addNode3d({4, 0, 0});
    s.view().fit();
    s.view().setObjectSnap(false);
    s.view().setLock(Canvas3D::Z, 3);
    s.click({0, 0, 0});  // em cima do nó N1 na tela
    ASSERT_EQ(s.doc().model().nodes().size(), 3u);
    EXPECT_DOUBLE_EQ(s.last().z, 3);
}

TEST(View3dUi, ObjectSnapCatchesNodesAndBarsAtAnyHeight) {
    Screen s;
    s.open3d("toolElement");
    // Um pilar e um nó em cima, fora da cota Z = 0.
    ASSERT_TRUE(s.doc().addBar({0, 0, 0}, {0, 0, 4}));
    ASSERT_TRUE(s.doc().addNode3d({5, 0, 3}));
    s.view().fit();
    ASSERT_TRUE(s.view().objectSnap());
    s.click({0, 0, 2});  // no meio do pilar
    ASSERT_TRUE(s.view().start());
    expectNear(*s.view().start(), {0, 0, 2});
    // A cota inicial acompanha o ponto pego.
    EXPECT_DOUBLE_EQ(*s.view().lock(Canvas3D::Z), 2);
    QTest::mouseMove(&s.view(), s.view().screenOf({5, 0, 3}).toPoint());
    const auto at = s.view().current();
    ASSERT_TRUE(at && at->ok);
    EXPECT_EQ(at->node, 3);
    shot(&s.w, "3d-snap");
    s.click({5, 0, 3});  // até o outro nó, sem mexer nos campos
    ASSERT_EQ(s.doc().model().elements().size(), 3u);  // o pilar foi dividido
    ASSERT_EQ(s.doc().model().nodes().size(), 4u);
    expectNear(*s.view().start(), {5, 0, 3});
}

TEST(View3dUi, ATypedHeightStaysAfterSnappingElsewhere) {
    Screen s;
    s.open3d("toolElement");
    ASSERT_TRUE(s.doc().addNode3d({0, 0, 0}));
    ASSERT_TRUE(s.doc().addNode3d({6, 0, 0}));
    s.view().fit();
    s.view().setLock(Canvas3D::Z, 3);
    s.click({0, 0, 0});
    ASSERT_TRUE(s.view().start());
    expectNear(*s.view().start(), {0, 0, 0});
    EXPECT_DOUBLE_EQ(*s.view().lock(Canvas3D::Z), 3);
}

TEST(View3dUi, BarWithTypedLengthAndAngle) {
    Screen s;
    s.open3d("toolElement");
    s.type("coordX", "0");
    s.type("coordY", "0", Qt::Key_Return);  // início na origem
    ASSERT_TRUE(s.view().start());
    // O X e o Y do início não prendem o fim.
    EXPECT_FALSE(s.view().lock(Canvas3D::X));
    EXPECT_FALSE(s.view().lock(Canvas3D::Y));
    s.type("coordLength", "4");
    s.type("coordAngle", "90", Qt::Key_Return);
    ASSERT_EQ(s.doc().model().elements().size(), 1u);
    expectNear(s.last(), {0, 4, 0});
    EXPECT_DOUBLE_EQ(s.doc().model().length(1), 4);
    // A próxima barra parte do fim desta; um Ctrl+Z desfaz a barra e os nós juntos.
    ASSERT_TRUE(s.view().start());
    expectNear(*s.view().start(), {0, 4, 0});
    s.action("actionUndo");
    EXPECT_TRUE(s.doc().model().nodes().empty());
    EXPECT_FALSE(s.view().start());
}

TEST(View3dUi, SlopeReleasesTheStartingPlaneAndDrawsAColumn) {
    Screen s;
    s.open3d("toolElement");
    s.type("coordX", "2");
    s.type("coordY", "1", Qt::Key_Return);
    s.type("coordLength", "3");
    s.type("coordSlope", "90");
    EXPECT_FALSE(s.view().lock(Canvas3D::Z));
    EXPECT_TRUE(s.view().confirm());
    ASSERT_EQ(s.doc().model().elements().size(), 1u);
    expectNear(s.last(), {2, 1, 3});
    EXPECT_TRUE(s.doc().model().vertical(1));
    s.view().setFocus();
    QTest::keyClick(&s.view(), Qt::Key_Escape);
    EXPECT_FALSE(s.view().start());
}

TEST(View3dUi, MouseTurnsABarOfFixedLengthAroundItsStart) {
    Screen s;
    s.open3d("toolElement");
    s.click({0, 0, 0});
    ASSERT_TRUE(s.view().start());
    s.view().setLock(Canvas3D::Length, 3);
    QTest::mouseMove(&s.view(), s.view().screenOf({5, 0.2, 0}).toPoint());
    const auto at = s.view().current();
    ASSERT_TRUE(at && at->ok);
    expectNear(at->point, {3, 0, 0}, 1e-9);  // de 15 em 15 graus
    shot(&s.w, "3d-comprimento");
}

TEST(View3dUi, RelativeCoordinatesCountFromTheLastNode) {
    Screen s;
    s.open3d("toolNode");
    s.type("coordX", "2");
    s.type("coordY", "1", Qt::Key_Return);
    s.type("coordX", "@3");
    EXPECT_TRUE(s.view().relative());
    s.type("coordY", "0", Qt::Key_Return);
    ASSERT_EQ(s.doc().model().nodes().size(), 2u);
    expectNear(s.last(), {5, 1, 0});
    // Desligar o modo mantém os campos apontando para o mesmo lugar.
    s.view().setLock(Canvas3D::X, 3);
    s.view().setRelative(false);
    EXPECT_DOUBLE_EQ(*s.view().lock(Canvas3D::X), 8);
}

TEST(View3dUi, TypedValuesServeOnePointWhileTheHeightAndBoxedOnesStay) {
    Screen s;
    s.open3d("toolNode");
    s.type("coordZ", "3");
    s.w.findChild<QCheckBox*>("coordLockY")->click();  // Y fixo no valor atual
    s.type("coordY", "2");
    s.type("coordX", "4", Qt::Key_Return);
    ASSERT_EQ(s.doc().model().nodes().size(), 1u);
    expectNear(s.last(), {4, 2, 3});
    EXPECT_FALSE(s.view().lock(Canvas3D::X)) << "só digitado: valeu para um ponto";
    EXPECT_TRUE(s.view().kept(Canvas3D::Y));
    EXPECT_TRUE(s.view().kept(Canvas3D::Z));
    // Com Y e Z fixos, basta o X do próximo.
    s.type("coordX", "9", Qt::Key_Return);
    ASSERT_EQ(s.doc().model().nodes().size(), 2u);
    expectNear(s.last(), {9, 2, 3});
}

TEST(View3dUi, PlanShowsTheFloorAndColumnsAsSquares) {
    Screen s;
    ASSERT_TRUE(s.example());
    EXPECT_TRUE(s.w.spatialView()) << "projeto 3D abre em 3D";
    auto* show = s.w.findChild<QComboBox*>("view3dShow");
    show->setCurrentIndex(1);
    emit show->activated(1);
    EXPECT_EQ(s.view().show(), Canvas3D::Show::Plan);
    EXPECT_DOUBLE_EQ(s.view().level(), 6);  // o pavimento mais alto
    s.view().setShow(Canvas3D::Show::Plan, 3);
    int visible = 0;
    for (const auto& [id, e] : s.doc().model().elements())
        if (s.view().visibleElement(id)) {
            ++visible;
            EXPECT_DOUBLE_EQ(s.doc().model().point3d(e.start).z, 3);
            EXPECT_DOUBLE_EQ(s.doc().model().point3d(e.end).z, 3);
        }
    EXPECT_EQ(visible, 7);
    EXPECT_EQ(s.view().columnMarks().size(), 12);  // seis que chegam e seis que seguem
    ASSERT_TRUE(s.view().lock(Canvas3D::Z));
    EXPECT_DOUBLE_EQ(*s.view().lock(Canvas3D::Z), 3);
    EXPECT_NEAR(s.view().camera().elevation(), viga::view::Camera3D::kPi / 2, 1e-12);
    shot(&s.w, "3d-planta");
}

TEST(View3dUi, ElevationAndIsolationOnlyShowTheirElements) {
    Screen s;
    ASSERT_TRUE(s.example());
    s.view().setShow(Canvas3D::Show::ElevationY, 0);
    int facade = 0;
    for (const auto& [id, e] : s.doc().model().elements()) facade += s.view().visibleElement(id);
    EXPECT_EQ(facade, 10);  // 6 pilares e 4 vigas da fachada da frente
    shot(&s.w, "3d-elevacao");
    s.doc().select({}, {1, 2});
    s.view().setShow(Canvas3D::Show::Isolated);
    int alone = 0;
    for (const auto& [id, e] : s.doc().model().elements()) alone += s.view().visibleElement(id);
    EXPECT_EQ(alone, 2);
    s.view().setShow(Canvas3D::Show::All);
    EXPECT_TRUE(s.view().visibleElement(20));
    ASSERT_TRUE(s.view().lock(Canvas3D::Z));
    EXPECT_DOUBLE_EQ(*s.view().lock(Canvas3D::Z), 0);
    shot(&s.w, "3d-isometrica");
}

TEST(View3dUi, ClickSelectsABarAndThePanelShowsThreeCoordinates) {
    Screen s;
    ASSERT_TRUE(s.example());
    s.click({0, 0, 1.5});
    EXPECT_EQ(s.doc().selectedElements(), QSet<int>{1});
    EXPECT_EQ(s.w.findChild<QLabel*>("elementKind")->text(), "Pilar");
    s.click({2, 0, 6});
    EXPECT_EQ(s.w.findChild<QLabel*>("elementKind")->text(), "Viga");
    s.click({0, 5, 6});
    ASSERT_EQ(s.doc().selectedNodes().size(), 1);
    ASSERT_NE(s.w.findChild<QLineEdit*>("nodeDepth"), nullptr);
    EXPECT_EQ(s.w.findChild<QLineEdit*>("nodeDepth")->text(), "5");
    EXPECT_EQ(s.w.findChild<QLineEdit*>("nodeY")->text(), "6");  // a cota
    s.action("actionSelectColumns");
    EXPECT_EQ(s.doc().selectedElements().size(), 12);
    EXPECT_TRUE(s.w.spatialView());
}

TEST(View3dUi, RightDragTurnsMiddleDragMovesAndTheWheelZooms) {
    Screen s;
    ASSERT_TRUE(s.example());
    auto& view = s.view();
    const auto send = [&view](QEvent::Type type, QPointF at, Qt::MouseButton button, Qt::MouseButtons held) {
        QMouseEvent event(type, at, view.mapToGlobal(at), button, held, Qt::NoModifier);
        QApplication::sendEvent(&view, &event);
    };
    const auto drag = [&send](Qt::MouseButton button, QPointF from, QPointF to) {
        send(QEvent::MouseButtonPress, from, button, button);
        send(QEvent::MouseMove, to, Qt::NoButton, button);
        send(QEvent::MouseButtonRelease, to, button, Qt::NoButton);
    };
    const double azimuth = view.camera().azimuth();
    drag(Qt::RightButton, {100, 100}, {160, 120});
    EXPECT_GT(view.camera().azimuth(), azimuth);
    const QPointF before = view.screenOf({0, 0, 0});
    drag(Qt::MiddleButton, {100, 100}, {130, 90});
    EXPECT_NEAR(view.screenOf({0, 0, 0}).x(), before.x() + 30, 1e-6);
    EXPECT_NEAR(view.screenOf({0, 0, 0}).y(), before.y() - 10, 1e-6);
    const double scale = view.camera().scale();
    QWheelEvent wheel({200, 200}, view.mapToGlobal(QPointF(200, 200)), {}, {0, 120}, Qt::NoButton, Qt::NoModifier,
                      Qt::NoScrollPhase, false);
    QApplication::sendEvent(&view, &wheel);
    EXPECT_GT(view.camera().scale(), scale);
    // Clique direito sem arrastar encerra a sequência de barras.
    s.action("toolElement");
    view.setShow(Canvas3D::Show::All);
    s.click({0, 0, 0});
    ASSERT_TRUE(view.start());
    drag(Qt::RightButton, {50, 50}, {50, 50});
    EXPECT_FALSE(view.start());
}

TEST(View3dUi, NewProjectReturnsToTheFlatDrawing) {
    Screen s;
    ASSERT_TRUE(s.example());
    s.action("actionNew");
    EXPECT_FALSE(s.w.spatialView());
    EXPECT_FALSE(s.w.findChild<QLabel*>("spatialBanner")->isVisible());
}
