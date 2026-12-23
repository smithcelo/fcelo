// Botões "Valores" e "Avisos" e a imagem guardada da vista 3D.
#include "ui/MainWindow.h"

#include <QAction>
#include <QApplication>
#include <QLabel>
#include <QMouseEvent>
#include <QTest>
#include <gtest/gtest.h>

using namespace viga::ui;

namespace {
struct Screen {
    MainWindow w{"inexistente"};
    explicit Screen(const char* file) {
        w.confirmDiscard = [] { return true; };
        w.resize(1400, 850);
        w.show();
        EXPECT_TRUE(QTest::qWaitForWindowExposed(&w));
        EXPECT_TRUE(w.openProject(QString(VIGA_TESTS_DIR) + "/integration/" + file));
        QApplication::processEvents();
        EXPECT_TRUE(w.document()->analyze());
        QApplication::processEvents();
    }
    void toggle(const char* name) {
        w.findChild<QAction*>(name)->toggle();
        QApplication::processEvents();
    }
    bool visible(const char* name) { return w.findChild<QLabel*>(name)->isVisible(); }
};
}

TEST(DisplayUi, MovingTheMouseDoesNotRedrawTheWhole3dScene) {
    Screen s("exemplo_3d.viga");
    ASSERT_TRUE(s.w.spatialView());
    Canvas3D& view = *s.w.view3d()->canvas();
    view.setDiagrams(Canvas3D::BendingMoment);
    view.fit();
    view.grab();
    const int rendered = view.sceneRenders();
    for (int i = 0; i < 5; ++i) {
        const QPointF at(200 + 40 * i, 200);
        QMouseEvent move(QEvent::MouseMove, at, view.mapToGlobal(at), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(&view, &move);
        view.grab();
    }
    EXPECT_EQ(view.sceneRenders(), rendered);
    view.zoom(1.2);
    view.grab();
    EXPECT_EQ(view.sceneRenders(), rendered + 1);
    s.w.document()->select({}, {1});
    view.grab();
    EXPECT_EQ(view.sceneRenders(), rendered + 2);
}

TEST(DisplayUi, ValuesCanBeHiddenIn3dAndIn2d) {
    Screen s("exemplo_3d.viga");
    Canvas3D& view = *s.w.view3d()->canvas();
    view.setDiagrams(Canvas3D::BendingMoment);
    view.fit();
    view.grab();
    EXPECT_FALSE(view.shownLabels().filter("Mz").isEmpty());
    s.toggle("actionValues");
    view.grab();
    EXPECT_TRUE(view.shownLabels().filter("Mz").isEmpty());
    s.toggle("actionValues");
    view.grab();
    EXPECT_FALSE(view.shownLabels().filter("Mz").isEmpty());
    s.toggle("actionValues");
    EXPECT_FALSE(s.w.canvas()->showValues());
}

TEST(DisplayUi, WarningsCanBeHidden) {
    Screen s("exemplo_3d.viga");
    ASSERT_FALSE(s.w.document()->stressWarnings().empty() && s.w.document()->deflectionWarnings().empty());
    EXPECT_TRUE(s.visible("stressBanner") || s.visible("deflectionBanner"));
    EXPECT_FALSE(s.visible("hiddenAlertsBanner"));
    s.toggle("actionAlerts");
    EXPECT_FALSE(s.visible("stressBanner") || s.visible("deflectionBanner") || s.visible("overloadBanner"));
    EXPECT_TRUE(s.visible("hiddenAlertsBanner"));
    EXPECT_TRUE(s.w.canvas()->alertBoxes().isEmpty());
    Canvas3D& view = *s.w.view3d()->canvas();
    view.grab();
    EXPECT_TRUE(view.shownLabels().filter("permitida").isEmpty());
    s.toggle("actionAlerts");
    EXPECT_FALSE(s.visible("hiddenAlertsBanner"));
    view.grab();
    EXPECT_FALSE(view.shownLabels().filter("permitida").isEmpty());
}
