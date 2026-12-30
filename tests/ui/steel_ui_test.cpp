// Barras de aço na tela: verificação, dados do travamento, sugestão de perfil, memorial, quantitativo e pendências.
#include "helpers/Building.h"
#include "helpers/Shed.h"
#include "ui/Canvas3D.h"
#include "ui/MainWindow.h"
#include "ui/Pending.h"
#include "ui/Report.h"
#include "ui/ResultsText.h"
#include "ui/SteelDialog.h"
#include "ui/View3D.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTextEdit>
#include <gtest/gtest.h>

using namespace viga::ui;
namespace model = viga::model;
using viga::tests::Shed;

namespace {
void shot(QWidget* widget, const char* name) {
    if (const char* folder = std::getenv("VIGA_SHOTS")) widget->grab().save(QString("%1/%2.png").arg(folder, name));
}
struct Screen {
    MainWindow w{"inexistente"};
    Shed shed;
    Screen() {
        w.confirmDiscard = [] { return true; };
        doc().confirm = [](const QString&) { return true; };
        w.resize(1366, 768);
        w.show();
        EXPECT_TRUE(QTest::qWaitForWindowExposed(&w));
        doc().adopt(shed.build());
    }
    Document& doc() { return *w.document(); }
    SteelDialog* open() {
        w.findChild<QAction*>("actionSteel")->trigger();
        QTest::qWait(10);
        auto* d = w.findChild<SteelDialog*>();
        EXPECT_TRUE(d);
        return d;
    }
};
void press(QWidget* d, const char* name) {
    auto* b = d->findChild<QPushButton*>(name);
    ASSERT_TRUE(b) << name;
    b->click();
    QTest::qWait(20);
}
}

TEST(SteelUi, ShedIsVerifiedOnCalculation) {
    Screen s;
    EXPECT_TRUE(s.doc().steelDesigns().empty()) << "sem cálculo não há esforços";
    ASSERT_TRUE(s.doc().analyze());
    const auto& all = s.doc().steelDesigns();
    // 8 pilares, 8 águas, 21 terças e 4 contraventos.
    EXPECT_EQ(all.size(), 41u);
    for (const auto& d : all) EXPECT_TRUE(d.verified()) << d.name << " " << d.skipped;
    const auto* rafter = s.doc().steelAt(s.shed.rafters[0]);
    ASSERT_TRUE(rafter);
    EXPECT_EQ(rafter->elements.size(), 3u) << "a água inteira, do beiral à cumeeira";
    EXPECT_NEAR(rafter->lb, 2.5 * std::hypot(1, 0.1), 1e-6) << "travada pelas terças";
    EXPECT_NEAR(rafter->lx, 7.5 * std::hypot(1, 0.1), 1e-6);
    const auto* brace = s.doc().steelAt(s.shed.braces[0]);
    ASSERT_TRUE(brace);
    EXPECT_NEAR(brace->lx, std::hypot(5, 6) / 2, 1e-6);
    ASSERT_FALSE(brace->checks.empty());
    for (const auto& c : brace->checks) EXPECT_TRUE(c.name == "Tração" || c.name == "Esbeltez L/r") << c.name;
    // Concreto não entra na lista, nem as barras de aço na de detalhamento.
    const auto takeoff = s.doc().takeoff();
    EXPECT_EQ(takeoff.columns + takeoff.undetailedBeams, 0);
    ASSERT_EQ(takeoff.profiles.size(), 4u);
    double mass = 0;
    for (const auto& p : takeoff.profiles) mass += p.mass;
    EXPECT_NEAR(mass, takeoff.materials.front().mass, 0.01 * mass);
    // A massa por metro é a do nome do perfil.
    for (const auto& p : takeoff.profiles) {
        if (p.name != "W 310 x 38,7") continue;
        EXPECT_NEAR(p.mass / p.length, 38.7, 0.8);
    }
    const auto html = takeoffHtml(s.doc().model(), takeoff, s.doc().purchase(), {}, false);
    EXPECT_TRUE(html.contains("Perfis de aço"));
    EXPECT_TRUE(html.contains("W 150 x 13,0"));
}

TEST(SteelUi, RulesAreTypedStoredAndUndone) {
    Screen s;
    ASSERT_TRUE(s.doc().analyze());
    s.doc().select({}, {s.shed.rafters[0]});
    auto* d = s.open();
    auto* table = d->findChild<QTableWidget*>("steelTable");
    ASSERT_EQ(table->rowCount(), 1) << "abre com as selecionadas no desenho";
    shot(d, "steel_dialog_one");
    const double before = s.doc().steelAt(s.shed.rafters[0])->ratio;
    d->findChild<QLineEdit*>("steelLb")->setText("7,5");
    press(d, "steelApplyRules");
    ASSERT_TRUE(s.doc().solved()) << "não pede novo cálculo";
    EXPECT_NEAR(s.doc().steelAt(s.shed.rafters[0])->lb, 7.5, 1e-9);
    EXPECT_GT(s.doc().steelAt(s.shed.rafters[0])->ratio, before);
    for (int i = 0; i < 3; ++i) EXPECT_NEAR(s.doc().model().elements().at(s.shed.rafters[static_cast<std::size_t>(i)]).steel.lb, 7.5, 1e-9) << "todos os trechos da barra";
    EXPECT_EQ(table->rowCount(), 1);
    d->findChild<QLineEdit*>("steelLb")->setText("abc");
    press(d, "steelApplyRules");
    EXPECT_TRUE(d->findChild<QLabel*>("steelStatus")->text().contains("não é uma medida"));
    s.doc().undoStack()->undo();
    QTest::qWait(20);
    EXPECT_NEAR(s.doc().steelAt(s.shed.rafters[0])->ratio, before, 1e-9);
    // Vão e volta pelo arquivo.
    ASSERT_TRUE(s.doc().setSteelRules({s.shed.rafters[0]}, {0, 3, -1, 0.9, true}));
    const auto saved = viga::persistence::toJson(s.doc().project());
    EXPECT_NE(saved.find("\"19.0\""), std::string::npos) << "versões anteriores não conhecem os perfis";
    const auto back = viga::persistence::fromJson(saved);
    EXPECT_TRUE(back.model == s.doc().model());
    // Copiar e colar leva os dados junto; valores impossíveis são recusados.
    EXPECT_FALSE(s.doc().setSteelRules({s.shed.rafters[0]}, {0, 0, 0, 1.5}));
    EXPECT_FALSE(s.doc().setSteelRules({}, {}));
}

TEST(SteelUi, LightestProfilesHoldAfterRecalculating) {
    Screen s;
    ASSERT_TRUE(s.doc().analyze());
    auto* d = s.open();
    auto* table = d->findChild<QTableWidget*>("steelTable");
    ASSERT_EQ(table->rowCount(), 41);
    shot(d, "steel_dialog");
    const auto untouched = s.doc().model();
    table->clearSelection();
    press(d, "steelSuggest");
    EXPECT_TRUE(s.doc().model() == untouched) << "só sugere";
    shot(d, "steel_suggestion");
    ASSERT_TRUE(d->findChild<QPushButton*>("steelApply")->isEnabled()) << d->findChild<QLabel*>("steelStatus")->text().toStdString();
    press(d, "steelApply");
    ASSERT_TRUE(s.doc().solved());
    for (const auto& x : s.doc().steelDesigns()) EXPECT_TRUE(x.ok()) << x.name << " " << x.section << " " << (x.failures.empty() ? "" : x.failures.front());
    double mass = 0;
    EXPECT_EQ(s.doc().takeoff().profiles.size(), 4u) << "os mesmos quatro grupos de antes";
    for (const auto& p : s.doc().takeoff().profiles) mass += p.mass, std::cout << "[galpão] " << p.name << ": " << p.mass << " kg\n";
    // Um para cada barra gasta menos ou o mesmo.
    double each = 0;
    const auto free = s.doc().sizeSteel({}, Document::Grouping::Each);
    ASSERT_TRUE(free.error.empty()) << free.error;
    for (const auto& c : free.changes) each += c.massAfter;
    EXPECT_LE(each, mass * 1.001);
    std::cout << "[galpão] " << mass << " kg, " << mass / (15 * 15) << " kg/m²\n";
    // Pedir de novo não muda mais nada.
    const auto again = s.doc().sizeSteel({}, Document::Grouping::Alike);
    int moved = 0;
    for (const auto& c : again.changes) moved += c.before != c.after;
    EXPECT_LE(moved, 4) << "os esforços já se acomodaram";
    // Um perfil só para os pilares.
    QSet<int> columns(s.shed.columns.begin(), s.shed.columns.end());
    const auto one = s.doc().sizeSteel(columns, Document::Grouping::One);
    ASSERT_TRUE(one.error.empty()) << one.error;
    EXPECT_TRUE(one.settled);
    for (const auto& c : one.changes) EXPECT_EQ(c.after, one.changes.front().after);
    s.doc().undoStack()->undo();
    EXPECT_TRUE(s.doc().model() == untouched);
}

TEST(SteelUi, SwapPendingReportAndPanel) {
    Screen s;
    auto weak = s.doc().project();
    ASSERT_TRUE(s.doc().analyze());
    // Pilares fracos demais: a lista de pendências diz o que fazer e leva à janela.
    const auto& presets = model::presetSections();
    int light = 0;
    for (std::size_t i = 0; i < presets.size(); ++i)
        if (presets[i].name == "W 150 x 13,0") light = -static_cast<int>(i) - 1;
    ASSERT_TRUE(s.doc().setSteelSection({s.shed.columns[2]}, light));
    ASSERT_TRUE(s.doc().solved());
    EXPECT_FALSE(s.doc().steelAt(s.shed.columns[2])->ok());
    const auto pending = pendingItems(s.doc());
    const auto found = std::find_if(pending.begin(), pending.end(), [&](const Pending& p) { return p.level == Pending::Level::Fails && p.ids.contains(s.shed.columns[2]) && !p.problem.startsWith("Flecha"); });
    ASSERT_NE(found, pending.end());
    EXPECT_FALSE(found->advice.isEmpty());
    s.doc().select({}, {s.shed.columns[2]});
    QTest::qWait(20);
    auto* use = s.w.findChild<QLabel*>("steelPanelUse");
    ASSERT_TRUE(use);
    EXPECT_TRUE(use->text().contains("%") || use->text().contains("vezes")) << use->text().toStdString();
    s.w.findChild<QPushButton*>("steelPanelOpen")->click();
    QTest::qWait(20);
    auto* d = s.w.findChild<SteelDialog*>();
    ASSERT_TRUE(d) << "D numa barra de aço abre a janela do aço";
    EXPECT_TRUE(d->findChild<QTextEdit*>("steelReport")->toPlainText().contains("Compressão"));
    shot(d, "steel_failing");
    d->accept();
    // Memorial, planilha e resultados.
    const auto report = reportHtml(s.doc(), {}, 900);
    EXPECT_TRUE(report.contains("Barras de aço"));
    EXPECT_TRUE(report.contains("Área efetiva"));
    const auto csv = resultsCsv(s.doc());
    EXPECT_TRUE(csv.contains("BARRAS DE AÇO"));
    EXPECT_TRUE(csv.contains("Esforços combinados"));
    // Fator das acidentais menor que o do aço: aviso.
    auto options = s.doc().analysisOptions();
    options.combinations.gammaQ = 1.4;
    s.doc().setAnalysisOptions(options);
    ASSERT_TRUE(s.doc().analyze());
    const auto warned = pendingItems(s.doc());
    EXPECT_TRUE(std::any_of(warned.begin(), warned.end(), [](const Pending& p) { return p.problem.contains("NBR 8800") && p.problem.contains("1,5"); }));
    s.w.findChild<QAction*>("actionView3d")->setChecked(true);
    QTest::qWait(30);
    s.w.resize(1366, 768);
    shot(&s.w, "steel_window");
}

TEST(SteelUi, ConcreteProjectsAreUntouched) {
    viga::tests::Building b;
    b.x = {0, 5}, b.y = {0, 4}, b.floors = 1;
    MainWindow w{"inexistente"};
    auto p = w.document()->project();
    p.model = b.build();
    w.document()->adopt(p);
    ASSERT_TRUE(w.document()->analyze());
    EXPECT_TRUE(w.document()->steelDesigns().empty());
    EXPECT_EQ(viga::persistence::toJson(w.document()->project()).find("\"19.0\""), std::string::npos);
    EXPECT_FALSE(reportHtml(*w.document(), {}, 900).contains("Barras de aço"));
    w.document()->select({}, {1});
    QTest::qWait(10);
    EXPECT_TRUE(w.findChild<QPushButton*>("elementDetailButton"));
}

TEST(SteelUi, ShippedExampleOpensAndIsVerified) {
    MainWindow w{"inexistente"};
    w.confirmDiscard = [] { return true; };
    ASSERT_TRUE(w.document()->open(VIGA_TESTS_DIR "/integration/exemplo_galpao.viga"));
    ASSERT_TRUE(w.document()->analyze());
    ASSERT_EQ(w.document()->steelDesigns().size(), 53u);
    EXPECT_FALSE(w.document()->overload()) << "com o contravento do telhado, os pórticos não tombam juntos de lado";
    for (const auto& d : w.document()->steelDesigns()) EXPECT_TRUE(d.ok()) << d.name << " " << (d.failures.empty() ? d.skipped : d.failures.front());
    ASSERT_EQ(w.document()->jointDesigns().size(), 86u);
    for (const auto& d : w.document()->jointDesigns()) EXPECT_TRUE(d.ok()) << d.name << " " << d.place;
}
