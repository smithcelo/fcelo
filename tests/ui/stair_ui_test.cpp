// Escadas e elevadores pela interface: encaixar, alterar, desenhar, memorial e pranchas.
#include "core/materials/Presets.h"
#include "ui/MainWindow.h"
#include "ui/Report.h"
#include "ui/SheetExport.h"
#include "ui/StairDialog.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QPainter>
#include <QTabWidget>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTextEdit>
#include <gtest/gtest.h>

#include <cstdlib>

using namespace viga::ui;
using namespace viga;

namespace {
void shot(QWidget* widget, const char* name) {
    QApplication::processEvents();
    if (const char* folder = std::getenv("VIGA_SHOTS"))
        widget->grab().save(QString("%1/%2.png").arg(folder, name));
}

// Dois pisos: um vão de laje e, ao lado, a caixa de 3 x 5 m da escada.
struct Building {
    MainWindow w{"inexistente"};
    Building() {
        w.confirmDiscard = [] { return true; };
        doc().confirm = [](const QString&) { return true; };
        w.resize(1600, 900);
        w.show();
        EXPECT_TRUE(QTest::qWaitForWindowExposed(&w));
        auto next = doc().model();
        const auto preset = [](const auto& list, const char* piece) {
            for (std::size_t i = 0; i < list.size(); ++i)
                if (list[i].name.find(piece) != std::string::npos) return -static_cast<int>(i) - 1;
            ADD_FAILURE() << piece;
            return 0;
        };
        const int c30 = Document::adoptMaterial(next, preset(model::presetMaterials(), "C30"));
        const int s = Document::adoptSection(next, preset(model::presetSections(), "20x50"));
        const auto node = [&](double x, double y, double z) {
            if (const auto found = next.nodeAtPoint({x, y, z})) return *found;
            int id = 0;
            EXPECT_FALSE(next.addNode3d({x, y, z}, false, &id));
            return id;
        };
        const auto bar = [&](int a, int b) {
            int id = 0;
            EXPECT_FALSE(next.addElement(a, b, &id));
            EXPECT_FALSE(next.assign({id}, c30, s));
        };
        const double xs[] = {0, 4.5, 7.5}, zs[] = {-1.5, 0, 3.06, 6.12};
        for (int k = 0; k < 3; ++k)
            for (double x : xs)
                for (double y : {0.0, 5.0}) {
                    bar(node(x, y, zs[k]), node(x, y, zs[k + 1]));
                    if (!k) EXPECT_FALSE(next.setSupport(node(x, y, zs[0]), model::kFixed3d));
                }
        for (int k = 1; k < 4; ++k) {
            for (double y : {0.0, 5.0})
                for (int i = 0; i < 2; ++i) bar(node(xs[i], y, zs[k]), node(xs[i + 1], y, zs[k]));
            for (double x : xs) bar(node(x, 0, zs[k]), node(x, 5, zs[k]));
        }
        doc().restore(next);
    }
    Document& doc() { return *w.document(); }
};
template <class T> T* in(QWidget& w, const char* name) {
    auto* out = w.findChild<T*>(name);
    EXPECT_TRUE(out) << name;
    return out;
}
void press(QWidget& w, const char* name) { in<QPushButton>(w, name)->click(); }
void chooseBay(QComboBox* box, const QString& piece) {
    for (int i = 0; i < box->count(); ++i)
        if (box->itemText(i).contains(piece)) return box->setCurrentIndex(i);
    ADD_FAILURE() << piece.toStdString();
}
}

TEST(StairsUi, FitsTheStairAndTheWholeProgramFollows) {
    Building b;
    auto& doc = b.doc();
    {
        StairDialog dialog(&doc, &b.w);
        dialog.show();
        chooseBay(in<QComboBox>(dialog, "stairBay"), "X 4,50");
        in<QComboBox>(dialog, "stairShape")->setCurrentIndex(2);
        in<QCheckBox>(dialog, "stairEverywhere")->setChecked(true);
        const auto bars = doc.model().elements().size();
        press(dialog, "stairFit");
        ASSERT_EQ(doc.model().stairs().size(), 2u) << in<QLabel>(dialog, "stairStatus")->text().toStdString();
        // Uma viga de patamar por piso, e os dois pilares divididos em cada um.
        EXPECT_EQ(doc.model().elements().size(), bars + 2 * 3);
        for (const auto& d : doc.stairDesigns()) EXPECT_TRUE(d.ok()) << (d.errors.empty() ? d.failures : d.errors).front();
        EXPECT_EQ(in<QTableWidget>(dialog, "stairTable")->rowCount(), 2);
        EXPECT_EQ(dialog.markedStairs().size(), 2);
        // O vão que ganhou escada sai da lista de vãos livres.
        EXPECT_EQ(in<QComboBox>(dialog, "stairBay")->findText("X 4,50", Qt::MatchStartsWith), -1);
        dialog.resize(1340, 800);
        shot(&dialog, "28_escadas");
        // Mais fina que o mínimo: continua no projeto, mas em vermelho e com o motivo.
        in<QLineEdit>(dialog, "stairThickness")->setText("8");
        press(dialog, "stairApply");
        for (const auto& [id, s] : doc.model().stairs()) EXPECT_NEAR(s.thickness, 0.08, 1e-12);
        EXPECT_NE(doc.model().stairs().at(1).node, doc.model().stairs().at(2).node);
        EXPECT_FALSE(doc.stairDesigns()[0].ok());
        press(dialog, "stairLeast");
        EXPECT_TRUE(doc.stairDesigns()[0].ok());
        // Campo errado não muda nada.
        const auto before = doc.model();
        in<QLineEdit>(dialog, "stairTread")->setText("vinte");
        press(dialog, "stairApply");
        EXPECT_TRUE(doc.model() == before);
        EXPECT_TRUE(in<QLabel>(dialog, "stairStatus")->text().contains("vinte"));

        chooseBay(in<QComboBox>(dialog, "elevatorBay"), "X 0,00–4,50 · Y 0,00–5,00 · cota 6,12");
        in<QLineEdit>(dialog, "elevatorSuspended")->setText("18");
        in<QLineEdit>(dialog, "elevatorCapacity")->setText("6");
        press(dialog, "elevatorCreate");
        ASSERT_EQ(doc.model().elevators().size(), 1u);
        EXPECT_NEAR(doc.elevatorChecks()[0].dead, 36e3, 1e-6);
        in<QTabWidget>(dialog, "stairTabs")->setCurrentIndex(1);
        shot(&dialog, "28_elevador");
        press(dialog, "elevatorDelete");
        EXPECT_TRUE(doc.model().elevators().empty());
    }
    // As lajes automáticas deixam a caixa da escada aberta.
    model::Slab slab;
    slab.material = doc.model().stairs().at(1).material, slab.thickness = 0.12;
    ASSERT_TRUE(doc.createSlabs(slab));
    // Três no vão ao lado e uma no térreo, embaixo da primeira escada.
    EXPECT_EQ(doc.model().slabs().size(), 4u);
    EXPECT_FALSE(doc.createSlabs(slab));

    ASSERT_TRUE(doc.analyze());
    const auto notes = doc.spatialResults()->notes;
    EXPECT_TRUE(std::any_of(notes.begin(), notes.end(), [](const auto& n) { return n.find("Escadas:") == 0; }));
    QTest::qWait(20);
    shot(&b.w, "28_predio");

    // Seleção pelo desenho, painel, ocultar e excluir.
    doc.selectStairs({1});
    auto* live = in<QLineEdit>(b.w, "stairPanelLive");
    live->setText("9");
    QTest::keyClick(live, Qt::Key_Return);
    EXPECT_NEAR(doc.model().stairs().at(1).live, 9000, 1e-9);
    EXPECT_FALSE(doc.solved());
    doc.setKindShown(Document::kStairs, false);
    EXPECT_TRUE(doc.selectedStairs().isEmpty());
    doc.showEverything();
    ASSERT_TRUE(doc.analyze());

    // Memorial, planilha, quantitativo e pranchas.
    const QString html = reportHtml(doc, {}, 600);
    EXPECT_TRUE(html.contains("Escadas e elevadores"));
    EXPECT_TRUE(html.contains("ESC2"));
    EXPECT_TRUE(resultsCsv(doc).contains("ESCADAS"));
    // Com 9 kN/m² a primeira deixa de atender: fica fora do aço.
    EXPECT_FALSE(doc.stairDesigns()[0].ok());
    const auto t = doc.takeoff();
    EXPECT_NEAR(t.stairSteelMass, doc.stairDesigns()[1].steelMass, 1e-9);
    QTemporaryDir folder;
    ASSERT_TRUE(b.w.exportSheets(folder.filePath("escadas.dxf")));
    const auto sheets = sheetsOf(doc);
    const auto stairs = std::find_if(sheets.begin(), sheets.end(), [](const auto& s) { return s.title.find("ESCADAS") != std::string::npos; });
    ASSERT_NE(stairs, sheets.end());
    if (const char* shots = std::getenv("VIGA_SHOTS")) {
        QImage page(static_cast<int>(stairs->width / 5 * 4), static_cast<int>(stairs->height / 5 * 4), QImage::Format_RGB32);
        page.fill(Qt::white);
        QPainter p(&page);
        p.setRenderHint(QPainter::Antialiasing);
        paintSheet(p, *stairs, 4);
        page.save(QString("%1/28_prancha.png").arg(shots));
    }

    // Uma escada a menos, e o desfazer.
    doc.selectStairs({2});
    ASSERT_TRUE(doc.deleteSelection());
    EXPECT_EQ(doc.model().stairs().size(), 1u);
    doc.undoStack()->undo();
    EXPECT_EQ(doc.model().stairs().size(), 2u);
}

TEST(StairsUi, ClickOnTheDrawingSelectsTheStair) {
    Building b;
    auto& doc = b.doc();
    model::Stair s;
    s.shape = model::StairShape::LShape, s.material = doc.model().elements().begin()->second.material;
    // Em L, a caixa precisa ser larga: usa o vão de 4,50 x 5,00.
    std::vector<stairs::Bay> chosen;
    for (const auto& bay : stairs::bays(doc.model()))
        if (bay.rect.x0 < 1 && bay.z0 < 1) chosen.push_back(bay);
    ASSERT_EQ(chosen.size(), 1u);
    ASSERT_EQ(doc.createStairs(s, chosen, 0, true), 1);
    doc.clearSelection();
    auto& view = *b.w.view3d()->canvas();
    b.w.findChild<QAction*>("toolSelect") ? b.w.findChild<QAction*>("toolSelect")->trigger() : void();
    QApplication::processEvents();
    view.grab();
    shot(&b.w, "28_escada_l");
    bool hit = false;
    for (int y = 20; y < view.height() - 20 && !hit; y += 12)
        for (int x = 20; x < view.width() - 20 && !hit; x += 12) {
            QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier, {x, y});
            hit = doc.selectedStairs().contains(1);
        }
    EXPECT_TRUE(hit);
}
