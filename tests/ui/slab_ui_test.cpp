// Lajes na tela: criar nos vãos, ver o cálculo, alterar, excluir, desfazer,
// copiar o pavimento e conferir resultados e quantitativo.
#include "ui/MainWindow.h"
#include "ui/SlabDialog.h"

#include <QAction>
#include <QComboBox>
#include <QLineEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QTest>
#include <QTextEdit>
#include <gtest/gtest.h>

#include <cstdlib>

using namespace viga::ui;

namespace model = viga::model;

namespace {
void shot(QWidget* widget, const char* name) {
    if (const char* folder = std::getenv("VIGA_SHOTS"))
        widget->grab().save(QString("%1/%2.png").arg(folder, name));
}

struct Screen {
    MainWindow w{"inexistente"};
    Screen() {
        w.confirmDiscard = [] { return true; };
        doc().confirm = [](const QString&) { return true; };
        w.resize(1400, 850);
        w.show();
        EXPECT_TRUE(QTest::qWaitForWindowExposed(&w));
    }
    Document& doc() { return *w.document(); }
    int section(double b, double h) {
        const std::string name = "S " + std::to_string(int(b * 100)) + "x" + std::to_string(int(h * 100));
        EXPECT_TRUE(doc().putSection({0, name, 0, 0, "cm2", "cm4", "rectangle", {b, h}, "cm"}));
        return doc().model().sections().rbegin()->first;
    }
    void bar(model::Point3 a, model::Point3 b, int section) {
        EXPECT_TRUE(doc().addBar(a, b));
        const int id = doc().model().elements().rbegin()->first;
        doc().select({}, {id});
        EXPECT_TRUE(doc().assignToSelection(2, section));
        doc().clearSelection();
    }
    // Um pavimento com `bays` vãos de 4 x 3 m em x, pilares de 3 m engastados.
    void frame(int bays = 2) {
        const int column = section(0.2, 0.4), beam = section(0.15, 0.4);
        for (int i = 0; i <= bays; ++i)
            for (double y : {0.0, 3.0}) bar({4.0 * i, y, 0}, {4.0 * i, y, 3}, column);
        for (double y : {0.0, 3.0})
            for (int i = 0; i < bays; ++i) bar({4.0 * i, y, 3}, {4.0 * (i + 1), y, 3}, beam);
        for (int i = 0; i <= bays; ++i) bar({4.0 * i, 0, 3}, {4.0 * i, 3, 3}, beam);
        std::vector<int> base;
        for (const auto& [id, n] : doc().model().nodes())
            if (std::abs(n.y) < 1e-9) base.push_back(id);
        EXPECT_TRUE(doc().setSupport(QSet<int>(base.begin(), base.end()), model::kFixed3d));
    }
    SlabDialog* open() {
        w.findChild<QAction*>("actionSlabs")->trigger();
        return w.findChild<SlabDialog*>("slabDialog");
    }
    QString text(const char* name) { return w.findChild<QTextEdit*>(name)->toPlainText(); }
};

void click(QWidget* dialog, const char* name) { dialog->findChild<QPushButton*>(name)->click(); }
}

TEST(SlabUi, CreatesSlabsInTheBaysAndShowsTheirDesign) {
    Screen s;
    s.frame();
    auto* dialog = s.open();
    ASSERT_NE(dialog, nullptr);
    auto* table = dialog->findChild<QTableWidget*>("slabTable");
    EXPECT_EQ(table->rowCount(), 0);
    click(dialog, "slabCreate");
    ASSERT_EQ(s.doc().model().slabs().size(), 2u);
    ASSERT_EQ(table->rowCount(), 2);
    const auto report = dialog->findChild<QTextEdit*>("slabReport")->toPlainText();
    EXPECT_TRUE(report.contains("Armadura"));
    EXPECT_TRUE(report.contains("Flecha"));
    EXPECT_TRUE(report.contains("contínuo"));
    auto* plan = dialog->findChild<SlabPlanDrawing*>("slabPlan");
    EXPECT_EQ(plan->shown().size(), 2);
    dialog->resize(1240, 760);
    shot(dialog, "lajes");
    for (int q = 1; q <= 4; ++q) {
        dialog->findChild<QComboBox*>("slabQuantity")->setCurrentIndex(q);
        plan->grab();
        if (q == 1) shot(dialog, "lajes_flecha");
        if (q == 2) shot(dialog, "lajes_mx");
    }

    // Alterar a espessura de uma só; desfazer volta.
    dialog->select(2);
    dialog->findChild<QLineEdit*>("slabThickness")->setText("12");
    click(dialog, "slabApply");
    EXPECT_NEAR(s.doc().model().slabs().at(2).thickness, 0.12, 1e-12);
    EXPECT_NEAR(s.doc().model().slabs().at(1).thickness, 0.10, 1e-12);
    s.doc().undoStack()->undo();
    EXPECT_NEAR(s.doc().model().slabs().at(2).thickness, 0.10, 1e-12);

    dialog->select(1);
    click(dialog, "slabDelete");
    EXPECT_EQ(s.doc().model().slabs().size(), 1u);
    EXPECT_EQ(table->rowCount(), 1);
    dialog->reject();
}

TEST(SlabUi, LoadsReachTheBeamsAndTheTotalsShowUp) {
    Screen s;
    s.frame();
    ASSERT_TRUE(s.doc().createSlabs({0, {}, 2}));
    ASSERT_TRUE(s.doc().analyze());
    ASSERT_TRUE(s.doc().spatialResults());
    EXPECT_TRUE(s.text("results").contains("Lajes"));
    EXPECT_TRUE(s.text("results").contains("charneiras"));
    const QString takeoff = s.text("takeoff");
    EXPECT_TRUE(takeoff.contains("laje(s)"));
    EXPECT_TRUE(takeoff.contains("Lajes:"));
    s.w.findChild<QAction*>("actionView3d")->setChecked(true);
    shot(&s.w, "lajes_3d");
}

TEST(SlabUi, CopyingAFloorTakesTheSlabsAlong) {
    Screen s;
    s.frame(1);
    ASSERT_TRUE(s.doc().createSlabs({0, {}, 2}));
    s.doc().selectElements();
    ASSERT_TRUE(s.doc().copySelection());
    ASSERT_TRUE(s.doc().startPaste());
    s.doc().editPaste([](Pasting& p) {
        p.axis = Pasting::Axis::Z;
        p.distance = 3.0;
        p.copies = 2;
    });
    ASSERT_TRUE(s.doc().confirmPaste());
    ASSERT_EQ(s.doc().model().slabs().size(), 3u);
    ASSERT_TRUE(s.doc().analyze());
    const auto& floors = s.doc().slabDesigns();
    ASSERT_EQ(floors.size(), 3u);
    for (const auto& f : floors) EXPECT_TRUE(f.errors.empty());
}
