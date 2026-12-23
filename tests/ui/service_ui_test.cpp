// Flecha e fissuras na tela, diafragma e alternância nos menus.
#include "ui/ActionDialogs.h"
#include "ui/DetailDialog.h"
#include "ui/MainWindow.h"
#include "ui/PresetItems.h"
#include "ui/Report.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QTest>
#include <QTextEdit>
#include <gtest/gtest.h>

#include <cmath>
#include <cstdlib>

using namespace viga::ui;
namespace model = viga::model;

namespace {
void shot(QWidget* widget, const char* name) {
    QApplication::processEvents();
    if (const char* folder = std::getenv("VIGA_SHOTS"))
        widget->grab().save(QString("%1/%2.png").arg(folder, name));
}
struct Screen {
    MainWindow w{"inexistente"};
    Screen() {
        w.confirmDiscard = [] { return true; };
        doc().confirm = [](const QString&) { return true; };
        w.resize(1600, 900);
        w.show();
        EXPECT_TRUE(QTest::qWaitForWindowExposed(&w));
    }
    Document& doc() { return *w.document(); }
    int preset(const char* piece, bool concrete) {
        int i = 0;
        if (concrete) {
            for (const auto& item : model::presetMaterials()) {
                ++i;
                if (item.name.find(piece) != std::string::npos) return -i;
            }
        } else {
            for (const auto& item : model::presetSections()) {
                ++i;
                if (item.name.find(piece) != std::string::npos) return -i;
            }
        }
        return 0;
    }
    void bar(model::Point3 a, model::Point3 b, int section) {
        EXPECT_TRUE(doc().addBar(a, b));
        const int id = doc().model().elements().rbegin()->first;
        doc().select({}, {id});
        EXPECT_TRUE(doc().assignToSelection(preset("C25", true), section));
        doc().clearSelection();
    }
    void floor() {
        const int column = preset("20x40", false), beam = preset("15x40", false);
        for (double x : {0.0, 6.0, 12.0, 18.0})
            for (double y : {0.0, 5.0}) bar({x, y, 0}, {x, y, 3}, column);
        for (double y : {0.0, 5.0})
            for (double x : {0.0, 6.0, 12.0}) bar({x, y, 3}, {x + 6, y, 3}, beam);
        for (double x : {0.0, 6.0, 12.0, 18.0}) bar({x, 0, 3}, {x, 5, 3}, beam);
        QSet<int> base;
        for (const auto& [id, n] : doc().model().nodes())
            if (std::abs(n.y) < 1e-9) base.insert(id);
        EXPECT_TRUE(doc().setSupport(base, model::kFixed3d));
        model::Slab slab;
        slab.material = preset("C25", true);
        EXPECT_TRUE(doc().createSlabs(slab));
    }
};
}

TEST(ServiceUi, DetailedBeamReplacesTheRoughDeflectionEverywhere) {
    Screen s;
    s.floor();
    ASSERT_TRUE(s.doc().analyze());
    // Só uma viga, a que vai de (0,0) a (18,0): três vãos.
    QSet<int> line;
    for (const auto& [id, e] : s.doc().model().elements())
        if (s.doc().model().level(id) && s.doc().model().point3d(e.start).y < 1 && s.doc().model().point3d(e.end).y < 1)
            line.insert(id);
    ASSERT_EQ(line.size(), 3);
    const auto results = s.w.findChild<QTextEdit*>("results");
    EXPECT_TRUE(results->toPlainText().contains(QString::fromUtf8("a flecha é a da seção bruta")));
    const auto rough = [&](int element) {
        for (const auto& w : s.doc().spatialResults()->spans)
            if (w.elements.front() == element) return w;
        return viga::solver::DeflectionWarning{};
    };
    const int first = *std::min_element(line.begin(), line.end());
    const double before = rough(first).deflection;
    ASSERT_TRUE(s.doc().setDetail({0, {line.begin(), line.end()}, {}}));
    const auto after = rough(first);
    EXPECT_NEAR(after.elastic, before, 1e-9);
    EXPECT_GT(after.deflection, 2 * before) << "fluência sozinha já mais que dobra";
    // Detalhar de novo parte da elástica, não acumula.
    auto detail = s.doc().model().details().begin()->second;
    detail.params.phiBottom = 0.016;
    ASSERT_TRUE(s.doc().setDetail(detail));
    EXPECT_NEAR(rough(first).elastic, before, 1e-9);
    s.doc().select({}, line);
    s.w.findChild<QAction*>("actionDetail")->trigger();
    auto* dialog = s.w.findChild<DetailDialog*>("detailDialog");
    ASSERT_TRUE(dialog);
    const QString report = dialog->findChild<QTextEdit*>("detailReport")->toPlainText();
    for (const char* piece : {"Flecha", "Fluência", "Fissuras", "Limite 0,3 mm"})
        EXPECT_TRUE(report.contains(QString::fromUtf8(piece))) << piece;
    auto* exposure = dialog->findChild<QComboBox*>("detailCrackLimit");
    exposure->setCurrentIndex(2);
    EXPECT_NEAR(dialog->draft().params.crackLimit, 0.0002, 1e-12);
    auto* camber = dialog->findChild<QLineEdit*>("detailCamber");
    camber->setText("1");
    emit camber->editingFinished();
    EXPECT_NEAR(dialog->draft().params.camber, 0.01, 1e-12);
    shot(dialog, "viga-servico");
    dialog->reject();
    EXPECT_TRUE(reportHtml(s.doc(), {}, 600).contains(QString::fromUtf8("combinação quase permanente")));
}

TEST(ServiceUi, DiaphragmAndAlternationAreInTheMenus) {
    Screen s;
    s.floor();
    auto* diaphragm = s.w.findChild<QAction*>("actionDiaphragm");
    ASSERT_TRUE(diaphragm);
    EXPECT_TRUE(diaphragm->isChecked()) << "projeto novo já vem com as lajes travando o piso";
    ASSERT_TRUE(s.doc().analyze());
    const auto results = s.w.findChild<QTextEdit*>("results");
    EXPECT_TRUE(results->toPlainText().contains(QString::fromUtf8("diafragma rígido em 1 piso")));
    diaphragm->trigger();
    EXPECT_FALSE(s.doc().analysisOptions().diaphragm);
    EXPECT_TRUE(s.doc().solved()) << "recalcula sozinho";
    EXPECT_FALSE(results->toPlainText().contains(QString::fromUtf8("diafragma rígido em")));

    const auto count = s.doc().combined()->list.size();
    s.w.findChild<QAction*>("actionCombinations")->trigger();
    auto* dialog = s.w.findChild<QDialog*>("combinationDialog");
    ASSERT_TRUE(dialog);
    auto* table = dialog->findChild<QTableWidget*>("combinationTable");
    const int rows = table->rowCount();
    dialog->findChild<QCheckBox*>("combinationsAlternate")->setChecked(true);
    EXPECT_GT(table->rowCount(), rows);
    shot(dialog, "alternancia");
    dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
    EXPECT_TRUE(s.doc().analysisOptions().combinations.alternate);
    if (!s.doc().solved()) ASSERT_TRUE(s.doc().analyze());
    EXPECT_GT(s.doc().combined()->list.size(), count);
    // A combinação alternada mostra só as cargas que entram nela.
    int shown = -1;
    for (std::size_t i = 0; i < s.doc().combined()->list.size() && shown < 0; ++i)
        if (s.doc().combined()->list[i].pattern) shown = static_cast<int>(i);
    ASSERT_GE(shown, 0);
    EXPECT_TRUE(s.doc().showCombination(shown));
    s.doc().reset();
    EXPECT_TRUE(diaphragm->isChecked());
}
