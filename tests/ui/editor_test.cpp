#include "ui/MainWindow.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QTemporaryDir>
#include <QTest>
#include <gtest/gtest.h>

using namespace viga::ui;

namespace {
struct Editor {
    MainWindow w{"inexistente"};
    Editor() {
        w.confirmDiscard = [] { return true; };
        w.document()->confirm = [](const QString&) { return true; };
        w.show();
        EXPECT_TRUE(QTest::qWaitForWindowExposed(&w));
        w.canvas()->setFocus();
    }
    Document& doc() { return *w.document(); }
    const viga::model::StructuralModel& model() { return doc().model(); }
    void action(const char* name) { w.findChild<QAction*>(name)->trigger(); }
    QPoint at(double x, double dy = 0) {
        return (w.canvas()->camera().toScreen({x, 0}) + QPointF(0, dy)).toPoint();
    }
    void click(double x, Qt::KeyboardModifiers m = {}, double dy = 0) {
        QTest::mouseClick(w.canvas(), Qt::LeftButton, m, at(x, dy));
    }
    // Duas barras: N1(0) – N2(4) – N3(10).
    void buildBeam() {
        for (double x : {0.0, 4.0, 10.0}) doc().addNode(x);
        doc().addElement(1, 2);
        doc().addElement(2, 3);
    }
    QString text(const char* name) {
        auto* label = w.findChild<QLabel*>(name);
        return label ? label->text() : QString("(ausente)");
    }
    void type(const char* name, const QString& value) {
        auto* edit = w.findChild<QLineEdit*>(name);
        ASSERT_NE(edit, nullptr) << name;
        edit->setFocus();
        edit->selectAll();
        QTest::keyClicks(edit, value);
        QTest::keyClick(edit, Qt::Key_Return);
    }
};
}

TEST(EditorUi, ClickInsertsSnappedNode) {
    Editor e;
    e.action("toolNode");
    e.click(2.3, {}, 20);  // um pouco fora do eixo e da grade
    ASSERT_EQ(e.model().nodes().size(), 1u);
    EXPECT_DOUBLE_EQ(e.model().nodes().at(1).x, 2);
    EXPECT_DOUBLE_EQ(e.model().nodes().at(1).y, 0);
}

TEST(EditorUi, SnapControlsChangeInsertion) {
    Editor e;
    auto* spacing = e.w.findChild<QComboBox*>("gridSpacing");
    spacing->setEditText("0,5");
    emit spacing->textActivated("0,5");
    EXPECT_DOUBLE_EQ(e.doc().snap().spacing, 0.5);
    e.action("toolNode");
    e.click(2.4);
    EXPECT_DOUBLE_EQ(e.model().nodes().at(1).x, 2.5);
    e.w.findChild<QCheckBox*>("snapEnabled")->setChecked(false);
    e.click(7.3);
    EXPECT_NEAR(e.model().nodes().at(2).x, 7.3, 0.05);
    EXPECT_NE(e.model().nodes().at(2).x, 7.5);
}

TEST(EditorUi, TwoClicksCreateElement) {
    Editor e;
    e.doc().addNode(0);
    e.doc().addNode(6);
    e.action("toolElement");
    e.click(6);
    e.click(0);
    ASSERT_EQ(e.model().elements().size(), 1u);
    EXPECT_EQ(e.model().elements().at(1).start, 1);
}

TEST(EditorUi, ClickAndShiftClickSelect) {
    Editor e;
    e.buildBeam();
    e.click(2);
    EXPECT_EQ(e.doc().selectedElements(), QSet<int>({1}));
    e.click(7, Qt::ShiftModifier);
    EXPECT_EQ(e.doc().selectedElements(), QSet<int>({1, 2}));
    e.click(2, Qt::ShiftModifier);
    EXPECT_EQ(e.doc().selectedElements(), QSet<int>({2}));
    e.click(4);
    EXPECT_EQ(e.doc().selectedNodes(), QSet<int>({2}));
    EXPECT_TRUE(e.doc().selectedElements().isEmpty());
    e.click(5, {}, 80);  // área vazia
    EXPECT_TRUE(e.doc().selectedNodes().isEmpty());
}

TEST(EditorUi, PanelShowsCommonOrVariedValues) {
    Editor e;
    e.buildBeam();
    e.doc().select({}, {1});
    EXPECT_EQ(e.text("elementLength"), "4");
    e.doc().select({}, {1, 2});
    EXPECT_EQ(e.text("elementLength"), "Valores variados");
    ASSERT_TRUE(e.doc().moveNode(3, 8));
    EXPECT_EQ(e.text("elementLength"), "4");
}

TEST(EditorUi, PanelEditsCoordinates) {
    Editor e;
    e.type("newNodeX", "2,5");
    ASSERT_EQ(e.model().nodes().size(), 1u);
    EXPECT_DOUBLE_EQ(e.model().nodes().at(1).x, 2.5);  // digitado: sem snap
    e.doc().select({1}, {});
    e.type("nodeX", "3,75");
    EXPECT_DOUBLE_EQ(e.model().nodes().at(1).x, 3.75);
    e.type("nodeX", "abc");
    EXPECT_DOUBLE_EQ(e.model().nodes().at(1).x, 3.75);
}

TEST(EditorUi, DeleteAsksBeforeRemovingElements) {
    Editor e;
    e.buildBeam();
    QString question;
    e.doc().confirm = [&](const QString& q) { question = q; return false; };
    e.doc().select({2}, {});
    e.action("actionDelete");
    EXPECT_EQ(e.model().nodes().size(), 3u);
    EXPECT_TRUE(question.contains("E1, E2")) << question.toStdString();
    e.doc().confirm = [](const QString&) { return true; };
    e.action("actionDelete");
    EXPECT_EQ(e.model().nodes().size(), 2u);
    EXPECT_TRUE(e.model().elements().empty());
}

TEST(EditorUi, CtrlZAndCtrlY) {
    Editor e;
    e.buildBeam();
    const auto full = e.model();
    e.doc().select({2}, {});
    e.action("actionDelete");
    QTest::keyClick(e.w.canvas(), Qt::Key_Z, Qt::ControlModifier);
    EXPECT_EQ(e.model(), full);
    QTest::keyClick(e.w.canvas(), Qt::Key_Y, Qt::ControlModifier);
    EXPECT_EQ(e.model().nodes().size(), 2u);
}

TEST(EditorUi, ToolbarShowsShortcuts) {
    Editor e;
    e.buildBeam();  // o texto do menu muda; o do botão não
    const std::pair<const char*, const char*> expected[] = {
        {"actionUndo", "Desfazer (Ctrl+Z)"}, {"actionRedo", "Refazer (Ctrl+Y)"},
        {"actionDelete", "Excluir (Del)"}, {"actionFit", "Enquadrar (F)"}};
    for (const auto& [name, text] : expected)
        EXPECT_EQ(e.w.findChild<QAction*>(name)->iconText(), text) << name;
}

TEST(EditorUi, ZoomPanAndFit) {
    Editor e;
    e.buildBeam();
    EXPECT_EQ(e.w.findChild<QAction*>("actionFit")->iconText(), "Enquadrar (F)");
    e.action("actionFit");
    const double fitted = e.w.canvas()->camera().scale();
    e.action("actionZoomIn");
    EXPECT_GT(e.w.canvas()->camera().scale(), fitted);
    const double center = e.w.canvas()->camera().center().x();
    QTest::mousePress(e.w.canvas(), Qt::RightButton, {}, {200, 100});
    QMouseEvent move(QEvent::MouseMove, QPointF(250, 100), e.w.canvas()->mapToGlobal(QPointF(250, 100)),
                     Qt::NoButton, Qt::RightButton, {});
    QApplication::sendEvent(e.w.canvas(), &move);
    QTest::mouseRelease(e.w.canvas(), Qt::RightButton, {}, {250, 100});
    EXPECT_LT(e.w.canvas()->camera().center().x(), center);
    e.action("actionFit");
    EXPECT_DOUBLE_EQ(e.w.canvas()->camera().scale(), fitted);
}

TEST(EditorUi, LabelsIdentifyNodesAndElements) {
    Editor e;
    e.buildBeam();
    QStringList names;
    for (const auto& label : e.w.canvas()->labels()) names << label.first;
    EXPECT_EQ(names, QStringList({"N1", "N2", "N3", "E1", "E2"}));
}

TEST(EditorUi, SaveOpenAndUnsavedMark) {
    Editor e;
    e.buildBeam();
    EXPECT_TRUE(e.doc().isModified());
    QTemporaryDir dir;
    const QString path = dir.filePath("viga.viga");
    ASSERT_TRUE(e.doc().save(path));
    EXPECT_FALSE(e.doc().isModified());
    e.action("actionNew");
    EXPECT_TRUE(e.model().nodes().empty());
    ASSERT_TRUE(e.w.openProject(path));
    EXPECT_EQ(e.model().elements().size(), 2u);
    e.doc().addNode(12);
    bool asked = false;
    e.w.confirmDiscard = [&] { asked = true; return false; };
    EXPECT_FALSE(e.w.close());
    EXPECT_TRUE(asked);
}
