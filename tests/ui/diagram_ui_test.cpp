#include "ui/MainWindow.h"

#include <QAction>
#include <QSlider>
#include <QTest>
#include <gtest/gtest.h>

using viga::ui::MainWindow;
using viga::ui::Plot;

namespace {
struct Screen {
    MainWindow w{"inexistente"};
    Screen(const char* name) {
        w.confirmDiscard = [] { return true; };
        w.resize(1100, 700);
        w.show();
        EXPECT_TRUE(QTest::qWaitForWindowExposed(&w));
        EXPECT_TRUE(w.openProject(QString::fromStdString(std::string(VIGA_TESTS_DIR) + "/beams/" + name + "/" + name + ".viga")));
    }
    void action(const char* name) { w.findChild<QAction*>(name)->trigger(); }
    double axis() { return w.canvas()->camera().toScreen({0, 0}).y(); }
};
}

TEST(DiagramUi, ShearPositiveIsDrawnAbove) {
    Screen s("simply_supported_uniform_load");
    s.action("plotShear");  // calcula sozinho
    ASSERT_EQ(s.w.canvas()->plot(), Plot::Shear);
    const auto d = s.w.canvas()->diagram();
    ASSERT_EQ(d.labels.size(), 2);
    EXPECT_EQ(d.labels[0].text, "40");
    EXPECT_LT(d.labels[0].point.y(), s.axis());
    EXPECT_GT(d.labels[1].point.y(), s.axis());
    EXPECT_TRUE(d.title.join(' ').contains("Máximo: 40 kN"));
}

TEST(DiagramUi, MomentIsDrawnOnTensionSide) {
    Screen simple("simply_supported_uniform_load");
    simple.action("plotMoment");
    auto d = simple.w.canvas()->diagram();
    ASSERT_EQ(d.labels.size(), 1);
    EXPECT_GT(d.labels[0].point.y(), simple.axis());  // traciona embaixo
    EXPECT_TRUE(d.labels[0].extreme);
    Screen cantilever("cantilever_point_load");
    cantilever.action("plotMoment");
    d = cantilever.w.canvas()->diagram();
    ASSERT_FALSE(d.labels.isEmpty());
    EXPECT_LT(d.labels[0].point.y(), cantilever.axis());  // traciona em cima
}

TEST(DiagramUi, ScaleChangesHeight) {
    Screen s("simply_supported_uniform_load");
    s.action("plotMoment");
    const double before = s.w.canvas()->diagram().labels[0].point.y() - s.axis();
    s.w.findChild<QSlider*>("diagramScale")->setValue(200);
    const double after = s.w.canvas()->diagram().labels[0].point.y() - s.axis();
    EXPECT_NEAR(before, viga::ui::kDiagramHeight, 0.01);
    EXPECT_NEAR(after, 2 * before, 0.01);
}

TEST(DiagramUi, EditingToolOrChangeReturnsToStructure) {
    Screen s("cantilever_point_load");
    s.action("plotShear");
    s.action("toolForce");
    EXPECT_EQ(s.w.canvas()->plot(), Plot::Structure);
    s.action("plotMoment");
    // No diagrama um clique não altera nem seleciona nada.
    QTest::mouseClick(s.w.canvas(), Qt::LeftButton, {}, s.w.canvas()->camera().toScreen({0, 0}).toPoint());
    EXPECT_TRUE(s.w.document()->selectedNodes().isEmpty());
    ASSERT_TRUE(s.w.document()->moveNode(2, 4));
    EXPECT_EQ(s.w.canvas()->plot(), Plot::Structure);
    s.w.document()->setSupport({1}, {});
    EXPECT_FALSE(s.w.showPlot(Plot::Shear));  // instável: fica na estrutura
    EXPECT_EQ(s.w.canvas()->plot(), Plot::Structure);
    EXPECT_TRUE(s.w.findChild<QAction*>("plotStructure")->isChecked());
}
