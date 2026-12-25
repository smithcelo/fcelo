// Sapata corrida e radier na janela: criar, ver os mapas e a armadura, memorial, planilha, pranchas,
// planta de locação, quantitativo, 3D, pendências e desfazer.
#include "core/drawing/Sheets.h"
#include "core/materials/Presets.h"
#include "ui/FootingDialog.h"
#include "ui/MainWindow.h"
#include "ui/NodeDialog.h"
#include "core/sizing/Sizing.h"
#include "ui/Pending.h"
#include "ui/Report.h"
#include "ui/SheetExport.h"
#include "ui/View3D.h"
#include "visualization/Solids.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QLineEdit>
#include <QPushButton>
#include <QTabWidget>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTextEdit>
#include <gtest/gtest.h>

#include <cmath>
#include <cstdlib>
#include <numeric>

using namespace viga;
using namespace viga::ui;
using model::FootingKind;

namespace {
struct Site {
    MainWindow w{"inexistente"};
    int c30 = 0;
    Site() {
        w.confirmDiscard = [] { return true; };
        doc().confirm = [](const QString&) { return true; };
        w.resize(1500, 900);
        w.show();
        EXPECT_TRUE(QTest::qWaitForWindowExposed(&w));
    }
    Document& doc() { return *w.document(); }
    void shot(QWidget* widget, const char* name) {
        if (const char* folder = std::getenv("VIGA_SHOTS")) widget->grab().save(QString("%1/%2.png").arg(folder, name));
    }
    // Pórtico de 3 × 2 vãos: pilares a cada 4,5 m, com carga no topo, detalhados.
    void raise() {
        auto m = doc().model();
        for (const auto& item : model::presetMaterials())
            if (item.name.find("C30") != std::string::npos) ASSERT_FALSE(m.putMaterial(item, &c30));
        const int column = sizing::sectionFor(m, {0.30, 0.30}), beam = sizing::sectionFor(m, {0.20, 0.45});
        const auto node = [&](double x, double y, double z) {
            if (const auto found = m.nodeAtPoint({x, y, z})) return *found;
            int id = 0;
            EXPECT_FALSE(m.addNode3d({x, y, z}, false, &id));
            return id;
        };
        const auto bar = [&](int a, int b, int section) {
            int id = 0;
            EXPECT_FALSE(m.addElement(a, b, &id));
            EXPECT_FALSE(m.assign({id}, c30, section));
        };
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 2; ++j) {
                const double x = 4.5 * i, y = 4.5 * j;
                bar(node(x, y, 0), node(x, y, 3), column);
                ASSERT_FALSE(m.setSupport(node(x, y, 0), model::kFixed3d));
                model::Load load;
                load.type = model::LoadType::PointForce, load.value = -600e3, load.direction = model::LoadDirection::Y;
                ASSERT_FALSE(m.addLoadOnNode(load, node(x, y, 3)));
                if (i) bar(node(x - 4.5, y, 3), node(x, y, 3), beam);
                if (j) bar(node(x, 0, 3), node(x, y, 3), beam);
            }
        doc().restore(m);
        ASSERT_TRUE(doc().analyze());
        std::vector<std::pair<concrete::BeamDetail, sizing::Shape>> list;
        for (const auto& item : sizing::members(doc().model(), true, {})) list.emplace_back(item.detail, item.current);
        ASSERT_TRUE(doc().applySections(list, true));
    }
    FootingDialog* open() {
        w.findChild<QAction*>("actionFootings")->trigger();
        return w.findChild<FootingDialog*>("footingDialog");
    }
};
double sum(const std::vector<concrete::Piece>& list) {
    return std::accumulate(list.begin(), list.end(), 0.0, [](double s, const auto& p) { return s + p.mass(); });
}
}

TEST(RaftUi, RaftIsCreatedUnderEveryColumnAndReachesEveryOutput) {
    Site s;
    s.raise();
    auto* dialog = s.open();
    ASSERT_NE(dialog, nullptr);
    auto* kind = dialog->findChild<QComboBox*>("footingKind");
    const auto shown = [&](const char* name) { return dialog->findChild<QWidget*>(name)->isVisibleTo(dialog); };
    const auto field = [&](const char* name) { return dialog->findChild<QLineEdit*>(name); };
    // Primeiro, sapatas isoladas: o radier toma o lugar delas.
    dialog->findChild<QPushButton*>("footingCreate")->click();
    ASSERT_EQ(s.doc().model().footings().size(), 6u);
    kind->setCurrentIndex(5);
    EXPECT_TRUE(shown("footingAdded") && shown("footingSubgrade") && shown("footingGap") && shown("footingAtLimit"));
    EXPECT_FALSE(shown("footingWay") || shown("footingBeamHeight") || shown("footingPile"));
    field("footingGap")->setText("30"), field("footingSoil")->setText("150"), field("footingAdded")->setText("3");
    dialog->findChild<QPushButton*>("footingCreate")->click();
    ASSERT_EQ(s.doc().model().footings().size(), 1u);
    const auto [id, f] = *s.doc().model().footings().begin();
    EXPECT_EQ(f.kind, FootingKind::Raft);
    EXPECT_EQ(f.others.size(), 5u);
    EXPECT_NEAR(f.added, 3e3, 1e-6);
    const auto& d = s.doc().footingDesigns().at(id);
    ASSERT_TRUE(d.ok()) << (d.failures.empty() ? "" : d.failures.front());
    EXPECT_TRUE(d.guessed);  // sem kv informado, usa o estimado e avisa
    EXPECT_EQ(d.starters.size(), 6u);
    // Na tabela, no texto e nos desenhos.
    auto* table = dialog->findChild<QTableWidget*>("footingTable");
    EXPECT_EQ(table->item(0, 0)->text(), "R" + QString::number(id));
    EXPECT_NE(table->item(0, 7)->text(), QString::fromUtf8("—"));
    const QString text = dialog->findChild<QTextEdit*>("footingReport")->toPlainText();
    EXPECT_TRUE(text.contains(QString::fromUtf8("Punção")) && text.contains("Diferencial") && text.contains("estimado"));
    auto* sheet = dialog->findChild<QComboBox*>("footingSheet");
    EXPECT_GE(sheet->count(), 3);  // as duas faces e pelo menos um corte
    EXPECT_TRUE(sheet->itemText(0).contains("ARMADURA INFERIOR"));
    EXPECT_FALSE(dialog->findChild<DrawingView*>("footingSteel")->shown().paths.empty());
    s.shot(dialog, "radier");
    dialog->findChild<QTabWidget*>("footingDrawings")->setCurrentIndex(2);
    s.shot(dialog, "radier_armadura");
    // Memorial, planilha, pranchas e quantitativo.
    EXPECT_TRUE(reportHtml(s.doc(), {}, 700).contains(QString::fromUtf8("radier de")));
    const QString csv = resultsCsv(s.doc());
    EXPECT_TRUE(csv.contains("RADIERS") && csv.contains(QString::fromUtf8("PUNÇÃO NOS RADIERS")));
    const auto sheets = sheetsOf(s.doc());
    bool lower = false, upper = false, section = false, located = false;
    for (const auto& page : sheets)
        for (const auto& t : page.drawing.texts) {
            lower = lower || t.text.find("ARMADURA INFERIOR") != std::string::npos, upper = upper || t.text.find("ARMADURA SUPERIOR") != std::string::npos;
            section = section || t.text.starts_with("R" + std::to_string(id) + ", pilares"), located = located || t.text == "R" + std::to_string(id);
        }
    EXPECT_TRUE(lower && upper && section && located);
    const auto takeoff = s.doc().takeoff();
    double own = 0;
    for (const auto& p : takeoff.pieces)
        if (p.owner == concrete::Owner::Footing) own += p.mass();
    EXPECT_NEAR(own, d.steelMass + d.starterMass, 1e-6 * own);
    EXPECT_NEAR(sum(concrete::footingPieces(s.doc().model(), d)), own, 1e-6 * own);
    EXPECT_NEAR(takeoff.footingVolume, f.a * f.b * f.h, 1e-9);
    // Nenhum apoio fica sem fundação, e o 3D tem o bloco inteiro.
    for (const auto& item : pendingItems(s.doc())) EXPECT_FALSE(item.problem.contains("Sem sapata")) << item.problem.toStdString();
    const auto solid = view::footingSolid(s.doc().model(), id);
    double low = 1e9;
    for (const auto& face : solid.faces)
        for (const auto& p : face.corners) low = std::min(low, p.z);
    EXPECT_NEAR(low, -f.h, 1e-9);
    // Mudar a espessura à mão confere sem escolher outra; Ctrl+Z desfaz.
    table->selectRow(0);
    field("footingH")->setText(QString::number(std::lround(f.h * 100) + 10));
    dialog->findChild<QPushButton*>("footingApply")->click();
    EXPECT_NEAR(s.doc().model().footings().at(id).h, f.h + 0.10, 1e-9);
    EXPECT_EQ(s.doc().model().footings().at(id).others, f.others);
    s.doc().undoStack()->undo();
    EXPECT_EQ(s.doc().model().footings().at(id), f);
    s.doc().undoStack()->undo();
    EXPECT_EQ(s.doc().model().footings().size(), 6u);
}

TEST(RaftUi, StripIsCreatedForEachLineOfColumns) {
    Site s;
    s.raise();
    auto* dialog = s.open();
    ASSERT_NE(dialog, nullptr);
    dialog->findChild<QComboBox*>("footingKind")->setCurrentIndex(4);
    EXPECT_TRUE(dialog->findChild<QWidget*>("footingWay")->isVisibleTo(dialog));
    dialog->findChild<QLineEdit*>("footingGap")->setText("20"), dialog->findChild<QLineEdit*>("footingSoil")->setText("200");
    dialog->findChild<QLineEdit*>("footingSubgrade")->setText("20000");
    dialog->findChild<QPushButton*>("footingCreate")->click();
    // Paralela a X: duas linhas de três pilares.
    ASSERT_EQ(s.doc().model().footings().size(), 2u);
    for (const auto& [id, f] : s.doc().model().footings()) {
        EXPECT_EQ(f.kind, FootingKind::Strip);
        EXPECT_EQ(f.others.size(), 2u);
        const auto& d = s.doc().footingDesigns().at(id);
        EXPECT_TRUE(d.ok()) << (d.failures.empty() ? "" : d.failures.front());
        EXPECT_FALSE(d.guessed);
        EXPECT_GT(f.a, 9);
        EXPECT_GT(d.settlement, 0);
    }
    const QString text = dialog->findChild<QTextEdit*>("footingReport")->toPlainText();
    EXPECT_TRUE(text.contains("viga de rigidez") && text.contains("Recalque"));
    s.shot(dialog, "corrida");
    // Paralela a Y: três linhas de dois, no lugar das anteriores.
    dialog->findChild<QComboBox*>("footingWay")->setCurrentIndex(1);
    dialog->findChild<QPushButton*>("footingCreate")->click();
    ASSERT_EQ(s.doc().model().footings().size(), 3u);
    for (const auto& [id, f] : s.doc().model().footings()) EXPECT_GT(f.b, 4.5);
    bool plan = false, girder = false;
    for (const auto& page : sheetsOf(s.doc()))
        for (const auto& t : page.drawing.texts) plan = plan || t.text.find("Corte transversal (1:25)") != std::string::npos, girder = girder || t.text.starts_with("Viga da S");
    EXPECT_TRUE(plan && girder);
    EXPECT_TRUE(resultsCsv(s.doc()).contains("SAPATAS"));
    s.doc().undoStack()->undo(), s.doc().undoStack()->undo();
    EXPECT_TRUE(s.doc().model().footings().empty());
}
