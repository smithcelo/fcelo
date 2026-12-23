// Selecionar com o mouse, copiar e colar com prévia, no 2D e no 3D.
#include "ui/MainWindow.h"
#include "ui/PasteBar.h"

#include <QAction>
#include <QApplication>
#include <QLineEdit>
#include <QMouseEvent>
#include <QSpinBox>
#include <QTest>
#include <gtest/gtest.h>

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
    const viga::model::StructuralModel& model() { return doc().model(); }
    Canvas& flat() { return *w.canvas(); }
    Canvas3D& view() { return *w.view3d()->canvas(); }
    void action(const char* name) { w.findChild<QAction*>(name)->trigger(); }
    bool example(const char* file) {
        const bool ok = w.openProject(QString(VIGA_TESTS_DIR) + "/integration/" + file);
        QApplication::processEvents();
        return ok;
    }
    QPoint at(double x, double y) { return flat().camera().toScreen({x, y}).toPoint(); }
    static void move(QWidget& to, QPoint p, Qt::MouseButtons held = Qt::NoButton) {
        QMouseEvent event(QEvent::MouseMove, p, to.mapToGlobal(p), Qt::NoButton, held, Qt::NoModifier);
        QApplication::sendEvent(&to, &event);
    }
    static void drag(QWidget& on, QPoint from, QPoint to) {
        QTest::mousePress(&on, Qt::LeftButton, Qt::NoModifier, from);
        move(on, to, Qt::LeftButton);
        QTest::mouseRelease(&on, Qt::LeftButton, Qt::NoModifier, to);
    }
};

// Um andar no plano da frente: dois pilares de 3 m e a viga de 4 m.
void frame(Document& d) {
    ASSERT_TRUE(d.addNode(0, 0));
    ASSERT_TRUE(d.addNode(0, 3));
    ASSERT_TRUE(d.addNode(4, 3));
    ASSERT_TRUE(d.addNode(4, 0));
    ASSERT_TRUE(d.addElement(1, 2));
    ASSERT_TRUE(d.addElement(2, 3));
    ASSERT_TRUE(d.addElement(4, 3));
    ASSERT_TRUE(d.setSupport({1, 4}, viga::model::kFixed));
}

void shot(QWidget* widget, const char* name) {
    if (const char* folder = std::getenv("VIGA_SHOTS")) {
        QTest::qWait(30);
        widget->grab().save(QString("%1/%2.png").arg(folder, name));
    }
}
}

TEST(CopyPasteUi, WindowSelectsBarsNodesAndSupportsAndCrossingTakesWhatItTouches) {
    Screen s;
    frame(s.doc());
    s.flat().fitToModel();
    // Da esquerda para a direita: só o que está inteiro dentro.
    Screen::drag(s.flat(), s.at(-1, 4), s.at(1, -1));
    EXPECT_EQ(s.doc().selectedElements(), QSet<int>{1});
    EXPECT_EQ(s.doc().selectedNodes(), (QSet<int>{1, 2}));
    EXPECT_EQ(s.doc().selectedSupports(), QSet<int>{1});
    // Da direita para a esquerda: tudo o que a janela toca.
    s.doc().clearSelection();
    Screen::drag(s.flat(), s.at(2, 4), s.at(-1, 1));
    EXPECT_EQ(s.doc().selectedElements(), (QSet<int>{1, 2}));
}

TEST(CopyPasteUi, PreviewFollowsTheMouseOnOneAxisAndOnlyTheClickPastes) {
    Screen s;
    frame(s.doc());
    s.flat().fitToModel();
    s.action("actionSelectAll");
    s.action("actionCopy");
    s.action("actionPaste");
    ASSERT_TRUE(s.doc().pasting());
    EXPECT_EQ(s.model().elements().size(), 3u) << "nada muda antes de confirmar";
    // Mouse para cima e um pouco de lado: a translação é só vertical.
    s.flat().zoom(0.5);
    const QPoint up = s.at(0.3, 3);
    Screen::move(s.flat(), up);
    EXPECT_EQ(s.doc().pasting()->offset(), (Point3{0, 0, 3}));
    shot(&s.w, "colar-2d");
    QTest::mouseClick(&s.flat(), Qt::LeftButton, Qt::NoModifier, up);
    EXPECT_FALSE(s.doc().pasting());
    EXPECT_EQ(s.model().elements().size(), 6u);
    EXPECT_EQ(s.model().supports().size(), 2u);
    EXPECT_EQ(s.doc().selectedElements().size(), 3);
    s.doc().undoStack()->undo();
    EXPECT_EQ(s.model().elements().size(), 3u) << "um só passo de desfazer";
}

TEST(CopyPasteUi, TypedDistanceCopiesAndEscapeCancels) {
    Screen s;
    frame(s.doc());
    s.flat().fitToModel();
    s.action("actionSelectAll");
    s.action("actionCopy");
    s.action("actionPaste");
    QTest::keyClick(&s.flat(), Qt::Key_Escape);
    EXPECT_FALSE(s.doc().pasting());
    EXPECT_EQ(s.model().elements().size(), 3u);

    s.action("actionPaste");
    QTest::keyClick(&s.flat(), Qt::Key_X);  // trava em X
    auto* distance = s.w.findChild<QLineEdit*>("pasteDistance");
    distance->setFocus();
    QTest::keyClicks(distance, "6");
    s.w.findChild<QSpinBox*>("pasteCopies")->setValue(2);
    EXPECT_EQ(s.doc().pasting()->offset(), (Point3{6, 0, 0}));
    QTest::keyClick(distance, Qt::Key_Return);
    EXPECT_FALSE(s.doc().pasting());
    EXPECT_EQ(s.model().elements().size(), 9u);
    EXPECT_TRUE(s.model().nodeAtPoint({16, 0, 3}));
    EXPECT_EQ(s.model().supports().size(), 6u);
}

TEST(CopyPasteUi, PasteIn3dLocksDepthAndSnapsToNodes) {
    Screen s;
    ASSERT_TRUE(s.example("exemplo_3d.viga"));
    ASSERT_TRUE(s.w.spatialView());
    const auto bars = s.model().elements().size();
    s.action("actionSelectAll");
    s.action("actionCopy");
    s.action("actionPaste");
    ASSERT_TRUE(s.doc().pasting());
    QTest::keyClick(&s.view(), Qt::Key_Z);
    EXPECT_EQ(s.doc().pasting()->axis, Pasting::Axis::Z);
    const Point3 base = s.doc().clipboard()->base();
    double top = 0;
    for (const auto& [id, n] : s.model().nodes()) top = std::max(top, n.y);
    Screen::move(s.view(), s.view().screenOf({base.x, base.y, top}).toPoint());
    const Point3 offset = s.doc().pasting()->offset();
    EXPECT_EQ(offset.x, 0);
    EXPECT_EQ(offset.y, 0);
    EXPECT_NEAR(offset.z, top - base.z, 0.26);
    shot(&s.w, "colar-3d");
    // Distância digitada sobre o desenho vai para o campo e vale.
    QTest::keyClick(&s.view(), '3');
    EXPECT_NEAR(s.doc().pasting()->offset().z, 3, 1e-12);
    QTest::keyClick(s.w.findChild<QLineEdit*>("pasteDistance"), Qt::Key_Return);
    EXPECT_FALSE(s.doc().pasting());
    EXPECT_GT(s.model().elements().size(), bars);
}

TEST(CopyPasteUi, ClickIn3dSelectsASupportAndWindowSelectsAFloor) {
    Screen s;
    ASSERT_TRUE(s.example("exemplo_3d.viga"));
    ASSERT_FALSE(s.model().supports().empty());
    const int node = s.model().supports().begin()->first;
    const QPoint symbol = s.view().screenOf(s.model().point3d(node)).toPoint() + QPoint(0, 14);
    QApplication::processEvents();
    s.view().update();
    s.view().repaint();
    QTest::mouseClick(&s.view(), Qt::LeftButton, Qt::NoModifier, symbol);
    EXPECT_EQ(s.doc().selectedSupports(), QSet<int>{node});
    Screen::drag(s.view(), {5, 5}, {s.view().width() - 5, s.view().height() - 5});
    EXPECT_EQ(s.doc().selectedElements().size(), static_cast<qsizetype>(s.model().elements().size()));
    EXPECT_EQ(s.doc().selectedSupports().size(), static_cast<qsizetype>(s.model().supports().size()));
}

TEST(CopyPasteUi, PasteWithoutCopyOnlyWarns) {
    Screen s;
    frame(s.doc());
    s.action("actionPaste");
    EXPECT_FALSE(s.doc().pasting());
    s.action("actionCopy");  // nada selecionado
    EXPECT_FALSE(s.doc().hasClipboard());
}
