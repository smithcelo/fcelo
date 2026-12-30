// Viga mista na tela: janela das barras de aço, desenho, prancha, quantitativo, memorial e sugestão.
#include "helpers/SteelFloor.h"
#include "ui/MainWindow.h"
#include "ui/Pending.h"
#include "ui/Report.h"
#include "ui/ResultsText.h"
#include "ui/SheetExport.h"
#include "ui/StairDialog.h"
#include "ui/SteelDialog.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QTableWidget>
#include <QTest>
#include <QTextEdit>
#include <gtest/gtest.h>

using namespace viga::ui;
namespace model = viga::model;
using viga::tests::SteelFloor;

namespace {
void shot(QWidget* widget, const char* name) {
    QApplication::processEvents();
    if (const char* folder = std::getenv("VIGA_SHOTS")) widget->grab().save(QString("%1/%2.png").arg(folder, name));
}
struct Screen {
    MainWindow w{"inexistente"};
    SteelFloor floor;
    Screen() {
        w.confirmDiscard = [] { return true; };
        doc().confirm = [](const QString&) { return true; };
        w.resize(1366, 768);
        w.show();
        EXPECT_TRUE(QTest::qWaitForWindowExposed(&w));
        doc().adopt(floor.p);
        EXPECT_TRUE(doc().analyze());
    }
    Document& doc() { return *w.document(); }
};
void press(QWidget* d, const char* name) {
    auto* b = d->findChild<QPushButton*>(name);
    ASSERT_TRUE(b) << name;
    b->click();
    QTest::qWait(30);
}
}

TEST(CompositeUi, FromTheWindowToSheetsAndTakeoff) {
    Screen s;
    QSet<int> beams;
    for (int id : s.floor.beams) beams << id;
    s.doc().select({}, beams);
    SteelDialog d(&s.doc());
    d.show();
    auto* table = d.findChild<QTableWidget*>("steelTable");
    ASSERT_EQ(table->rowCount(), 4);
    table->selectAll();
    auto* mixed = d.findChild<QCheckBox*>("steelMixed");
    ASSERT_TRUE(mixed);
    EXPECT_FALSE(d.findChild<QLineEdit*>("steelDeck")->isVisible());
    mixed->setChecked(true);
    EXPECT_TRUE(d.findChild<QLineEdit*>("steelDeck")->isVisible());
    EXPECT_FALSE(d.findChild<QLineEdit*>("steelPitch")->isVisible());
    d.findChild<QLineEdit*>("steelStuds")->setText("abc");
    press(&d, "steelApplyRules");
    EXPECT_TRUE(d.findChild<QLabel*>("steelStatus")->text().contains("inteiro"));
    d.findChild<QLineEdit*>("steelStuds")->clear();
    d.findChild<QLineEdit*>("steelDeck")->setText("50");
    EXPECT_TRUE(d.findChild<QLineEdit*>("steelPitch")->isVisible());
    d.findChild<QLineEdit*>("steelCamber")->setText("20");
    press(&d, "steelApplyRules");
    ASSERT_TRUE(s.doc().analyze() || s.doc().solved());
    QTest::qWait(30);
    int composed = 0;
    for (const auto& m : s.doc().steelDesigns())
        if (m.composite) {
            ++composed;
            EXPECT_TRUE(m.ok()) << m.name << " " << (m.failures.empty() ? "" : m.failures.front());
        }
    EXPECT_EQ(composed, 4);
    table->clearSelection(), table->selectRow(1);
    QTest::qWait(30);
    EXPECT_TRUE(d.findChild<StairView*>("steelView")->isVisible());
    EXPECT_TRUE(d.findChild<QTextEdit*>("steelReport")->toPlainText().contains("Grau de interação"));
    shot(&d, "viga_mista");
    // Conectores e costura na lista, na prancha e no memorial.
    const auto takeoff = s.doc().takeoff();
    double studs = 0, wanted = 0;
    int bars = 0, sewn = 0;
    for (const auto& c : takeoff.connections)
        if (c.name.find("Conector pino") != std::string::npos) studs += c.quantity;
    for (const auto& p : takeoff.pieces)
        if (p.owner == viga::concrete::Owner::Mixed) bars += p.quantity;
    for (const auto& m : s.doc().steelDesigns())
        if (m.composite) wanted += m.composite->studs, sewn += m.composite->bars;
    EXPECT_NEAR(studs, wanted, 1e-9);
    EXPECT_EQ(bars, sewn);
    EXPECT_GT(bars, 0);
    const auto sheets = sheetsOf(s.doc());
    const auto found = std::find_if(sheets.begin(), sheets.end(), [](const auto& sheet) { return sheet.title.find("VIGAS MISTAS") != std::string::npos; });
    ASSERT_NE(found, sheets.end());
    if (const char* folder = std::getenv("VIGA_SHOTS")) {
        QImage image(static_cast<int>(found->width * 0.8), static_cast<int>(found->height * 0.8), QImage::Format_RGB32);
        image.fill(Qt::white);
        QPainter p(&image);
        p.setRenderHint(QPainter::Antialiasing);
        paintSheet(p, *found, 4);
        p.end();
        image.save(QString("%1/prancha_mista.png").arg(folder));
    }
    const auto html = reportHtml(s.doc(), {}, 900);
    EXPECT_TRUE(html.contains("Viga mista.") && html.contains("costura"));
    // O orçamento soma a armadura de costura sem quebrar.
    EXPECT_FALSE(takeoffHtml(s.doc().model(), takeoff, s.doc().purchase(), s.doc().cutting(takeoff), false).isEmpty());
    // A flecha na tela é a da viga mista.
    for (const auto& w : s.doc().spatialResults()->spans)
        for (const auto& m : s.doc().steelDesigns())
            if (m.composite && w.elements == m.elements) {
                EXPECT_NEAR(w.deflection, std::max(m.composite->sag, 0.0), 1e-9);
            }
    // Voltar a ser só aço.
    table->selectAll();
    d.findChild<QCheckBox*>("steelMixed")->setChecked(false);
    press(&d, "steelApplyRules");
    for (const auto& m : s.doc().steelDesigns()) EXPECT_FALSE(m.composite);
    s.doc().undoStack()->undo();
    ASSERT_TRUE(s.doc().solved() || s.doc().analyze());
    EXPECT_TRUE(viga::metal::anyComposite(s.doc().model()));
}

TEST(CompositeUi, SuggestionTakesTheSlabIntoAccount) {
    const auto lightest = [](bool mixed) {
        Screen s;
        QSet<int> beams;
        for (int id : s.floor.beams) beams << id;
        if (mixed) {
            viga::metal::Rules rules;
            rules.composite.on = true, rules.composite.deck = 0.05, rules.composite.camber = 0.02;
            EXPECT_TRUE(s.doc().setSteelRules(beams, rules));
            EXPECT_TRUE(s.doc().analyze());
        }
        const auto sizing = s.doc().sizeSteel(beams, Document::Grouping::One);
        EXPECT_TRUE(sizing.error.empty()) << sizing.error;
        EXPECT_TRUE(sizing.settled);
        EXPECT_FALSE(sizing.changes.empty());
        return sizing.changes.front();
    };
    const auto bare = lightest(false), mixed = lightest(true);
    std::cout << "[sugestão] só aço: " << bare.after << ", " << bare.massAfter << " kg; mista: " << mixed.after << ", " << mixed.massAfter << " kg\n";
    ASSERT_FALSE(mixed.after.empty());
    EXPECT_LT(mixed.massAfter, bare.massAfter);
}

TEST(CompositeUi, ShippedExampleOpensAndIsVerified) {
    MainWindow w{"inexistente"};
    w.confirmDiscard = [] { return true; };
    auto& doc = *w.document();
    ASSERT_TRUE(doc.open(VIGA_TESTS_DIR "/integration/exemplo_piso_misto.viga"));
    ASSERT_TRUE(doc.analyze());
    int mixed = 0;
    for (const auto& d : doc.steelDesigns()) {
        EXPECT_TRUE(d.ok()) << d.name << " " << (d.failures.empty() ? d.skipped : d.failures.front());
        mixed += d.composite.has_value();
    }
    EXPECT_EQ(mixed, 4);
    ASSERT_EQ(doc.jointDesigns().size(), 16u);
    for (const auto& d : doc.jointDesigns()) EXPECT_TRUE(d.ok()) << d.name << " " << d.place;
    for (const auto& item : pendingItems(doc)) EXPECT_NE(static_cast<int>(item.level), static_cast<int>(Pending::Level::Fails)) << item.piece.toStdString() << ": " << item.problem.toStdString();
    // Um deck alto demais reprova, e a lista diz por quê.
    auto rules = doc.model().elements().at(doc.steelDesigns().back().elements.front()).steel;
    rules.composite.on = true, rules.composite.deck = 0.074, rules.composite.camber = 0, rules.composite.studs = 4;
    ASSERT_TRUE(doc.setSteelRules({doc.steelDesigns().back().elements.front()}, rules));
    ASSERT_TRUE(doc.solved() || doc.analyze());
    bool told = false;
    for (const auto& item : pendingItems(doc)) told |= item.level == Pending::Level::Fails && item.problem.contains("Viga mista") && item.advice.contains("desligue");
    EXPECT_TRUE(told);
}
