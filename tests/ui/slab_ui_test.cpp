// Lajes na tela: criar nos vãos, ver o cálculo, alterar, excluir, desfazer,
// copiar o pavimento e conferir resultados e quantitativo.
#include "ui/MainWindow.h"
#include "ui/Changes.h"
#include "ui/Report.h"
#include "ui/SheetExport.h"
#include "ui/SlabDialog.h"

#include <QAction>
#include <QComboBox>
#include <QLineEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QTest>
#include <QTextEdit>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <set>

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

// Laje lisa de ponta a ponta: criar na janela, calcular o prédio, detalhar os pilares e tirar as pranchas.
TEST(FlatSlabUi, IsCreatedOverTheColumnsAndReachesEveryOutput) {
    Screen s;
    const int column = s.section(0.35, 0.35);
    std::set<int> base;
    for (int k = 0; k < 2; ++k)
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 3; ++j) s.bar({5.5 * i, 5.0 * j, 3.0 * k}, {5.5 * i, 5.0 * j, 3.0 * (k + 1)}, column);
    QSet<int> feet;
    for (const auto& [id, n] : s.doc().model().nodes())
        if (std::abs(s.doc().model().point3d(id).z) < 1e-9) feet.insert(id);
    ASSERT_EQ(feet.size(), 12);
    ASSERT_TRUE(s.doc().setSupport(feet, model::kFixed3d));
    auto* dialog = s.open();
    // Fina demais: diz o mínimo e não cria.
    dialog->findChild<QLineEdit*>("slabThickness")->setText("12");
    click(dialog, "slabFlat");
    EXPECT_TRUE(s.doc().model().slabs().empty());
    dialog->findChild<QLineEdit*>("slabThickness")->setText("18");
    dialog->findChild<QLineEdit*>("slabLive")->setText("3");
    click(dialog, "slabFlat");
    ASSERT_EQ(s.doc().model().slabs().size(), 2u);
    // Até a face de fora dos pilares.
    const auto& m = s.doc().model();
    const auto region = viga::slabs::region(m, m.slabs().begin()->second);
    ASSERT_TRUE(region.has_value());
    EXPECT_NEAR(region->box().lx(), 16.5 + 0.35, 1e-6);
    EXPECT_NEAR(region->box().ly(), 10 + 0.35, 1e-6);
    // De novo não faz nada: os pisos já têm laje.
    click(dialog, "slabFlat");
    EXPECT_EQ(s.doc().model().slabs().size(), 2u);
    ASSERT_TRUE(s.doc().analyze());
    // Todo o peso chega aos apoios.
    double up = 0, load = 0;
    for (const auto& [node, range] : s.doc().columnFeet()) up += range[0];
    for (const auto& d : s.doc().slabDesigns()) {
        for (const auto& why : d.failures) ADD_FAILURE() << why;
        EXPECT_EQ(d.columns.size(), 12u);
        load += d.reaction;
    }
    EXPECT_GT(up, load);  // mais o peso dos pilares
    EXPECT_LT(up, load * 1.15);
    dialog->select(1);
    EXPECT_TRUE(s.text("slabReport").contains(QString::fromUtf8("Punção")));
    EXPECT_TRUE(s.text("slabReport").contains(QString::fromUtf8("colapso progressivo")));
    shot(dialog, "laje_lisa");
    dialog->close();
    // Sem vigas, é a laje que separa os pavimentos do pilar.
    viga::concrete::BeamDetail detail;
    detail.column = true;
    for (const auto& [id, e] : m.elements())
        if (std::abs(m.point3d(e.start).x) < 1e-9 && std::abs(m.point3d(e.start).y) < 1e-9) detail.elements.push_back(id);
    ASSERT_EQ(detail.elements.size(), 2u);
    const auto design = s.doc().columnFor(detail);
    ASSERT_TRUE(design.errors.empty()) << design.errors.front();
    ASSERT_EQ(design.lances.size(), 2u);
    for (const auto& l : design.lances) {
        EXPECT_NEAR(l.le, 3, 1e-9);
        EXPECT_FALSE(l.cantilever);
    }
    EXPECT_TRUE(design.ok()) << design.failures.front();
    // Num projeto gravado antes da 0.38.0, isso aparece na lista do que mudou.
    ASSERT_TRUE(s.doc().setDetail(detail));
    ASSERT_TRUE(s.doc().analyze());
    const auto changes = changesOf(s.doc(), 37);
    ASSERT_EQ(changes.size(), 1u);
    EXPECT_TRUE(changes.front().what.contains("Preso pela laje em 2 piso(s)"));
    EXPECT_TRUE(changesOf(s.doc(), 38).empty());
    s.doc().undoStack()->undo();
    ASSERT_TRUE(s.doc().analyze());
    // Pranchas, lista de aço, planilha e memorial.
    std::set<std::string> texts;
    for (const auto& sheet : sheetsOf(s.doc())) {
        const auto box = sheet.drawing.bounds();
        EXPECT_GE(box.x0, -1e-6);
        EXPECT_LE(box.x1, sheet.width + 1e-6);
        for (const auto& t : sheet.drawing.texts) texts.insert(t.text);
    }
    const auto has = [&](const char* piece) { return std::any_of(texts.begin(), texts.end(), [&](const auto& t) { return t.find(piece) != std::string::npos; }); };
    EXPECT_TRUE(has("Punção: P") && has("contorno C'") && has("passando entre as barras do pilar"));
    const auto takeoff = s.doc().takeoff();
    double listed = 0, designed = 0;
    int studs = 0;
    for (const auto& p : takeoff.pieces)
        if (p.owner == viga::concrete::Owner::Slab) listed += p.mass() - p.lapMass();
    for (const auto& d : s.doc().slabDesigns()) {
        designed += d.steelMass;
        for (const auto& c : d.columns) studs += c.result.studs.count();
    }
    EXPECT_NEAR(listed, designed, 1e-6 * designed);
    double counted = 0;
    for (const auto& supply : takeoff.supplies)
        if (supply.name.starts_with("Conector de punção")) counted += supply.quantity;
    EXPECT_NEAR(counted, studs, 1e-9);
    EXPECT_TRUE(resultsCsv(s.doc()).contains("PUNÇÃO NAS LAJES"));
    EXPECT_TRUE(reportHtml(s.doc(), {}, 700).contains(QString::fromUtf8("Punção")));
    // Um Ctrl+Z tira as duas lajes.
    s.doc().undoStack()->undo();
    EXPECT_TRUE(s.doc().model().slabs().empty());
}
