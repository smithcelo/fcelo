// Janela de muros, reservatórios e consolos, e as peças na vista 3D.
#include "helpers/Building.h"
#include "ui/Canvas3D.h"
#include "ui/MainWindow.h"
#include "ui/Pending.h"
#include "ui/Report.h"
#include "ui/ResultsText.h"
#include "ui/SheetExport.h"
#include "ui/StairDialog.h"
#include "ui/View3D.h"
#include "ui/WorkDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTextEdit>
#include <gtest/gtest.h>

using namespace viga::ui;
namespace model = viga::model;
using viga::tests::Building;

namespace {
void shot(QWidget* widget, const char* name) {
    if (const char* folder = std::getenv("VIGA_SHOTS")) widget->grab().save(QString("%1/%2.png").arg(folder, name));
}
struct Screen {
    MainWindow w{"inexistente"};
    Building b;
    explicit Screen(bool building = false) {
        w.confirmDiscard = [] { return true; };
        doc().confirm = [](const QString&) { return true; };
        w.resize(1366, 768);
        w.show();
        EXPECT_TRUE(QTest::qWaitForWindowExposed(&w));
        if (!building) return;
        b.x = {0, 5}, b.y = {0, 4}, b.floors = 2;
        auto p = doc().project();
        p.model = b.build();
        doc().adopt(p);
    }
    Document& doc() { return *w.document(); }
    WorkDialog* open(int tab) {
        w.findChild<QAction*>("actionWorks")->trigger();
        QTest::qWait(10);
        auto* d = w.findChild<WorkDialog*>();
        EXPECT_TRUE(d);
        d->findChild<QTabWidget*>("workTabs")->setCurrentIndex(tab);
        QTest::qWait(10);
        return d;
    }
};
void type(QWidget* page, const char* name, const QString& text) {
    auto* e = page->findChild<QLineEdit*>(name);
    ASSERT_TRUE(e) << name;
    e->setText(text);
    emit e->editingFinished();
}
void press(QWidget* page, const char* name) {
    auto* b = page->findChild<QPushButton*>(name);
    ASSERT_TRUE(b) << name;
    b->click();
    QTest::qWait(10);
}
}

TEST(WorkUi, WallIsPreviewedSuggestedCreatedAndChanged) {
    Screen s;
    auto* d = s.open(0);
    auto* page = d->page(model::WorkKind::Wall);
    auto* status = d->findChild<QLabel*>("workStatus");
    type(page, "work_height", "4,5");
    EXPECT_TRUE(s.doc().model().works().empty()) << "digitar só mostra a prévia";
    EXPECT_TRUE(page->findChild<QTextEdit*>("workReport")->toPlainText().contains("Prévia"));
    EXPECT_TRUE(status->text().contains("Não atende")) << status->text().toStdString();
    press(page, "workSuggest");
    EXPECT_TRUE(status->text().contains("Atende")) << status->text().toStdString();
    EXPECT_TRUE(s.doc().model().works().empty());
    shot(d, "muro");
    press(page, "workCreate");
    ASSERT_EQ(s.doc().model().works().size(), 1u);
    const auto wall = std::get<model::RetainingWall>(s.doc().model().works().begin()->second.data);
    EXPECT_NEAR(wall.height, 4.5, 1e-12);
    EXPECT_TRUE(s.doc().workDesigns().front().ok());
    EXPECT_FALSE(page->findChild<QTextEdit*>("workReport")->toPlainText().contains("Prévia"));
    // Alterar.
    type(page, "work_heel", "0,3");
    EXPECT_NEAR(std::get<model::RetainingWall>(s.doc().model().works().begin()->second.data).heel, wall.heel, 1e-12);
    press(page, "workApply");
    EXPECT_NEAR(std::get<model::RetainingWall>(s.doc().model().works().begin()->second.data).heel, 0.3, 1e-12);
    const auto pending = pendingItems(s.doc());
    ASSERT_FALSE(pending.empty()) << "aparece no que falta, mesmo sem estrutura";
    EXPECT_EQ(pending.front().target, Pending::Target::Works);
    s.doc().undoStack()->undo();
    EXPECT_NEAR(std::get<model::RetainingWall>(s.doc().model().works().begin()->second.data).heel, wall.heel, 1e-12);
    // Número errado e medida impossível não passam.
    type(page, "work_height", "abc");
    press(page, "workApply");
    EXPECT_TRUE(status->text().contains("não é um número"));
    type(page, "work_height", "40");
    press(page, "workApply");
    EXPECT_NEAR(std::get<model::RetainingWall>(s.doc().model().works().begin()->second.data).height, 4.5, 1e-12);
    d->reject();
    QTest::qWait(20);
    EXPECT_TRUE(s.w.spatialView()) << "a peça aparece na vista 3D";
    s.w.view3d()->canvas()->setSolids(Canvas3D::AllSolids);
    QTest::qWait(20);
    shot(&s.w, "muro_3d");
    // Memorial, lista de materiais e pranchas só com o muro.
    const QString report = reportHtml(s.doc(), {}, 700);
    EXPECT_TRUE(report.contains("Muros de arrimo, reservatórios e consolos"));
    EXPECT_TRUE(report.contains("tombamento", Qt::CaseInsensitive));
    QTemporaryDir folder;
    int count = 0;
    EXPECT_TRUE(writeSheets(s.doc(), folder.filePath("muro.pdf"), &count).isEmpty());
    EXPECT_GT(count, 0);
    EXPECT_TRUE(s.doc().deleteSelection()) << "Delete apaga a peça escolhida";
    EXPECT_TRUE(s.doc().model().works().empty());
}

TEST(WorkUi, CorbelTakesTheColumnAndLoadsIt) {
    Screen s(true);
    ASSERT_TRUE(s.doc().analyze());
    const int foot = s.b.node.at({0, 0, 0});
    s.doc().select({foot}, {});
    auto* d = s.open(2);
    auto* page = d->page(model::WorkKind::Corbel);
    EXPECT_EQ(page->findChild<QLineEdit*>("work_node")->text(), QString("N%1").arg(foot)) << "parte do nó selecionado";
    type(page, "work_dz", "2");
    press(page, "workColumn");
    const double across = page->findChild<QLineEdit*>("work_width")->text().toDouble(), along = page->findChild<QLineEdit*>("work_column")->text().toDouble();
    EXPECT_NEAR(across + along, 60, 1e-9) << "pilar de 20 × 40";
    type(page, "work_plateWidth", "14");
    press(page, "workSuggest");
    shot(d, "consolo");
    press(page, "workCreate");
    ASSERT_EQ(s.doc().model().works().size(), 1u);
    EXPECT_FALSE(s.doc().solved()) << "a carga nova pede outro cálculo";
    ASSERT_TRUE(s.doc().analyze());
    d->reject();
    // Escolher no desenho abre no painel.
    s.doc().selectWorks({1});
    QTest::qWait(10);
    ASSERT_TRUE(s.w.findChild<QLabel*>("workPanelState"));
    s.w.findChild<QAction*>("actionShowWorks")->trigger();
    EXPECT_FALSE(s.doc().workShown(1));
    EXPECT_TRUE(s.doc().selectedWorks().isEmpty()) << "nada invisível fica escolhido";
}

TEST(WorkUi, TankIsPlacedOnTheColumns) {
    Screen s(true);
    s.doc().select({s.b.node.at({0, 0, 2})}, {});
    auto* d = s.open(1);
    auto* page = d->page(model::WorkKind::Tank);
    type(page, "work_lx", "4,8"), type(page, "work_ly", "3,8"), type(page, "work_wall", "20");
    EXPECT_TRUE(page->findChild<QWidget*>("work_buried")->isEnabled() == false);
    shot(d, "reservatorio");
    press(page, "workCreate");
    ASSERT_EQ(s.doc().model().works().size(), 1u);
    ASSERT_TRUE(s.doc().analyze());
    d->reject();
    s.w.setSpatialView(true);
    s.w.view3d()->canvas()->setSolids(Canvas3D::AllSolids);
    s.w.view3d()->canvas()->fit();
    QTest::qWait(20);
    shot(&s.w, "reservatorio_3d");
    bool told = false;
    for (const auto& note : s.doc().spatialResults()->notes) told = told || note.find("Reservatórios e consolos") != std::string::npos;
    EXPECT_TRUE(told);
}
