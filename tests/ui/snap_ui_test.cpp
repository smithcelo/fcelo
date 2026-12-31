// Snaps escolhidos um a um, espelhar e girar cópia, pela tela, no 2D e no 3D.
#include "ui/MainWindow.h"
#include "ui/PasteBar.h"
#include "ui/SnapButton.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPushButton>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QTest>
#include <gtest/gtest.h>

#include <cmath>
#include <cstdlib>

using namespace viga::ui;
using viga::model::Point3;
using viga::view::Snap;

namespace {
void send(QWidget* to, QEvent::Type type, QPoint at, Qt::MouseButton button, Qt::MouseButtons held) {
    QMouseEvent event(type, at, to->mapToGlobal(at), button, held, Qt::NoModifier);
    QApplication::sendEvent(to, &event);
}
struct Screen {
    MainWindow w{"inexistente"};
    QStringList said;
    Screen() {
        w.confirmDiscard = [] { return true; };
        doc().confirm = [](const QString&) { return true; };
        QObject::connect(&doc(), &Document::message, &w, [this](const QString& text) { said << text; });
        w.resize(1500, 850);
        w.show();
        w.activateWindow();
        EXPECT_TRUE(QTest::qWaitForWindowExposed(&w));
    }
    Document& doc() { return *w.document(); }
    const viga::model::StructuralModel& model() { return doc().model(); }
    Canvas& flat() { return *w.canvas(); }
    Canvas3D& view() { return *w.view3d()->canvas(); }
    void action(const char* name) { w.findChild<QAction*>(name)->trigger(); }
    template <class T> T* find(const char* name) { return w.findChild<T*>(name); }
    QPoint at(double x, double y) { return flat().camera().toScreen({x, y}).toPoint(); }
    void move(QPoint p) { send(&flat(), QEvent::MouseMove, p, Qt::NoButton, Qt::NoButton); }
    void click(QPoint p) {
        move(p);
        send(&flat(), QEvent::MouseButtonPress, p, Qt::LeftButton, Qt::LeftButton);
        send(&flat(), QEvent::MouseButtonRelease, p, Qt::LeftButton, Qt::NoButton);
    }
    QPoint over(Point3 p) { return view().screenOf(p).toPoint(); }
    void move3d(QPoint p) { send(&view(), QEvent::MouseMove, p, Qt::NoButton, Qt::NoButton); }
    void click3d(QPoint p) {
        move3d(p);
        send(&view(), QEvent::MouseButtonPress, p, Qt::LeftButton, Qt::LeftButton);
        send(&view(), QEvent::MouseButtonRelease, p, Qt::LeftButton, Qt::NoButton);
    }
    void only(Snap kind) { doc().setSnapChoice({true, static_cast<unsigned>(kind)}); }
};

void shot(QWidget* widget, const char* name) {
    if (const char* folder = std::getenv("VIGA_SHOTS")) {
        QTest::qWait(30);
        widget->grab().save(QString("%1/%2.png").arg(folder, name));
    }
}

// Meio pórtico: pilar engastado e viga inclinada até o topo, com carga.
void half(Document& d) {
    for (const auto& [x, y] : {std::pair{0.0, 0.0}, std::pair{0.0, 3.0}, std::pair{4.3, 4.1}}) ASSERT_TRUE(d.addNode(x, y));
    ASSERT_TRUE(d.addElement(1, 2));
    ASSERT_TRUE(d.addElement(2, 3));
    ASSERT_TRUE(d.setSupport({1}, viga::model::kFixed));
    ASSERT_TRUE(d.addLoadOnElement(viga::model::Load{0, viga::model::LoadType::PointForce, -5e3}, 2, 1));
}
}

TEST(SnapUi, MiddleAndCrossingInTheFlatDrawing) {
    Screen s;
    for (const auto& [x, y] : {std::pair{0.0, 0.0}, std::pair{7.3, 4.0}, std::pair{0.0, 4.0}, std::pair{7.3, 0.0}, std::pair{9.0, 0.0}, std::pair{9.0, 2.5}})
        ASSERT_TRUE(s.doc().addNode(x, y));
    ASSERT_TRUE(s.doc().addElement(1, 2));
    ASSERT_TRUE(s.doc().addElement(3, 4));
    ASSERT_TRUE(s.doc().addElement(5, 6));
    s.flat().fitToModel();
    s.action("toolNode");
    s.move(s.at(3.65, 2) + QPoint(4, 3));
    shot(&s.w, "snap-intersecao");
    int asked = 0;
    s.doc().confirm = [&](const QString&) { return ++asked > 0; };
    s.click(s.at(3.65, 2) + QPoint(4, 3));
    ASSERT_EQ(s.model().nodes().size(), 7u);
    EXPECT_EQ(s.model().point3d(7), (Point3{3.65, 0, 2}));
    EXPECT_EQ(s.model().elements().size(), 5u) << "as duas foram divididas";
    EXPECT_EQ(s.model().elementsOf(7).size(), 4u);
    EXPECT_EQ(asked, 0);
    EXPECT_TRUE(s.said.last().contains("unidas")) << s.said.last().toStdString();
    s.click(s.at(9, 1.25) + QPoint(4, 3));
    ASSERT_EQ(s.model().nodes().size(), 8u);
    EXPECT_EQ(s.model().point3d(8), (Point3{9, 0, 1.25}));
    // Uma barra pode começar e terminar no meio de outra.
    s.doc().undoStack()->undo();
    s.action("toolElement");
    s.click(s.at(3.65, 2));
    s.click(s.at(9, 1.25) + QPoint(3, 3));
    ASSERT_EQ(s.model().nodes().size(), 8u);
    EXPECT_EQ(s.model().elementsOf(8).size(), 3u);
    // Com o meio desligado, vale a grade.
    s.doc().undoStack()->undo();
    s.doc().setSnapChoice({true, 255u & ~static_cast<unsigned>(Snap::Middle)});
    s.action("toolNode");
    s.click(s.at(9, 1.25) + QPoint(4, 3));
    ASSERT_EQ(s.model().nodes().size(), 8u);
    EXPECT_EQ(s.model().point3d(8), (Point3{9, 0, 1}));
}

TEST(SnapUi, ListTurnsEachOneEverythingAndNothing) {
    Screen s;
    auto* button = s.find<SnapButton>("snapButton");
    ASSERT_TRUE(button);
    EXPECT_TRUE(button->isChecked());
    const auto box = [&](Snap kind) { return button->menu()->findChild<QCheckBox*>(QString("snap%1").arg(static_cast<unsigned>(kind))); };
    for (const Snap kind : viga::view::kSnaps) {
        ASSERT_TRUE(box(kind));
        EXPECT_TRUE(box(kind)->isChecked());
    }
    box(Snap::Middle)->click();
    EXPECT_FALSE(s.doc().snapChoice().has(Snap::Middle));
    EXPECT_TRUE(s.doc().snapChoice().has(Snap::Node));
    if (std::getenv("VIGA_SHOTS")) {
        button->menu()->popup(button->mapToGlobal(QPoint(0, -button->menu()->sizeHint().height())));
        shot(button->menu(), "snap-lista");
        button->menu()->close();
    }
    // F3 desliga e devolve a mesma escolha.
    QTest::keyClick(&s.w, Qt::Key_F3);
    EXPECT_FALSE(s.doc().snapChoice().on);
    EXPECT_FALSE(box(Snap::Node)->isChecked());
    QTest::keyClick(&s.w, Qt::Key_F3);
    EXPECT_TRUE(s.doc().snapChoice().has(Snap::Node));
    EXPECT_FALSE(s.doc().snapChoice().has(Snap::Middle));
    button->menu()->findChild<QPushButton*>("snapNone")->click();
    EXPECT_FALSE(s.doc().snapChoice().on);
    EXPECT_FALSE(s.doc().snap().enabled) << "a grade também";
    EXPECT_FALSE(s.find<QCheckBox>("snapEnabled")->isChecked());
    // Com tudo desligado, marcar um liga só ele.
    box(Snap::Centre)->click();
    EXPECT_TRUE(s.doc().snapChoice().has(Snap::Centre));
    EXPECT_FALSE(s.doc().snapChoice().has(Snap::Node));
    button->menu()->findChild<QPushButton*>("snapAll")->click();
    for (const Snap kind : viga::view::kSnaps) EXPECT_TRUE(s.doc().snapChoice().has(kind));
    EXPECT_TRUE(s.doc().snap().enabled);
}

TEST(SnapUi, WithEverythingOffTheCursorIsFree) {
    Screen s;
    ASSERT_TRUE(s.doc().addNode(0, 0));
    ASSERT_TRUE(s.doc().addNode(6, 0));
    ASSERT_TRUE(s.doc().addElement(1, 2));
    s.flat().fitToModel();
    s.find<SnapButton>("snapButton")->menu()->findChild<QPushButton*>("snapNone")->click();
    s.action("toolNode");
    const QPoint p = s.at(3, 0) + QPoint(5, -7);  // perto do meio da barra
    const QPointF raw = s.flat().camera().toWorld(p);
    s.click(p);
    ASSERT_EQ(s.model().nodes().size(), 3u);
    EXPECT_DOUBLE_EQ(s.model().nodes().at(3).x, raw.x());
    EXPECT_DOUBLE_EQ(s.model().nodes().at(3).y, raw.y());
    EXPECT_EQ(s.model().elements().size(), 1u);
}

TEST(SnapUi, ChoiceIsRememberedByTheProgram) {
    QTemporaryDir dir;
    {
        Screen s;
        s.w.enableSession(dir.filePath("dados"));
        EXPECT_EQ(s.doc().snapChoice(), viga::view::SnapChoice{});
        s.doc().setSnapChoice({false, static_cast<unsigned>(Snap::Node) | static_cast<unsigned>(Snap::Middle)});
        s.w.close();
    }
    Screen again;
    again.w.enableSession(dir.filePath("dados"));
    EXPECT_FALSE(again.doc().snapChoice().on);
    EXPECT_EQ(again.doc().snapChoice().kinds, 3u);
}

TEST(SnapUi, PerpendicularAlignedAndCentreIn3d) {
    Screen s;
    s.action("actionView3d");
    ASSERT_TRUE(s.doc().addBar({0, 0, 0}, {8, 3, 0}));
    ASSERT_TRUE(s.doc().addNode3d({2.37, 6, 0}));
    s.view().setPreset(viga::view::Preset::Top);
    s.view().fit();
    s.action("toolElement");
    s.click3d(s.over({2.37, 6, 0}));
    ASSERT_TRUE(s.view().start());
    // Pé da perpendicular do nó 3 até a barra.
    const double t = (2.37 * 8 + 6 * 3) / 73;
    const Point3 foot{8 * t, 3 * t, 0};
    s.move3d(s.over(foot) + QPoint(3, 4));
    const auto at = s.view().current();
    ASSERT_TRUE(at);
    EXPECT_EQ(at->snap, Snap::Perpendicular);
    EXPECT_NEAR(at->point.x, foot.x, 1e-8);
    EXPECT_NEAR(at->point.y, foot.y, 1e-8);
    shot(&s.w, "snap-perpendicular");
    s.click3d(s.over(foot) + QPoint(3, 4));
    ASSERT_EQ(s.model().elements().size(), 3u);
    s.view().cancel();
    // Alinhado com o nó em X = 2,37, fora da grade; Y fica na grade.
    s.action("toolNode");
    const QPoint near = s.over({2.37, 4, 0}) + QPoint(2, 2);
    s.move3d(near);
    const auto line = s.view().current();
    ASSERT_TRUE(line);
    EXPECT_EQ(line->snap, Snap::Aligned);
    EXPECT_DOUBLE_EQ(line->point.x, 2.37);
    EXPECT_DOUBLE_EQ(line->point.y, 4);
    shot(&s.w, "snap-alinhado");
    s.doc().setSnapChoice({true, 255u & ~static_cast<unsigned>(Snap::Aligned)});
    s.move3d(near);
    EXPECT_DOUBLE_EQ(s.view().current()->point.x, 2) << "sem ele, a grade";
    // Centro do pilar que atravessa a cota da planta.
    s.doc().setSnapChoice({});
    ASSERT_TRUE(s.doc().addBar({5.2, 7.1, 0}, {5.2, 7.1, 3}));
    s.view().setShow(Canvas3D::Show::Plan, 1.2);
    s.view().fit();
    s.action("toolNode");
    s.move3d(s.over({5.2, 7.1, 1.2}) + QPoint(4, 3));
    const auto centre = s.view().current();
    ASSERT_TRUE(centre);
    EXPECT_EQ(centre->snap, Snap::Centre);
    EXPECT_NEAR(centre->point.x, 5.2, 1e-9);
}

TEST(MirrorUi, HalfFrameToTheOtherSideWithTwoClicks) {
    Screen s;
    half(s.doc());
    s.flat().fitToModel();
    s.flat().zoom(0.45);
    s.action("actionMirror");
    EXPECT_FALSE(s.doc().pasting());
    EXPECT_TRUE(s.said.last().contains("Selecione")) << s.said.last().toStdString();
    s.action("actionSelectAll");
    s.action("actionMirror");
    ASSERT_TRUE(s.doc().pasting());
    ASSERT_TRUE(s.find<PasteBar>("pasteBar")->isVisible());
    EXPECT_TRUE(s.find<QLabel>("pasteTitle")->text().contains("Espelhar"));
    s.click(s.at(4.3, 4.1) + QPoint(3, 2));  // o nó do topo
    ASSERT_TRUE(s.doc().pasting()->pivot);
    EXPECT_EQ(*s.doc().pasting()->pivot, (Point3{4.3, 0, 4.1}));
    EXPECT_EQ(s.model().elements().size(), 2u) << "nada muda antes de confirmar";
    s.move(s.at(7, 3.8));
    shot(&s.w, "espelhar-2d");
    s.click(s.at(7, 3.8));
    EXPECT_FALSE(s.doc().pasting());
    ASSERT_EQ(s.model().elements().size(), 4u);
    EXPECT_EQ(s.model().nodes().size(), 5u) << "o topo é um nó só";
    EXPECT_TRUE(s.model().nodeAtPoint({8.6, 0, 3}));
    EXPECT_EQ(s.model().supports().size(), 2u);
    EXPECT_EQ(s.model().loads().size(), 2u);
    EXPECT_EQ(s.doc().selectedElements().size(), 2) << "a cópia fica selecionada";
    EXPECT_FALSE(s.model().spatial());
    s.doc().undoStack()->undo();
    EXPECT_EQ(s.model().elements().size(), 2u) << "um só Ctrl+Z";
}

TEST(MirrorUi, TypedAxisInclinedAxisAndCancel) {
    Screen s;
    half(s.doc());
    s.flat().fitToModel();
    s.flat().zoom(0.4);
    s.action("actionSelectAll");
    s.action("actionMirror");
    QTest::keyClick(&s.flat(), Qt::Key_Escape);
    EXPECT_FALSE(s.doc().pasting());
    // Direção e posição digitadas: não precisa clicar em ponto nenhum.
    s.action("actionMirror");
    QTest::keyClick(&s.flat(), Qt::Key_X);
    QTest::keyClick(&s.flat(), '5');
    auto* field = s.find<QLineEdit>("pasteDistance");
    EXPECT_EQ(field->text(), "5");
    QTest::keyClick(field, Qt::Key_Return);
    EXPECT_FALSE(s.doc().pasting());
    EXPECT_TRUE(s.model().nodeAtPoint({5.7, 0, 4.1}));
    EXPECT_TRUE(s.model().nodeAtPoint({10, 0, 0}));
    s.doc().undoStack()->undo();
    // Eixo inclinado, por dois pontos: a 45°, X e Y trocam.
    s.action("actionSelectAll");
    s.action("actionMirror");
    s.doc().editPaste([](Pasting& p) { p.axis = Pasting::Axis::Free; });
    s.click(s.at(6, 0));
    ASSERT_TRUE(s.doc().pasting());
    s.click(s.at(9, 3));
    EXPECT_FALSE(s.doc().pasting());
    EXPECT_TRUE(s.model().nodeAtPoint({9, 0, -6})) << "(0, 3) em torno de y = x − 6";
    EXPECT_EQ(s.model().elements().size(), 4u);
}

TEST(MirrorUi, TurnedCopiesIn3dAroundAPoint) {
    Screen s;
    s.action("actionView3d");
    ASSERT_TRUE(s.doc().addBar({2, 0, 0}, {5, 0, 0}));
    ASSERT_TRUE(s.doc().addBar({5, 0, 0}, {5, 0, 3}));
    s.view().setPreset(viga::view::Preset::Top);
    s.view().fit();
    s.view().zoom(0.4);
    s.action("actionSelectAll");
    s.action("actionTurn");
    ASSERT_TRUE(s.doc().pasting());
    s.click3d(s.over({0, 0, 0}));
    ASSERT_TRUE(s.doc().pasting()->pivot);
    s.move3d(s.over({0.3, 4, 0}));
    EXPECT_NEAR(s.doc().pasting()->angle(), 90, 1e-9) << "de 15 em 15 graus";
    s.find<QSpinBox>("pasteCopies")->setValue(3);
    shot(&s.w, "girar-3d");
    s.click3d(s.over({0.3, 4, 0}));
    EXPECT_FALSE(s.doc().pasting());
    EXPECT_EQ(s.model().elements().size(), 8u);
    for (const Point3 p : {Point3{0, 5, 3}, Point3{-5, 0, 3}, Point3{0, -5, 3}}) EXPECT_TRUE(s.model().nodeAtPoint(p));
    s.doc().undoStack()->undo();
    EXPECT_EQ(s.model().elements().size(), 2u);
    // Ângulo digitado.
    s.action("actionSelectAll");
    s.action("actionTurn");
    s.click3d(s.over({0, 0, 0}));
    QTest::keyClick(&s.view(), '3');
    auto* field = s.find<QLineEdit>("pasteDistance");
    QTest::keyClicks(field, "0");
    QTest::keyClick(field, Qt::Key_Return);
    EXPECT_FALSE(s.doc().pasting());
    EXPECT_TRUE(s.model().nodeAtPoint({5 * std::cos(M_PI / 6), 2.5, 3}));
}

TEST(MirrorUi, Mirrors3dBuildingToTheSideOfTheMouse) {
    Screen s;
    ASSERT_TRUE(s.w.openProject(QString(VIGA_TESTS_DIR) + "/integration/exemplo_3d.viga"));
    QApplication::processEvents();
    const auto before = s.model();
    double right = -1e9;
    for (const auto& [id, n] : before.nodes()) right = std::max(right, n.x);
    int corner = 0;
    for (const auto& [id, n] : before.nodes())
        if (n.x == right) corner = id;
    s.view().zoom(0.5);
    s.action("actionSelectAll");
    s.action("actionMirror");
    s.click3d(s.over(before.point3d(corner)));
    ASSERT_TRUE(s.doc().pasting()->pivot);
    EXPECT_EQ(*s.doc().pasting()->pivot, before.point3d(corner));
    const Point3 c = before.point3d(corner);
    s.move3d(s.over({c.x + 4, c.y, c.z}));
    shot(&s.w, "espelhar-3d");
    s.click3d(s.over({c.x + 4, c.y, c.z}));
    EXPECT_FALSE(s.doc().pasting());
    std::size_t plane = 0;
    for (const auto& [id, n] : before.nodes()) plane += n.x == right;
    EXPECT_EQ(s.model().nodes().size(), 2 * before.nodes().size() - plane);
    EXPECT_TRUE(s.model().validate().empty());
    ASSERT_TRUE(s.doc().analyze());
}
