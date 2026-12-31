// Vista 3D na tela: coordenadas digitadas e travadas, barras com comprimento e
// ângulo, vistas por plano e a convivência com o desenho 2D.
#include "ui/MainWindow.h"

#include <QAction>
#include <QAbstractButton>
#include <QApplication>
#include <QMouseEvent>
#include <QRegularExpression>
#include <QWheelEvent>
#include <QCheckBox>
#include <QComboBox>
#include <QDockWidget>
#include <QLabel>
#include <QLineEdit>
#include <QTemporaryDir>
#include <QTest>
#include <QTextEdit>
#include <gtest/gtest.h>

#include <cmath>
#include <cstdlib>

using namespace viga::ui;
using viga::model::Point3;

namespace {
// Os eventos vão direto ao desenho. QTest move também o cursor da tela, que nos testes tem 800 × 800: num
// desenho mais à direita ou mais embaixo, o ponto seria outro.
void send(QWidget* widget, QEvent::Type type, QPoint at, Qt::MouseButton button, Qt::MouseButtons held, Qt::KeyboardModifiers keys = Qt::NoModifier) {
    QMouseEvent event(type, at, widget->mapToGlobal(at), button, held, keys);
    QApplication::sendEvent(widget, &event);
}
void move(QWidget* widget, QPoint at) { send(widget, QEvent::MouseMove, at, Qt::NoButton, Qt::NoButton); }
void press(QWidget* widget, QPoint at, Qt::KeyboardModifiers keys = Qt::NoModifier) {
    move(widget, at);
    send(widget, QEvent::MouseButtonPress, at, Qt::LeftButton, Qt::LeftButton, keys);
    send(widget, QEvent::MouseButtonRelease, at, Qt::LeftButton, Qt::NoButton, keys);
}

struct Screen {
    MainWindow w{"inexistente"};
    Screen() {
        w.confirmDiscard = [] { return true; };
        doc().confirm = [](const QString&) { return true; };
        w.resize(1400, 850);
        w.show();
        w.activateWindow();
        // Os cliques são calculados para um desenho deste tamanho: em outro, há coisas diferentes por perto.
        view().setFixedSize(1045, 476);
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
        QApplication::processEvents();  // o painel pode ter acabado de redimensionar a vista
        press(&view(), view().screenOf(at).toPoint());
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
        {
            QTest::qWait(30);  // o painel se refaz no próximo ciclo de eventos
            widget->grab().save(QString("%1/%2.png").arg(folder, name));
        }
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

TEST(View3dUi, TheChosenViewSurvivesNewProjectsDiagramsAndClosing) {
    QTemporaryDir dir;
    const auto bar = [](Screen& s) { return s.w.findChild<QWidget*>("view3dCoordinates")->isVisible(); };
    {
        Screen s;
        s.w.enableSession(dir.filePath("dados"));
        EXPECT_TRUE(s.w.spatialView()) << "a primeira vez abre em 3D";
        EXPECT_TRUE(bar(s));
        s.action("actionNew");
        EXPECT_TRUE(s.w.spatialView());
        // Projeto plano: os diagramas são do desenho 2D, e "Estrutura" volta ao 3D.
        ASSERT_TRUE(s.w.openProject(QString(VIGA_TESTS_DIR) + "/integration/exemplo_portico.viga"));
        EXPECT_TRUE(s.w.spatialView());
        s.action("plotMoment");
        EXPECT_FALSE(s.w.spatialView());
        s.action("plotShear");
        s.action("plotStructure");
        EXPECT_TRUE(s.w.spatialView());
        EXPECT_TRUE(bar(s));
        // Quem escolhe o 2D continua nele.
        s.action("actionView3d");
        EXPECT_FALSE(s.w.spatialView());
        s.action("plotMoment");
        s.action("plotStructure");
        EXPECT_FALSE(s.w.spatialView());
        s.action("actionNew");
        EXPECT_FALSE(s.w.spatialView());
        if (const char* folder = std::getenv("VIGA_SHOTS")) s.w.grab().save(QString("%1/eixos-2d.png").arg(folder));
        s.w.close();
    }
    Screen again;
    again.w.enableSession(dir.filePath("dados"));
    EXPECT_FALSE(again.w.spatialView());
}

TEST(View3dUi, ALooseDockOverTheDrawingIsToldAndPutBack) {
    Screen s;
    s.view().setMinimumSize(0, 0), s.view().setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
    s.action("actionView3d");
    auto* dock = s.w.findChild<QDockWidget*>("messagesDock");
    auto* banner = s.w.findChild<QLabel*>("looseDockBanner");
    auto* bar = s.w.findChild<QWidget*>("view3dCoordinates");
    ASSERT_TRUE(dock && banner && bar);
    EXPECT_FALSE(banner->isVisible());
    // Solto, ele fica onde estava, e o desenho cresce por trás: a barra de coordenadas some.
    dock->setFloating(true);
    QTest::qWait(300);
    ASSERT_TRUE(dock->isFloating());
    EXPECT_TRUE(QRect(bar->mapToGlobal(QPoint(0, 0)), bar->size()).intersects(dock->frameGeometry()));
    ASSERT_TRUE(banner->isVisible());
    EXPECT_TRUE(banner->text().contains("Mensagens"));
    emit banner->linkActivated("dock");
    QTest::qWait(300);
    EXPECT_FALSE(dock->isFloating());
    EXPECT_FALSE(banner->isVisible());
    EXPECT_TRUE(bar->isVisible());
    // Longe do desenho, ele pode ficar solto.
    dock->setFloating(true);
    dock->move(s.w.geometry().right() + 200, s.w.geometry().bottom() + 200);
    QTest::qWait(300);
    EXPECT_FALSE(banner->isVisible());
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
    // Estrutura 3D não tem desenho 2D; apoios e cargas são lançados na própria vista.
    s.action("actionView3d");
    EXPECT_TRUE(s.w.spatialView());
    s.action("toolSupport");
    EXPECT_TRUE(s.w.spatialView());
    EXPECT_EQ(s.view().tool(), Canvas::Tool::AddSupport);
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
    move(&s.view(), s.view().screenOf({5, 0, 3}).toPoint());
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
    move(&s.view(), s.view().screenOf({5, 0.2, 0}).toPoint());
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
    s.view().setShowLoads(false);  // o valor de uma carga, escrito sobre a viga, também recebe o clique
    const auto kind = [&s] {
        const auto* label = s.w.findChild<QLabel*>("elementKind");
        return label ? label->text() : QString("nada: %1 barras, %2 nós, %3 cargas").arg(s.doc().selectedElements().size()).arg(s.doc().selectedNodes().size()).arg(s.doc().selectedLoads().size());
    };
    s.click({0, 0, 1.5});
    EXPECT_EQ(s.doc().selectedElements(), QSet<int>{1});
    EXPECT_EQ(kind(), "Pilar");
    s.click({2, 0, 6});
    EXPECT_EQ(kind(), "Viga");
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

namespace {
namespace model = viga::model;
// Um pórtico de canto: pilar em (0,0), viga em X e viga em Y no topo.
void corner(Screen& s) {
    ASSERT_TRUE(s.doc().addBar({0, 0, 0}, {0, 0, 3}));  // E1: pilar (N1, N2)
    ASSERT_TRUE(s.doc().addBar({0, 0, 3}, {4, 0, 3}));  // E2 (N3)
    ASSERT_TRUE(s.doc().addBar({0, 0, 3}, {0, 3, 3}));  // E3 (N4)
    s.doc().select({}, {1, 2, 3});
    ASSERT_TRUE(s.doc().assignToSelection(2, 1));
    s.doc().clearSelection();
    s.view().fit();
}

void choose(Screen& s, const char* box, int data) {
    auto* combo = s.w.findChild<QComboBox*>(box);
    ASSERT_GE(combo->findData(data), 0) << box;
    combo->setCurrentIndex(combo->findData(data));
    emit combo->activated(combo->currentIndex());
}
}

TEST(View3dUi, SupportsAndLoadsAreAppliedInTheSpatialViewAndCalculated) {
    Screen s;
    s.open3d("toolSelect");
    corner(s);
    s.action("toolSupport");
    // O apoio novo em 3D começa como engaste, com as seis travas.
    for (const char* lock : {"lockX", "lockDepth", "lockY", "lockRX", "lockR", "lockRZ"}) {
        auto* check = s.w.findChild<QCheckBox*>(lock);
        ASSERT_TRUE(check) << lock;
        EXPECT_TRUE(check->isChecked()) << lock;
    }
    s.click({0, 0, 0});
    ASSERT_EQ(s.doc().model().supports().size(), 1u);
    EXPECT_EQ(s.doc().model().supports().at(1), model::kFixed3d);

    // Força em Y na ponta da viga em X: carga fora do plano.
    s.action("toolForce");
    s.edit("newLoadValue")->setText("10");
    emit s.edit("newLoadValue")->textChanged("10");
    choose(s, "newLoadAxis", static_cast<int>(model::LoadDirection::Depth));
    s.click({4, 0, 3});
    ASSERT_EQ(s.doc().model().loads().size(), 1u);
    EXPECT_EQ(s.doc().model().loads().at(1).direction, model::LoadDirection::Depth);
    EXPECT_EQ(s.doc().model().loads().at(1).node, 3);
    // Distribuída vertical: um clique na barra carrega a barra toda.
    s.action("toolDistributed");
    choose(s, "newLoadAxis", static_cast<int>(model::LoadDirection::Y));
    s.click({0, 1.5, 3});
    ASSERT_EQ(s.doc().model().loads().size(), 2u);
    const auto spread = s.doc().model().loads().at(2);
    ASSERT_EQ(spread.segments.size(), 1u);
    EXPECT_EQ(spread.segments[0].element, 3);
    EXPECT_DOUBLE_EQ(spread.segments[0].b, 3);
    EXPECT_DOUBLE_EQ(spread.value, -10e3);
    // Momento em torno de X num ponto da barra.
    s.action("toolMoment");
    choose(s, "newLoadAxis", static_cast<int>(model::MomentAxis::X));
    s.click({2, 0, 3});
    ASSERT_EQ(s.doc().model().loads().size(), 3u);
    EXPECT_EQ(s.doc().model().loads().at(3).axis, model::MomentAxis::X);
    EXPECT_DOUBLE_EQ(s.doc().model().loads().at(3).segments[0].a, 2);
    shot(&s.w, "3d-cargas");

    s.w.findChild<QCheckBox*>("selfWeight")->setChecked(false);  // contas de cabeça
    s.action("actionAnalyze");
    ASSERT_TRUE(s.doc().spatialResults());
    EXPECT_FALSE(s.doc().results());
    const auto text = s.w.findChild<QTextEdit*>("results")->toPlainText();
    EXPECT_TRUE(text.contains("Reações de apoio")) << text.toStdString();
    EXPECT_TRUE(text.contains("Deslocamentos dos nós"));
    EXPECT_GT(s.view().deformedScale(), 0);
    // O nó apoiado mostra as reações; a barra, os esforços.
    s.action("toolSelect");
    s.view().setShowLoads(false);  // o valor escrito de uma carga também recebe o clique, e o tamanho dele muda com a letra
    s.click({0, 0, 0});
    ASSERT_EQ(s.doc().selectedNodes(), QSet<int>{1});
    ASSERT_TRUE(s.w.findChild<QLabel*>("reactionFY"));
    EXPECT_EQ(s.w.findChild<QLabel*>("reactionFY")->text(), "-10");
    EXPECT_EQ(s.w.findChild<QLabel*>("reactionFZ")->text(), "30");
    shot(&s.w, "3d-reacoes");
    s.click({0, 1.5, 3});
    ASSERT_EQ(s.doc().selectedElements(), QSet<int>{3});
    ASSERT_TRUE(s.w.findChild<QLabel*>("effort1"));
    EXPECT_TRUE(s.w.findChild<QLabel*>("effort1")->text().startsWith("30"));
    // Girar a seção descarta os resultados.
    s.type("elementRoll", "90", Qt::Key_Return);
    EXPECT_NEAR(s.doc().model().elements().at(3).roll, 1.5707963267948966, 1e-12);
    EXPECT_FALSE(s.doc().spatialResults());
}

TEST(View3dUi, LoadsCanBeSelectedInTheViewAndAppliedToSelectedBars) {
    Screen s;
    s.open3d("toolSelect");
    corner(s);
    s.doc().select({}, {2, 3});
    s.action("toolDistributed");
    s.click({2, 0, 3});  // em uma das selecionadas: as duas
    ASSERT_EQ(s.doc().model().loads().size(), 2u);
    s.doc().undoStack()->undo();  // um passo só
    EXPECT_TRUE(s.doc().model().loads().empty());
    s.doc().undoStack()->redo();
    // De um nó a outro: o trecho reto entre eles.
    s.doc().clearSelection();
    s.click({0, 0, 0});
    ASSERT_TRUE(s.view().start());
    s.click({0, 0, 3});
    EXPECT_FALSE(s.view().start());
    ASSERT_EQ(s.doc().model().loads().size(), 3u);
    EXPECT_EQ(s.doc().model().loads().at(3).segments[0].element, 1);
    // Selecionar a carga pelo valor escrito e excluir.
    s.action("toolSelect");
    s.view().repaint();
    QTest::qWait(10);
    s.view().grab();
    QRectF area;
    for (const auto& [id, box] : s.view().loadAreas())
        if (id == 3) area = box;
    ASSERT_FALSE(area.isEmpty());
    press(&s.view(), area.center().toPoint());
    ASSERT_EQ(s.doc().selectedLoads(), QSet<int>{3});
    s.action("actionDelete");
    EXPECT_EQ(s.doc().model().loads().size(), 2u);
}

TEST(View3dUi, AnOutOfPlaneLoadOnAFlatProjectMovesItToTheSpatialCalculation) {
    Screen s;
    ASSERT_TRUE(s.doc().addBar({0, 0, 0}, {4, 0, 0}));
    s.doc().select({}, {1});
    ASSERT_TRUE(s.doc().assignToSelection(2, 1));
    s.doc().clearSelection();
    EXPECT_FALSE(s.w.spatialView());
    s.open3d("toolSupport");
    s.view().fit();
    s.click({0, 0, 0});
    s.action("toolForce");
    choose(s, "newLoadAxis", static_cast<int>(model::LoadDirection::Depth));
    s.click({4, 0, 0});
    ASSERT_TRUE(s.doc().model().planar());
    EXPECT_TRUE(s.doc().model().spatial());
    s.action("actionView3d");
    EXPECT_TRUE(s.w.spatialView()) << "com carga fora do plano não há desenho 2D";
    s.action("plotMoment");
    EXPECT_TRUE(s.w.spatialView());
    s.action("actionAnalyze");
    ASSERT_TRUE(s.doc().spatialResults());
    EXPECT_NEAR(s.doc().spatialResults()->reactions.front().value[1], -10e3, 1e-6);
}

TEST(View3dUi, SupportLocksAreEditedInThePanel) {
    Screen s;
    s.open3d("toolSelect");
    corner(s);
    s.doc().select({1}, {});
    QApplication::processEvents();
    s.w.findChild<QAbstractButton*>("presetPinned")->click();
    EXPECT_EQ(s.doc().model().supports().at(1), viga::model::kPinned3d);
    QApplication::processEvents();
    s.w.findChild<QCheckBox*>("lockRZ")->click();  // trava o giro em torno da vertical
    auto expected = viga::model::kPinned3d;
    expected.rv = true;
    EXPECT_EQ(s.doc().model().supports().at(1), expected);
    QApplication::processEvents();
    s.w.findChild<QAbstractButton*>("presetNone")->click();
    EXPECT_TRUE(s.doc().model().supports().empty());
}

namespace {
using solverEffort = viga::solver::Effort;
QCheckBox* diagram(Screen& s, const char* name) { return s.w.findChild<QCheckBox*>(name); }
// Os textos escritos no último desenho.
QStringList written(Screen& s) {
    QApplication::processEvents();
    s.view().grab();
    return s.view().shownLabels();
}
// Sacada em L: 4 m em X, 2 m em Y, engaste na origem, 10 kN para baixo na ponta.
void balcony(Screen& s) {
    ASSERT_TRUE(s.doc().addBar({0, 0, 0}, {4, 0, 0}));  // E1
    ASSERT_TRUE(s.doc().addBar({4, 0, 0}, {4, 2, 0}));  // E2
    s.doc().select({}, {1, 2});
    ASSERT_TRUE(s.doc().assignToSelection(2, 1));
    ASSERT_TRUE(s.doc().setSupport({1}, viga::model::kFixed3d));
    viga::model::Load load{0, viga::model::LoadType::PointForce, -10e3};
    ASSERT_TRUE(s.doc().addLoadOnNode(load, 3));
    s.doc().clearSelection();
    s.w.findChild<QCheckBox*>("selfWeight")->setChecked(false);
    s.action("actionView3d");
    s.view().fit();
}
}

TEST(View3dUi, DiagramBoxesCalculateAndWriteTheValuesOnTheBars) {
    Screen s;
    s.open3d("toolSelect");
    balcony(s);
    ASSERT_TRUE(diagram(s, "view3dDiagramT")->isEnabled());
    ASSERT_FALSE(s.doc().spatialResults());
    diagram(s, "view3dDiagramT")->click();  // calcula sozinho
    ASSERT_TRUE(s.doc().spatialResults());
    EXPECT_EQ(s.view().diagrams(), unsigned(Canvas3D::TorsionMoment));
    EXPECT_FALSE(s.view().showDeformed()) << "a deformada sai da frente";
    auto texts = written(s);
    EXPECT_EQ(texts.filter(QRegularExpression("^T -?20,00$")).size(), 1) << texts.join('|').toStdString();
    EXPECT_TRUE(texts.filter(QRegularExpression("^Mz ")).isEmpty());
    // Combinar com o fletor: -40 no engaste (a viga AB) e -20 na segunda.
    diagram(s, "view3dDiagramM")->click();
    texts = written(s);
    EXPECT_TRUE(texts.contains("Mz -40,00")) << texts.join('|').toStdString();
    EXPECT_TRUE(texts.contains("Mz -20,00"));
    EXPECT_FALSE(texts.filter(QRegularExpression("^T ")).isEmpty());
    EXPECT_FALSE(texts.filter("FZ 10,00").isEmpty()) << "reações continuam";
    EXPECT_FALSE(texts.filter("10,00 kN (Z)").isEmpty()) << "a carga, com o eixo";
    shot(&s.w, "3d-diagramas");
    diagram(s, "view3dDiagramT")->click();
    diagram(s, "view3dDiagramM")->click();
    EXPECT_EQ(s.view().diagrams(), 0u);
    EXPECT_FALSE(s.view().showDeformed()) << "a deformada só aparece a pedido (0.23.0)";
}

TEST(View3dUi, ToolbarDiagramButtonsWorkOnSpatialStructures) {
    Screen s;
    s.open3d("toolSelect");
    balcony(s);
    s.action("plotShear");
    EXPECT_TRUE(s.w.spatialView());
    EXPECT_TRUE(s.doc().spatialResults());
    EXPECT_EQ(s.view().diagrams(), unsigned(Canvas3D::ShearForce));
    EXPECT_TRUE(diagram(s, "view3dDiagramV")->isChecked());
    EXPECT_TRUE(written(s).contains("Vy 10,00"));
    EXPECT_FALSE(s.w.findChild<QWidget*>("view3dCoordinates")->isVisible()) << "mais espaço para o desenho";
    s.action("plotMoment");
    EXPECT_EQ(s.view().diagrams(), unsigned(Canvas3D::BendingMoment));
    diagram(s, "view3dDiagramN")->click();
    EXPECT_TRUE(s.w.findChild<QAction*>("plotStructure")->isChecked()) << "combinados: nenhum botão sozinho";
    s.action("plotBuckling");
    EXPECT_TRUE(s.w.spatialView());
    s.action("plotStructure");
    EXPECT_EQ(s.view().diagrams(), 0u);
    EXPECT_TRUE(s.w.findChild<QWidget*>("view3dCoordinates")->isVisible());
    // Mudar o modelo descarta os resultados; nada fica desenhado.
    s.action("plotMoment");
    ASSERT_TRUE(s.doc().addNode3d({0, 0, 3}));
    EXPECT_FALSE(s.doc().spatialResults());
    EXPECT_TRUE(written(s).filter("Mz ").isEmpty());
    s.action("actionNew");
    EXPECT_EQ(s.view().diagrams(), 0u);
}

TEST(View3dUi, PointingAtABarReadsEveryEffortThere) {
    Screen s;
    s.open3d("toolSelect");
    balcony(s);
    s.action("plotMoment");
    const auto point = [&](Point3 at) {
        QApplication::processEvents();
        const QPointF where = s.view().screenOf(at);
        QMouseEvent move(QEvent::MouseMove, where, s.view().mapToGlobal(where), Qt::NoButton, Qt::NoButton,
                         Qt::NoModifier);
        QApplication::sendEvent(&s.view(), &move);
        s.view().grab();
        return s.view().readout();
    };
    const auto middle = point({2, 0, 0});
    ASSERT_EQ(middle.size(), 6) << middle.join('|').toStdString();
    EXPECT_EQ(middle[0], "V1, a 2,00 m de N1");
    EXPECT_EQ(middle[2], "Vy 10,00 kN · Vz 0,00 kN");
    EXPECT_TRUE(middle[3] == "T -20,00 kN·m" || middle[3] == "T 20,00 kN·m") << middle[3].toStdString();
    EXPECT_EQ(middle[4], "Mz -20,00 kN·m · My 0,00 kN·m");
    shot(&s.w, "3d-leitura");
    EXPECT_TRUE(point({2, 1, 0}).isEmpty()) << "fora das barras não há leitura";
}

TEST(View3dUi, LabelsMoveApartAndTheHiddenOnesAreCounted) {
    Screen s;
    ASSERT_TRUE(s.example());
    s.action("plotMoment");
    const auto texts = written(s);
    EXPECT_GT(texts.size(), 20);
    shot(&s.w, "3d-predio-momentos");
    // Na planta, o plano dos momentos está de frente: os diagramas são rebatidos.
    s.view().setShow(Canvas3D::Show::Plan, 6);
    s.view().setPreset(viga::view::Preset::Top);
    EXPECT_FALSE(written(s).filter(QRegularExpression("^Mz ")).isEmpty());
    shot(&s.w, "3d-predio-planta");
    s.view().setShow(Canvas3D::Show::All, 0);
    s.view().setPreset(viga::view::Preset::Isometric);
    s.view().zoom(0.3);
    written(s);
    EXPECT_GT(s.view().hiddenLabels(), 0);
    // A barra selecionada mostra os valores mesmo sem espaço.
    s.action("plotStructure");
    s.action("plotMoment");
    const int before = written(s).size();
    s.doc().select({}, {1});
    EXPECT_GE(written(s).size(), before);
    EXPECT_FALSE(written(s).filter(QRegularExpression("^M[yz] ")).isEmpty());
}
