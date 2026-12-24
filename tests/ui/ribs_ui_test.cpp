// Lajes treliçadas e nervuradas na tela: janela, painel, desenho 3D, memorial e pranchas.
#include "ui/MainWindow.h"
#include "ui/PurchaseDialog.h"
#include "ui/ResultsText.h"
#include "ui/SheetExport.h"
#include "ui/SlabDialog.h"
#include "ui/View3D.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>
#include <gtest/gtest.h>

#include <cstdlib>

using namespace viga::ui;
namespace model = viga::model;

namespace {
void shot(QWidget* widget, const char* name) {
    QApplication::processEvents();
    if (const char* folder = std::getenv("VIGA_SHOTS")) widget->grab().save(QString("%1/%2.png").arg(folder, name));
}

struct Screen {
    MainWindow w{"inexistente"};
    Screen() {
        w.confirmDiscard = [] { return true; };
        doc().confirm = [](const QString&) { return true; };
        w.resize(1400, 850);
        w.show();
        EXPECT_TRUE(QTest::qWaitForWindowExposed(&w));
        // Dois vãos de 5 × 6 m.
        model::StructuralModel m;
        int beam = 0, column = 0;
        EXPECT_FALSE(m.putMaterial({0, "C25", 25e9, "GPa", 2.6e6, 25e6, 25e3, 0.2}));
        EXPECT_FALSE(m.putSection({0, "V", 0, 0, "cm2", "cm4", "rectangle", {0.2, 0.5}, "cm"}, &beam));
        EXPECT_FALSE(m.putSection({0, "P", 0, 0, "cm2", "cm4", "rectangle", {0.2, 0.4}, "cm"}, &column));
        const auto node = [&](double x, double y, double z) {
            if (const auto found = m.nodeAtPoint({x, y, z})) return *found;
            int id = 0;
            EXPECT_FALSE(m.addNode3d({x, y, z}, false, &id));
            return id;
        };
        const auto bar = [&](int a, int b, int section) {
            int id = 0;
            EXPECT_FALSE(m.addElement(a, b, &id));
            EXPECT_FALSE(m.assign({id}, 1, section));
        };
        for (double x : {0.0, 5.0, 10.0}) {
            for (double y : {0.0, 6.0}) {
                bar(node(x, y, 0), node(x, y, 3), column);
                EXPECT_FALSE(m.setSupport(node(x, y, 0), model::kFixed3d));
            }
            bar(node(x, 0, 3), node(x, 6, 3), beam);
        }
        for (double y : {0.0, 6.0})
            for (double x : {0.0, 5.0}) bar(node(x, y, 3), node(x + 5, y, 3), beam);
        doc().restore(m);
        QApplication::processEvents();
    }
    Document& doc() { return *w.document(); }
};

template <class T>
T* find(QWidget& parent, const char* name) {
    auto* out = parent.findChild<T*>(name);
    EXPECT_NE(out, nullptr) << name;
    return out;
}
void choose(QComboBox* box, int index) {
    box->setCurrentIndex(index);
    emit box->activated(index);
}
}

TEST(RibsUi, JoistsFromTheDialogToTheSheets) {
    Screen s;
    SlabDialog dialog(&s.doc());
    dialog.show();
    EXPECT_FALSE(find<QLineEdit>(dialog, "slabTopping")->isVisible());
    choose(find<QComboBox>(dialog, "slabKind"), 1);
    EXPECT_TRUE(find<QLineEdit>(dialog, "slabTopping")->isVisible());
    EXPECT_TRUE(find<QComboBox>(dialog, "slabTruss")->isVisible());
    EXPECT_EQ(find<QLineEdit>(dialog, "slabThickness")->text(), "16");  // medidas usuais
    choose(find<QComboBox>(dialog, "slabPreset"), 3);                    // H20
    EXPECT_EQ(find<QLineEdit>(dialog, "slabThickness")->text(), "20");
    find<QLineEdit>(dialog, "slabCamber")->setText("1,4");
    find<QPushButton>(dialog, "slabCreate")->click();
    ASSERT_EQ(s.doc().model().slabs().size(), 2u);
    const auto& slab = s.doc().model().slabs().begin()->second;
    EXPECT_EQ(slab.kind, model::SlabKind::Joist);
    EXPECT_DOUBLE_EQ(slab.ribs.spacing, 0.5);
    EXPECT_DOUBLE_EQ(slab.ribs.camber, 0.014);
    dialog.select(1);
    shot(&dialog, "janela_trelicada");
    for (const auto& d : s.doc().slabDesigns()) EXPECT_TRUE(d.ok()) << d.failures.front();
    EXPECT_TRUE(find<QTableWidget>(dialog, "slabTable")->item(0, 3)->text().contains("treliçada"));
    ASSERT_TRUE(s.doc().analyze());
    const QString report = slabReportHtml(s.doc().model(), s.doc().slabDesigns().front());
    for (const char* text : {"TR 16745", "por nervura", "Tela da capa", "Cortante em cada nervura", "contraflecha", "enchimento de EPS"}) EXPECT_TRUE(report.contains(text)) << text;
    s.doc().selectSlabs({1});
    QApplication::processEvents();
    EXPECT_TRUE(find<QLabel>(s.w, "slabPanelKind")->text().contains("treliçada"));
    s.w.view3d()->canvas()->setSolids(31);
    s.w.view3d()->canvas()->fit();
    shot(&s.w, "trelicada_3d");
    // Quantitativo com preço próprio.
    const auto t = s.doc().takeoff();
    ASSERT_EQ(t.supplies.size(), 2u);
    EXPECT_TRUE(takeoffHtml(s.doc().model(), t, s.doc().purchase(), s.doc().cutting(t), true).contains("Treliça TR 16745"));
    PurchaseDialog prices(&s.doc());
    auto* table = find<QTableWidget>(prices, "purchaseMaterials");
    int found = 0;
    for (int r = 0; r < table->rowCount(); ++r) found += table->item(r, 0)->text() == "Treliça TR 16745 — por m";
    EXPECT_EQ(found, 1);
    QTemporaryDir folder;
    int sheets = 0;
    EXPECT_TRUE(writeSheets(s.doc(), folder.filePath("p.dxf"), &sheets).isEmpty());
    QFile file(folder.filePath("p.dxf"));
    ASSERT_TRUE(file.open(QIODevice::ReadOnly));
    const QString dxf = QString::fromUtf8(file.readAll());
    EXPECT_TRUE(dxf.contains("TR 16745"));
    EXPECT_TRUE(dxf.contains("tela da capa"));
}

TEST(RibsUi, RibbedInTwoDirectionsAndBackToSolid) {
    Screen s;
    SlabDialog dialog(&s.doc());
    dialog.show();
    choose(find<QComboBox>(dialog, "slabKind"), 2);
    EXPECT_FALSE(find<QComboBox>(dialog, "slabTruss")->isVisible());
    EXPECT_EQ(find<QComboBox>(dialog, "slabWay")->currentData().toInt(), 3);
    EXPECT_TRUE(find<QCheckBox>(dialog, "slabContinuous")->isChecked());
    find<QPushButton>(dialog, "slabCreate")->click();
    ASSERT_EQ(s.doc().model().slabs().size(), 2u);
    dialog.select(1);
    const auto d = s.doc().slabDesigns().front();
    ASSERT_TRUE(d.errors.empty());
    EXPECT_FALSE(d.ribs.ways.one());
    EXPECT_DOUBLE_EQ(d.ribs.trussLength, 0);
    shot(&dialog, "janela_nervurada");
    s.w.view3d()->canvas()->setSolids(31);
    shot(&s.w, "nervurada_3d");
    // Escolher outra laje e voltar não perde nada; trocar para maciça limpa as nervuras.
    dialog.select(2), dialog.select(1);
    EXPECT_EQ(find<QComboBox>(dialog, "slabWay")->currentData().toInt(), 3);
    choose(find<QComboBox>(dialog, "slabKind"), 0);
    find<QLineEdit>(dialog, "slabThickness")->setText("12");
    find<QPushButton>(dialog, "slabApply")->click();
    EXPECT_FALSE(s.doc().model().slabs().at(1).ribbed());
    EXPECT_EQ(s.doc().model().slabs().at(1).ribs, model::Ribs{});
    EXPECT_TRUE(s.doc().model().slabs().at(2).ribbed());
    for (const auto& x : s.doc().slabDesigns()) EXPECT_TRUE(x.errors.empty());
}

TEST(RibsUi, EdgeSteelStartsOnInNewProjectsAndOffInOldOnes) {
    Screen s;
    EXPECT_TRUE(s.doc().analysisOptions().slabEdgeSteel);
    ASSERT_TRUE(s.doc().createSlabs({0, {}, 1}));
    const double with = s.doc().slabDesigns().front().steelMass;
    SlabDialog dialog(&s.doc());
    auto* box = find<QCheckBox>(dialog, "slabEdges");
    EXPECT_TRUE(box->isChecked());
    box->setChecked(false);
    EXPECT_FALSE(s.doc().analysisOptions().slabEdgeSteel);
    EXPECT_LT(s.doc().slabDesigns().front().steelMass, with);
    ASSERT_TRUE(s.doc().open(VIGA_TESTS_DIR "/integration/exemplo_predio.viga"));
    EXPECT_FALSE(s.doc().analysisOptions().slabEdgeSteel);
}
