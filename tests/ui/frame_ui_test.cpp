#include "ui/LibraryDialog.h"
#include "ui/MainWindow.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QLineEdit>
#include <QPushButton>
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
        w.resize(1200, 750);
        w.show();
        EXPECT_TRUE(QTest::qWaitForWindowExposed(&w));
    }
    // Pórtico: dois pilares de 3 m engastados e uma viga de 4 m.
    void buildPortal() {
        doc().addNode(0, 0);
        doc().addNode(0, 3);
        doc().addNode(4, 3);
        doc().addNode(4, 0);
        doc().addElement(1, 2);
        doc().addElement(2, 3);
        doc().addElement(4, 3);
        doc().select({}, {1, 2, 3});
        EXPECT_TRUE(doc().assignToSelection(1, 1));
        doc().setSupport({1, 4}, model::kFixed);
        doc().clearSelection();
    }
    Document& doc() { return *w.document(); }
    const model::StructuralModel& m() { return doc().model(); }
    void action(const char* name) { w.findChild<QAction*>(name)->trigger(); }
    QPoint at(double x, double y = 0) { return w.canvas()->camera().toScreen({x, y}).toPoint(); }
    void click(double x, double y = 0) { QTest::mouseClick(w.canvas(), Qt::LeftButton, {}, at(x, y)); }
    void choose(const char* name, model::LoadDirection direction) {
        auto* box = w.findChild<QComboBox*>(name);
        ASSERT_NE(box, nullptr) << name;
        const int index = box->findData(static_cast<int>(direction));
        ASSERT_GE(index, 0);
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

TEST(FrameUi, ClickAboveTheAxisCreatesNodeWithY) {
    Screen s;
    s.action("toolNode");
    s.click(2, 2);
    ASSERT_EQ(s.m().nodes().size(), 1u);
    EXPECT_DOUBLE_EQ(s.m().nodes().at(1).x, 2);
    EXPECT_DOUBLE_EQ(s.m().nodes().at(1).y, 2);
}

TEST(FrameUi, PanelCreatesAndMovesNodeInY) {
    Screen s;
    s.type("newNodeY", "3");  // X vazio: nada é criado
    EXPECT_TRUE(s.m().nodes().empty());
    s.w.findChild<QLineEdit*>("newNodeX")->setText("1,5");
    s.w.findChild<QLineEdit*>("newNodeY")->setText("2");
    s.w.findChild<QPushButton*>("createNode")->click();
    ASSERT_EQ(s.m().nodes().size(), 1u);
    EXPECT_DOUBLE_EQ(s.m().nodes().at(1).y, 2);
    s.doc().select({1}, {});
    s.type("nodeY", "-0,5");
    EXPECT_DOUBLE_EQ(s.m().nodes().at(1).y, -0.5);
}

TEST(FrameUi, ReleaseCheckboxesActOnSelectedElements) {
    Screen s;
    s.buildPortal();
    s.doc().select({}, {2});
    s.check("releaseStartM");
    EXPECT_EQ(s.m().elements().at(2).releaseStart, model::kReleaseMoment);
    s.check("releaseEndN");
    EXPECT_EQ(s.m().elements().at(2).releaseEnd, model::kReleaseAxial);
    s.doc().select({}, {1, 2});
    auto* mixed = s.w.findChild<QCheckBox*>("releaseStartM");
    ASSERT_NE(mixed, nullptr);
    EXPECT_EQ(mixed->checkState(), Qt::PartiallyChecked);
    s.check("releaseStartM");  // marca todas
    EXPECT_EQ(s.m().elements().at(1).releaseStart, model::kReleaseMoment);
    EXPECT_EQ(s.m().elements().at(2).releaseStart, model::kReleaseMoment);
}

TEST(FrameUi, DistributedToolCreatesTriangularLoad) {
    Screen s;
    s.buildPortal();
    s.action("toolDistributed");
    s.w.findChild<QLineEdit*>("newLoadValue")->setText("0");
    EXPECT_FALSE(s.w.canvas()->loadValue);  // zero nas duas pontas não vale
    s.w.findChild<QLineEdit*>("newLoadEnd")->setText("12");
    s.click(0, 3);
    s.click(4, 3);
    ASSERT_EQ(s.m().loads().size(), 1u);
    const auto& load = s.m().loads().begin()->second;
    EXPECT_DOUBLE_EQ(load.value, 0);
    EXPECT_DOUBLE_EQ(load.endValue(), -12000);
    EXPECT_EQ(load.direction, model::LoadDirection::Y);
}

TEST(FrameUi, ForceToolAndPanelChooseDirection) {
    Screen s;
    s.buildPortal();
    s.action("toolForce");
    s.choose("newLoadAxis", model::LoadDirection::X);
    s.click(0, 3);
    ASSERT_EQ(s.m().loads().size(), 1u);
    const int id = s.m().loads().begin()->first;
    EXPECT_EQ(s.m().loads().at(id).direction, model::LoadDirection::X);
    EXPECT_DOUBLE_EQ(s.m().loads().at(id).value, 10000);  // para a direita
    s.action("toolSelect");
    s.doc().select({}, {}, {id});
    s.type("loadOffset", "0,2");
    EXPECT_DOUBLE_EQ(s.m().loads().at(id).offset, 0.2);
    s.choose("loadAxis", model::LoadDirection::Y);
    EXPECT_EQ(s.m().loads().at(id).direction, model::LoadDirection::Y);
}

TEST(FrameUi, NewViewsDrawThePortal) {
    Screen s;
    s.buildPortal();
    model::Load side{0, model::LoadType::PointForce, 20000};
    side.direction = model::LoadDirection::X;
    ASSERT_TRUE(s.doc().addLoad(side, {0, 3}, {0, 3}));
    const std::pair<const char*, Plot> views[] = {{"plotShear", Plot::Shear},
                                                  {"plotMoment", Plot::Moment},
                                                  {"plotAxial", Plot::Axial},
                                                  {"plotDeformed", Plot::Deformed},
                                                  {"plotRotation", Plot::Rotation}};
    for (const auto& [name, plot] : views) {
        s.action(name);
        ASSERT_EQ(s.w.canvas()->plot(), plot) << name;
        const auto d = s.w.canvas()->diagram();
        EXPECT_FALSE(d.labels.isEmpty()) << name;
        EXPECT_FALSE(d.title.isEmpty()) << name;
    }
}

TEST(FrameUi, PresetMaterialIsAddedAsCopy) {
    Screen s;
    LibraryDialog d(&s.doc(), LibraryDialog::Kind::Materials);
    auto* presets = d.findChild<QComboBox*>("presetMaterial");
    ASSERT_NE(presets, nullptr);
    const int c25 = presets->findText("Concreto C25", Qt::MatchStartsWith);
    ASSERT_GE(c25, 0);
    presets->setCurrentIndex(c25);
    const auto before = s.m().materials().size();
    d.findChild<QPushButton*>("addPreset")->click();
    ASSERT_EQ(s.m().materials().size(), before + 1);
    // NBR 6118: C25 com granito, Ecs ≈ 24 GPa.
    EXPECT_NEAR(s.m().materials().rbegin()->second.e, 24.15e9, 0.01e9);
}
