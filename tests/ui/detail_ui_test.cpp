// Detalhamento na tela: janela, seção no ponto, opções, situação das vigas,
// cores do DMF/DEC e a caixa de peso próprio.
#include "ui/DetailDialog.h"
#include "ui/DetailViews.h"
#include "ui/MainWindow.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QTest>
#include <QTextEdit>
#include <QUndoStack>
#include <gtest/gtest.h>

#include <cmath>
#include <cstdlib>

using namespace viga::ui;

namespace model = viga::model;
namespace concrete = viga::concrete;

namespace {
// Grava a imagem do widget quando VIGA_SHOTS aponta para uma pasta (conferência visual).
void shot(QWidget* widget, const char* name) {
    if (const char* folder = std::getenv("VIGA_SHOTS"))
        widget->grab().save(QString("%1/%2.png").arg(folder, name));
}

// Viga contínua de 6 + 4 m, concreto 20x50, 25 kN/m; e um pilar solto.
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
    void action(const char* name) { w.findChild<QAction*>(name)->trigger(); }
    void beam(double load = 25e3) {
        EXPECT_TRUE(doc().putSection({0, "V 20x50", 0, 0, "cm2", "cm4", "rectangle", {0.2, 0.5}, "cm"}));
        const int section = doc().model().sections().rbegin()->first;
        for (double x : {0.0, 6.0, 10.0}) doc().addNode(x, 0);
        doc().addElement(1, 2);
        doc().addElement(2, 3);
        doc().select({}, {1, 2});
        EXPECT_TRUE(doc().assignToSelection(2, section));  // concreto do exemplo
        doc().setSupport({1}, model::kPinned);
        doc().setSupport({2, 3}, model::kRoller);
        EXPECT_TRUE(doc().addLoad(model::LoadType::Distributed, 0, 10, -load));
        doc().clearSelection();
        // Com fissuração e fluência, o vão de 6 m passa de L/250: aqui interessa a armadura.
        auto options = doc().analysisOptions();
        options.deflectionRatio = 200;
        doc().setAnalysisOptions(options);
        w.canvas()->fitToModel();
    }
    DetailDialog* open() {
        action("actionDetail");
        return w.findChild<DetailDialog*>("detailDialog");
    }
    double reaction() {
        double sum = 0;
        for (const auto& r : doc().results()->reactions) sum += r.force;
        return sum;
    }
};
}

TEST(DetailUi, SelfWeightBoxAddsTheWeightAndKeepsTheView) {
    Screen s;
    s.beam();
    auto* box = s.w.findChild<QCheckBox*>("selfWeight");
    ASSERT_NE(box, nullptr);
    EXPECT_TRUE(box->isChecked());  // projeto novo já conta o peso
    s.action("plotMoment");
    ASSERT_TRUE(s.doc().results());
    EXPECT_NEAR(s.reaction(), (25e3 + 25e3 * 0.1) * 10, 1);
    box->setChecked(false);
    EXPECT_NEAR(s.reaction(), 250e3, 1);
    EXPECT_EQ(s.w.canvas()->plot(), Plot::Moment);
}

TEST(DetailUi, DialogShowsDetailsSavesAndCanBeUndone) {
    Screen s;
    s.beam();
    s.doc().select({}, {1, 2});
    auto* dialog = s.open();
    ASSERT_NE(dialog, nullptr);
    EXPECT_TRUE(dialog->design().ok());
    EXPECT_NEAR(dialog->draft().params.fck, 25e6, 1);  // veio do material
    EXPECT_TRUE(dialog->findChild<QTextEdit*>("detailReport")->toPlainText().contains("Relação de aço"));
    EXPECT_TRUE(dialog->findChild<QTextEdit*>("detailReport")->toPlainText().contains("Emenda 1:2026"));
    EXPECT_TRUE(s.doc().model().details().empty());  // abrir não grava
    shot(dialog, "detalhe");
    dialog->findChild<QPushButton*>("detailSave")->click();
    ASSERT_EQ(s.doc().model().details().size(), 1u);
    ASSERT_EQ(s.doc().designs().size(), 1u);
    EXPECT_TRUE(s.doc().results());
    EXPECT_TRUE(s.w.findChild<QTextEdit*>("results")->toPlainText().contains("Detalhamento das vigas"));
    dialog->close();
    s.doc().undoStack()->undo();
    EXPECT_TRUE(s.doc().model().details().empty());
}

TEST(DetailUi, ClickingThePointChangesTheSection) {
    Screen s;
    s.beam();
    s.doc().select({}, {1, 2});
    auto* dialog = s.open();
    ASSERT_NE(dialog, nullptr);
    auto* elevation = dialog->elevation();
    const auto click = [&](double x) {
        QTest::mouseClick(elevation, Qt::LeftButton, {}, elevation->pointFor(x).toPoint());
    };
    click(2.4);
    EXPECT_NEAR(elevation->cursorX(), 2.4, 0.03);
    const QStringList span = dialog->section()->lines();
    const int inSpan = dialog->section()->barsShown();
    click(6.0);
    const QStringList support = dialog->section()->lines();
    EXPECT_NE(span, support);
    EXPECT_TRUE(span.join(' ').contains("M atuante"));
    EXPECT_GT(inSpan, 0);
    // Sobre o apoio do meio o momento traciona em cima: há mais aço que os porta-estribos.
    EXPECT_GT(dialog->design().at(6.0).steelTop, dialog->design().at(2.4).steelTop);
    shot(dialog, "detalhe-apoio");
}

TEST(DetailUi, ChoosingAnOptionAndChangingDataRecalculates) {
    Screen s;
    s.beam();
    s.doc().select({}, {1, 2});
    auto* dialog = s.open();
    ASSERT_NE(dialog, nullptr);
    auto* table = dialog->findChild<QTableWidget*>("optionsBottom");
    ASSERT_GT(table->rowCount(), 2);
    const double automatic = dialog->design().phiBottom;
    int row = 0;
    for (int r = 1; r < table->rowCount() && !row; ++r)
        if (table->item(r, 1)->text() != "não" && table->item(r, 0)->data(Qt::UserRole).toDouble() != automatic)
            row = r;
    ASSERT_GT(row, 0);
    const double chosen = table->item(row, 0)->data(Qt::UserRole).toDouble();
    emit table->cellClicked(row, 0);
    EXPECT_DOUBLE_EQ(dialog->design().phiBottom, chosen);
    const double before = dialog->design().steelMass;
    auto* cover = dialog->findChild<QLineEdit*>("detailCover");
    cover->setText("5");
    emit cover->editingFinished();
    EXPECT_NEAR(dialog->draft().params.cover, 0.05, 1e-12);
    EXPECT_NE(dialog->design().steelMass, before);
    cover->setText("abc");
    emit cover->editingFinished();
    EXPECT_FALSE(dialog->design().errors.empty());
    dialog->findChild<QPushButton*>("detailSave")->click();
    EXPECT_TRUE(s.doc().model().details().empty());  // dado inválido não grava
}

TEST(DetailUi, RefusesColumnsAndEmptySelection) {
    Screen s;
    s.beam();
    s.doc().addNode(12, 0);
    s.doc().addNode(12, 3);
    s.doc().addElement(4, 5);
    s.doc().select({}, {3});
    EXPECT_EQ(s.open(), nullptr);
    auto* box = s.w.findChild<QMessageBox*>("detailRefused");
    ASSERT_NE(box, nullptr);
    EXPECT_FALSE(box->text().isEmpty());
}

TEST(DetailUi, StatusViewShowsWhatIsDetailedAndSelectsTheWholeBeam) {
    Screen s;
    s.beam();
    s.doc().addNode(12, 0);
    s.doc().addNode(15, 0);
    s.doc().addElement(4, 5);
    s.w.canvas()->fitToModel();
    s.action("plotDetailing");
    EXPECT_EQ(s.w.canvas()->plot(), Plot::Detailing);
    EXPECT_EQ(s.w.canvas()->detailLabels().size(), 3);  // três barras sem detalhamento
    // A barra solta impede o cálculo; sem ela, detalha e volta a criar.
    s.doc().select({}, {3});
    s.doc().deleteSelection();
    s.doc().select({}, {1, 2});
    auto* dialog = s.open();
    ASSERT_NE(dialog, nullptr);
    dialog->findChild<QPushButton*>("detailSave")->click();
    dialog->close();
    s.doc().clearSelection();
    s.action("plotDetailing");
    const auto labels = s.w.canvas()->detailLabels();
    ASSERT_EQ(labels.size(), 1);
    EXPECT_TRUE(labels[0].first.startsWith("V1, V2: momento "));
    EXPECT_TRUE(labels[0].first.contains("flecha"));
    const auto at = [&](double x) { return s.w.canvas()->camera().toScreen({x, 0}).toPoint(); };
    QTest::mouseClick(s.w.canvas(), Qt::LeftButton, {}, at(2));
    EXPECT_EQ(s.doc().selectedElements(), (QSet<int>{1, 2}));
    shot(&s.w, "situacao");
}

TEST(DetailUi, MomentAndShearShowActingAndAllowedInColors) {
    Screen s;
    s.beam();
    s.doc().select({}, {1, 2});
    auto* dialog = s.open();
    ASSERT_NE(dialog, nullptr);
    dialog->findChild<QPushButton*>("detailSave")->click();
    dialog->close();
    s.doc().clearSelection();
    s.action("plotMoment");
    const auto moment = s.w.canvas()->capacityLabels();
    ASSERT_GE(moment.size(), 3);  // dois vãos e o apoio do meio
    for (const auto& label : moment) {
        EXPECT_TRUE(label.text.startsWith("Msd ") && label.text.contains("/ MRd ")) << label.text.toStdString();
        EXPECT_GT(label.ratio, 0);
        EXPECT_LE(label.ratio, 1.0 + 1e-6);
    }
    shot(&s.w, "dmf");
    s.action("plotShear");
    const auto shear = s.w.canvas()->capacityLabels();
    ASSERT_GE(shear.size(), 2);
    EXPECT_TRUE(shear.front().text.startsWith("Vsd "));
    shot(&s.w, "dec");
    EXPECT_EQ(utilizationColor(0.3), QColor(40, 140, 70));
    EXPECT_EQ(utilizationColor(0.95), QColor(225, 165, 0));
    EXPECT_EQ(utilizationColor(1.2), QColor(200, 30, 30));
}

TEST(DetailUi, PanelButtonOpensTheDetail) {
    Screen s;
    s.beam();
    s.doc().select({}, {1, 2});
    auto* button = s.w.findChild<QPushButton*>("elementDetailButton");
    ASSERT_NE(button, nullptr);
    button->click();
    QTest::qWait(50);
    EXPECT_NE(s.w.findChild<DetailDialog*>("detailDialog"), nullptr);
}

TEST(DetailUi, ChoosesStraightBarsAndSingleStirrupSpacing) {
    Screen s;
    s.beam();
    s.doc().select({}, {1, 2});
    auto* dialog = s.open();
    ASSERT_NE(dialog, nullptr);
    const double staggered = dialog->design().steelMass;
    dialog->findChild<QComboBox*>("detailBars")->setCurrentIndex(1);
    dialog->findChild<QComboBox*>("detailStirrups")->setCurrentIndex(1);
    EXPECT_GT(dialog->design().steelMass, staggered);
    EXPECT_EQ(dialog->design().zones.size(), 1u);
    const QString report = dialog->findChild<QTextEdit*>("detailReport")->toPlainText();
    EXPECT_TRUE(report.contains("Comparação do aço total"));
    EXPECT_FALSE(report.contains("porta-estribo"));  // as de cima correm nos cantos e já seguram os estribos
    shot(dialog, "detalhe-corrido");
    dialog->findChild<QPushButton*>("detailSave")->click();
    const auto& saved = s.doc().model().details().begin()->second.params;
    EXPECT_TRUE(saved.straightBars);
    EXPECT_TRUE(saved.uniformStirrups);
}

TEST(DetailUi, FailingBeamIsRedNotGreen) {
    Screen s;
    s.beam(60e3);  // muito acima do que a 20x50 aguenta
    s.doc().select({}, {1, 2});
    auto* dialog = s.open();
    ASSERT_NE(dialog, nullptr);
    dialog->findChild<QComboBox*>("detailDouble")->setCurrentIndex(0);
    ASSERT_FALSE(dialog->design().ok());
    dialog->findChild<QPushButton*>("detailSave")->click();
    dialog->close();
    s.doc().clearSelection();
    s.action("plotMoment");
    bool refused = false;
    for (const auto& label : s.w.canvas()->capacityLabels())
        if (label.text.contains("sem armadura definida")) {
            refused = true;
            EXPECT_GT(label.ratio, 1);
        }
    EXPECT_TRUE(refused);
    shot(&s.w, "dmf-nao-atende");
}
