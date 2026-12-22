#include "ui/MainWindow.h"
#include "visualization/Symbols.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QLineEdit>
#include <QTest>
#include <gtest/gtest.h>

using namespace viga::ui;
namespace model = viga::model;

namespace {
struct Screen {
    MainWindow w{"inexistente"};
    Screen() {
        w.confirmDiscard = [] { return true; };
        w.document()->confirm = [](const QString&) { return true; };
        w.resize(1100, 700);
        w.show();
        EXPECT_TRUE(QTest::qWaitForWindowExposed(&w));
        for (double x : {0.0, 4.0, 10.0}) doc().addNode(x);
        doc().addElement(1, 2);
        doc().addElement(2, 3);
    }
    Document& doc() { return *w.document(); }
    const model::StructuralModel& m() { return doc().model(); }
    void action(const char* name) { w.findChild<QAction*>(name)->trigger(); }
    QPoint at(double x) { return w.canvas()->camera().toScreen({x, 0}).toPoint(); }
    void click(QPoint p) { QTest::mouseClick(w.canvas(), Qt::LeftButton, {}, p); }
    void choose(const char* name, int index) {
        auto* box = w.findChild<QComboBox*>(name);
        ASSERT_NE(box, nullptr) << name;
        box->setCurrentIndex(index);
        emit box->activated(index);
    }
    void check(const char* name) {
        auto* box = w.findChild<QCheckBox*>(name);
        ASSERT_NE(box, nullptr) << name;
        box->click();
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

TEST(SupportUi, ToolPlacesAndPanelChangesSupport) {
    Screen s;
    s.action("toolSupport");
    s.check("lockR");  // articulado + rotação = engaste
    s.click(s.at(0));
    EXPECT_EQ(s.m().supports().at(1), model::kFixed);
    s.action("toolSelect");
    s.click(s.at(0));
    s.check("lockX");
    s.check("lockR");
    EXPECT_EQ(s.m().supports().at(1), model::kRoller);
    s.doc().undoStack()->undo();
    EXPECT_EQ(s.m().supports().at(1), (model::Support{false, true, true}));
}

TEST(SupportUi, LocksChangeOneDirectionInEveryNode) {
    Screen s;
    s.doc().setSupport({1}, model::kRoller);
    s.doc().setSupport({3}, model::kFixed);
    s.doc().select({}, {}, {}, {1, 3});
    auto* x = s.w.findChild<QCheckBox*>("lockX");
    ASSERT_NE(x, nullptr);
    EXPECT_EQ(x->checkState(), Qt::PartiallyChecked);
    s.check("lockX");
    EXPECT_EQ(s.m().supports().at(1), model::kPinned);  // só X mudou
    EXPECT_EQ(s.m().supports().at(3), model::kFixed);
    // Sem nenhuma trava o apoio some, mas o nó continua no painel.
    s.doc().select({}, {}, {}, {1});
    s.check("lockX");
    s.check("lockY");
    EXPECT_EQ(s.m().supports().count(1), 0u);
    EXPECT_TRUE(s.doc().selectedNodes().contains(1));
    EXPECT_NE(s.w.findChild<QCheckBox*>("lockY"), nullptr);
}

TEST(SupportUi, SymbolFollowsRestraints) {
    using viga::ui::supportArea;
    using model::Facing;
    const QPointF node(100, 100);
    // O desenho sai do nó para o lado escolhido.
    EXPECT_GT(supportArea(node, model::kRoller, Facing::Down).top(), node.y());
    EXPECT_LT(supportArea(node, model::kRoller, Facing::Up).bottom(), node.y());
    EXPECT_LT(supportArea(node, {true, false, false}, Facing::Left).right(), node.x());
    EXPECT_GT(supportArea(node, {true, false, false}, Facing::Right).left(), node.x());
    EXPECT_LT(supportArea(node, model::kFixed, Facing::Up).bottom(), node.y());
    EXPECT_EQ(supportArea(node, {false, false, true}, Facing::Left).center(), node);
}

TEST(SupportUi, DeletingSelectedSupportKeepsTheNode) {
    Screen s;
    s.doc().setSupport({3}, model::kPinned);
    s.click(s.at(10) + QPoint(0, 20));
    EXPECT_TRUE(s.doc().selectedSupports().contains(3));
    s.action("actionDelete");
    EXPECT_TRUE(s.m().supports().empty());
    EXPECT_EQ(s.m().nodes().size(), 3u);
}

TEST(SupportUi, HingeToolToggles) {
    Screen s;
    s.action("toolHinge");
    s.click(s.at(4));
    EXPECT_EQ(s.m().hinges().count(2), 1u);
    s.click(s.at(4));
    EXPECT_TRUE(s.m().hinges().empty());
    s.click(s.at(0));  // extremidade: recusada
    EXPECT_TRUE(s.m().hinges().empty());
}

TEST(LoadUi, ToolsCreateLoadsWithSign) {
    Screen s;
    s.action("toolForce");
    s.w.findChild<QLineEdit*>("newLoadValue")->setText("12,5");
    s.click(s.at(2));
    ASSERT_EQ(s.m().loads().size(), 1u);
    EXPECT_DOUBLE_EQ(s.m().loads().at(1).value, -12500);  // para baixo por padrão
    s.action("toolMoment");
    s.click(s.at(7));
    EXPECT_DOUBLE_EQ(s.m().loads().at(2).value, 12500);  // anti-horário por padrão
    s.action("toolDistributed");
    s.w.findChild<QComboBox*>("newLoadSense")->setCurrentIndex(1);  // para cima
    s.click(s.at(1));
    s.click(s.at(8));
    EXPECT_EQ(s.m().loadSpan(3), (std::pair<double, double>{1, 8}));
    EXPECT_GT(s.m().loads().at(3).value, 0);
    s.w.findChild<QLineEdit*>("newLoadValue")->setText("abc");
    s.action("toolForce");
    s.click(s.at(3));
    EXPECT_EQ(s.m().loads().size(), 3u);
}

TEST(LoadUi, SelectEditMoveAndDelete) {
    Screen s;
    s.doc().addLoad(model::LoadType::PointForce, 2, 2, -10000);
    s.doc().addLoad(model::LoadType::PointForce, 7, 7, 20000);
    s.click(s.w.canvas()->loadArea(1).center().toPoint());
    EXPECT_TRUE(s.doc().selectedLoads().contains(1));
    s.type("loadPosition", "3");
    EXPECT_DOUBLE_EQ(s.m().loadSpan(1).first, 3);
    // Em lote: muda o valor e preserva o sentido de cada uma.
    s.doc().select({}, {}, {1, 2});
    s.type("loadMagnitude", "5");
    EXPECT_DOUBLE_EQ(s.m().loads().at(1).value, -5000);
    EXPECT_DOUBLE_EQ(s.m().loads().at(2).value, 5000);
    s.doc().select({}, {}, {2});
    s.choose("loadDirection", 0);  // para baixo
    EXPECT_DOUBLE_EQ(s.m().loads().at(2).value, -5000);
    s.action("actionDelete");
    EXPECT_EQ(s.m().loads().size(), 1u);
}
