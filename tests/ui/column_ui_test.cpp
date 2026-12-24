// Detalhamento de pilares na tela: abrir com D, ver o lance, salvar, resumo nos
// resultados e no quantitativo.
#include "ui/ColumnDialog.h"
#include "ui/ColumnViews.h"
#include "ui/MainWindow.h"
#include "ui/Report.h"
#include "ui/SheetExport.h"

#include <QAction>
#include <QComboBox>
#include <QMessageBox>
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
    // Pórtico de um vão e dois pavimentos; com depth, um pórtico espacial (há
    // também vigas na profundidade).
    void frame(bool depth = false) {
        const int column = section(0.2, 0.4), beam = section(0.15, 0.5);
        for (double x : {0.0, 5.0})
            for (double z : {0.0, 3.0}) bar({x, 0, z}, {x, 0, z + 3}, column);
        for (double z : {3.0, 6.0}) bar({0, 0, z}, {5, 0, z}, beam);
        std::vector<int> base;
        for (const auto& [id, n] : doc().model().nodes())
            if (std::abs(n.y) < 1e-9) base.push_back(id);
        EXPECT_TRUE(doc().setSupport(QSet<int>(base.begin(), base.end()), model::kFixed3d));
        model::Load load{0, model::LoadType::Distributed, -20e3};
        EXPECT_TRUE(doc().addLoadOnBars(load, {5, 6}));
        if (depth)
            for (double x : {0.0, 5.0}) {
                for (double z : {0.0, 3.0}) bar({x, 4, z}, {x, 4, z + 3}, column);
                for (double z : {3.0, 6.0}) bar({x, 0, z}, {x, 4, z}, beam);
            }
        if (depth) {
            std::vector<int> back;
            for (const auto& [id, n] : doc().model().nodes())
                if (std::abs(n.y) < 1e-9 && n.depth > 1) back.push_back(id);
            EXPECT_TRUE(doc().setSupport(QSet<int>(back.begin(), back.end()), model::kFixed3d));
        }
    }
    // A barra vertical em x que começa na cota z.
    int column(double x, double z) {
        for (const auto& [id, e] : doc().model().elements()) {
            const auto a = doc().model().point3d(e.start);
            if (doc().model().vertical(id) && std::abs(a.x - x) < 1e-9 && std::abs(a.z - z) < 1e-9) return id;
        }
        return 0;
    }
    ColumnDialog* open() {
        w.findChild<QAction*>("actionDetail")->trigger();
        return w.findChild<ColumnDialog*>("columnDialog");
    }
};
}

TEST(ColumnUi, OneBarOpensTheWholeColumnAndSavingKeepsTheResults) {
    Screen s;
    s.frame(true);
    ASSERT_TRUE(s.doc().model().spatial());
    ASSERT_TRUE(s.doc().analyze());
    const int lower = s.column(0, 0), upper = s.column(0, 3);
    ASSERT_TRUE(lower && upper);
    s.doc().select({}, {lower});
    auto* button = s.w.findChild<QPushButton*>("elementDetailButton");
    ASSERT_NE(button, nullptr);
    EXPECT_TRUE(button->text().contains("pilar"));
    auto* dialog = s.open();
    ASSERT_NE(dialog, nullptr);
    EXPECT_EQ(dialog->draft().elements.size(), 2u);
    ASSERT_EQ(dialog->design().lances.size(), 2u);
    EXPECT_TRUE(dialog->design().errors.empty());
    auto* lances = dialog->findChild<QTableWidget*>("columnLances");
    ASSERT_EQ(lances->rowCount(), 2);
    EXPECT_GT(dialog->findChild<ColumnSectionDrawing*>("columnSection")->barsShown(), 3);
    EXPECT_GE(dialog->findChild<InteractionDrawing*>("columnInteraction")->demandPoints(), 1);
    EXPECT_TRUE(dialog->findChild<QTextEdit*>("columnReport")->toPlainText().contains("2ª ordem"));
    shot(dialog, "pilar");
    dialog->findChild<QPushButton*>("columnSave")->click();
    ASSERT_EQ(s.doc().model().details().size(), 1u);
    EXPECT_TRUE(s.doc().model().details().begin()->second.column);
    EXPECT_TRUE(s.doc().solved()) << "salvar não pode apagar o cálculo em 3D";
    ASSERT_EQ(s.doc().columnDesigns().size(), 1u);
    EXPECT_TRUE(s.doc().designs().empty());
    EXPECT_TRUE(s.w.findChild<QTextEdit*>("results")->toPlainText().contains("Detalhamento dos pilares"));
    EXPECT_TRUE(s.w.findChild<QTextEdit*>("takeoff")->toPlainText().contains("Total de aço"));
    shot(&s.w, "pilar_resumo");
}

TEST(ColumnUi, SavingABeamDetailIn3dKeepsTheResults) {
    Screen s;
    s.frame(true);
    ASSERT_TRUE(s.doc().analyze());
    ASSERT_TRUE(s.doc().spatialResults());
    viga::concrete::BeamDetail detail{0, {5}, {}};
    ASSERT_TRUE(s.doc().setDetail(detail));
    EXPECT_TRUE(s.doc().solved());
    EXPECT_EQ(s.doc().designs().size(), 1u);
    ASSERT_TRUE(s.doc().removeDetail(1));
    EXPECT_TRUE(s.doc().solved());
}

TEST(ColumnUi, ForcingABarSizeChangesTheDesign) {
    Screen s;
    s.frame();
    s.doc().select({}, {s.column(5, 0)});
    auto* dialog = s.open();
    ASSERT_NE(dialog, nullptr);
    auto* phi = dialog->findChild<QComboBox*>("columnPhi");
    phi->setCurrentIndex(phi->findText("12,5 mm", Qt::MatchContains) >= 0 ? phi->findText("12,5 mm", Qt::MatchContains) : 2);
    EXPECT_NEAR(dialog->design().lances.front().phi, 0.0125, 1e-9);
    auto* faces = dialog->findChild<QComboBox*>("columnBarsH");
    faces->setCurrentIndex(faces->findText("4"));
    EXPECT_EQ(dialog->design().lances.front().barsH, 4);
}

TEST(ColumnUi, ColumnsAndBeamsTogetherAreRefused) {
    Screen s;
    s.frame();
    s.doc().select({}, {s.column(0, 0), 5});
    EXPECT_EQ(s.open(), nullptr);
    auto* box = s.w.findChild<QMessageBox*>("detailRefused");
    ASSERT_NE(box, nullptr);
    EXPECT_TRUE(box->text().contains("só vigas ou só pilares"));
    box->close();
}

TEST(ColumnUi, PlaneFrameColumnAlsoDetails) {
    Screen s;
    const int column = s.section(0.2, 0.3);
    s.doc().addNode(0, 0);
    s.doc().addNode(0, 3);
    s.doc().addElement(1, 2);
    s.doc().select({}, {1});
    EXPECT_TRUE(s.doc().assignToSelection(2, column));
    s.doc().setSupport({1}, model::kFixed3d);
    s.doc().addLoad(model::LoadType::Distributed, 0, 3, -50e3);
    s.doc().select({}, {1});
    auto* dialog = s.open();
    ASSERT_NE(dialog, nullptr);
    ASSERT_EQ(dialog->design().lances.size(), 1u);
    shot(dialog, "pilar2d");
}

TEST(ColumnUi, CircularAngleAndWallAreDrawnListedAndFollowTheSection) {
    struct Kind {
        const char *shape, *name;
        std::vector<double> dimensions;
        const char *text, *stirrup;
    };
    for (const Kind& kind : {Kind{"circle", "circular", {0.40}, "D 40", "Ø 34"}, Kind{"l", "em L", {0.50, 0.60, 0.20}, "L 60 × 50 × 20", "44"},
                             Kind{"rectangle", "parede", {0.20, 1.50}, "20 × 150", "144"}}) {
        Screen s;
        ASSERT_TRUE(s.doc().putSection({0, kind.name, 0, 0, "cm2", "cm4", kind.shape, kind.dimensions, "cm"}));
        s.bar({0, 0, 0}, {0, 0, 3}, s.doc().model().sections().rbegin()->first);
        ASSERT_TRUE(s.doc().setSupport({1}, model::kFixed3d));
        model::Load load{0, model::LoadType::PointForce, -300e3};
        auto next = s.doc().model();
        load.direction = model::LoadDirection::Y;
        ASSERT_FALSE(next.addLoadOnNode(load, 2));
        load.value = 15e3, load.direction = model::LoadDirection::X;
        ASSERT_FALSE(next.addLoadOnNode(load, 2));
        load.value = 8e3, load.direction = model::LoadDirection::Depth;
        ASSERT_FALSE(next.addLoadOnNode(load, 2));
        s.doc().restore(next);
        ASSERT_TRUE(s.doc().analyze());
        s.doc().select({}, {1});
        auto* dialog = s.open();
        ASSERT_NE(dialog, nullptr) << kind.name;
        ASSERT_TRUE(dialog->design().ok()) << kind.name << (dialog->design().failures.empty() ? "" : dialog->design().failures.front());
        const auto& lance = dialog->design().lances.front();
        EXPECT_EQ(dialog->findChild<ColumnSectionDrawing*>("columnSection")->barsShown(), lance.bars());
        EXPECT_GE(dialog->findChild<InteractionDrawing*>("columnInteraction")->demandPoints(), 1);
        EXPECT_TRUE(dialog->findChild<QTextEdit*>("columnReport")->toPlainText().contains(QString::fromUtf8(kind.text))) << kind.name;
        // As opções de barras seguem a seção.
        auto *facesB = dialog->findChild<QComboBox*>("columnBarsB"), *facesH = dialog->findChild<QComboBox*>("columnBarsH");
        const bool round = std::string(kind.shape) == "circle";
        EXPECT_EQ(facesH->isVisible(), !round);
        EXPECT_EQ(facesB->itemText(1), round ? "6" : std::string(kind.shape) == "l" ? "3" : "2");
        EXPECT_EQ(facesH->findText("40") >= 0, lance.wall);
        shot(dialog, round ? "pilar_circular" : lance.wall ? "pilar_parede" : "pilar_L");
        dialog->findChild<QPushButton*>("columnSave")->click();
        ASSERT_EQ(s.doc().model().details().size(), 1u);
        EXPECT_TRUE(reportHtml(s.doc(), {}, 700).contains(QString::fromUtf8(kind.text)));
        const auto sheets = sheetsOf(s.doc());
        bool drawn = false;
        for (const auto& sheet : sheets)
            for (const auto& text : sheet.drawing.texts) drawn = drawn || text.text == kind.stirrup;
        EXPECT_TRUE(drawn) << kind.name;
    }
}
