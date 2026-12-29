// Janelas da 0.26.0: sugestão de seções, padronização, solo elástico e armadura dupla.
#include "core/materials/Presets.h"
#include "ui/DetailDialog.h"
#include "ui/FootingDialog.h"
#include "ui/MainWindow.h"
#include "ui/Report.h"
#include "ui/SizingDialog.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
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
    void act(const char* name) {
        auto* found = w.findChild<QAction*>(name);
        ASSERT_NE(found, nullptr) << name;
        found->trigger();
        QApplication::processEvents();
    }
    // Prédio de dois vãos por um, dois pisos, com lajes: vigas 15x60 e pilares 30x60.
    void building() {
        auto next = doc().model();
        const auto shape = [&](double b, double h) { return viga::sizing::sectionFor(next, {b, h}); };
        const int c25 = [&] {
            for (std::size_t i = 0; i < model::presetMaterials().size(); ++i)
                if (model::presetMaterials()[i].name.find("C25") != std::string::npos)
                    return Document::adoptMaterial(next, -static_cast<int>(i) - 1);
            return 0;
        }();
        const int beam = shape(0.15, 0.60), column = shape(0.30, 0.60);
        const auto node = [&](int i, int j, int k) {
            const model::Point3 p{5.0 * i, 4.0 * j, 3.0 * k};
            if (const auto found = next.nodeAtPoint(p)) return *found;
            int id = 0;
            EXPECT_FALSE(next.addNode3d(p, false, &id));
            return id;
        };
        const auto bar = [&](int a, int b, int section) {
            int id = 0;
            EXPECT_FALSE(next.addElement(a, b, &id));
            EXPECT_FALSE(next.assign({id}, c25, section));
        };
        for (int k = 0; k < 2; ++k)
            for (int j = 0; j < 2; ++j)
                for (int i = 0; i < 3; ++i) {
                    const int low = node(i, j, k), high = node(i, j, k + 1);
                    bar(low, high, column);
                    if (k == 0) EXPECT_FALSE(next.setSupport(low, model::kFixed3d));
                }
        for (int k = 1; k <= 2; ++k) {
            for (int j = 0; j < 2; ++j)
                for (int i = 0; i < 2; ++i) {
                    const int a = node(i, j, k), b = node(i + 1, j, k);
                    bar(a, b, beam);
                }
            for (int i = 0; i < 3; ++i) {
                const int a = node(i, 0, k), b = node(i, 1, k);
                bar(a, b, beam);
            }
        }
        doc().restore(next);
        model::Slab slab;
        slab.material = c25, slab.thickness = 0.10, slab.live = 2e3;
        EXPECT_TRUE(doc().createSlabs(slab));
    }
};
}

TEST(SizingUi, SuggestsAppliesAndRecalculates) {
    Screen s;
    s.building();
    ASSERT_TRUE(s.doc().analyze());
    s.act("actionSizing");
    auto* dialog = s.w.findChild<SizingDialog*>();
    ASSERT_NE(dialog, nullptr);
    auto* table = dialog->findChild<QTableWidget*>("sizingTable");
    auto* apply = dialog->findChild<QPushButton*>("sizingApply");
    EXPECT_FALSE(apply->isEnabled());
    const auto before = s.doc().model();
    dialog->findChild<QPushButton*>("sizingRun")->click();
    // Por piso: duas vigas de dois vãos em X e três em Y.
    ASSERT_EQ(table->rowCount(), 10);
    EXPECT_TRUE(s.doc().model() == before) << "sugerir não altera o projeto";
    ASSERT_TRUE(apply->isEnabled());
    for (const auto& member : dialog->members()) {
        EXPECT_DOUBLE_EQ(member.current.b, 0.15);
        for (const auto& trial : member.trials) EXPECT_DOUBLE_EQ(trial.shape.b, 0.15);  // mantém a largura
    }
    shot(dialog, "sugerir-vigas");
    // Um tipo só: todas as escolhas iguais.
    dialog->findChild<QComboBox*>("sizingTypes")->setCurrentIndex(1);
    std::set<QString> kinds;
    for (int r = 0; r < table->rowCount(); ++r)
        kinds.insert(qobject_cast<QComboBox*>(table->cellWidget(r, 5))->currentText().section(QString::fromUtf8(" ·"), 0, 0));
    EXPECT_EQ(kinds.size(), 1u);
    apply->click();
    EXPECT_TRUE(s.doc().solved());
    std::set<int> sections;
    for (const auto& [id, e] : s.doc().model().elements())
        if (s.doc().model().level(id)) sections.insert(e.section);
    EXPECT_EQ(sections.size(), 1u);
    // Mais baixas que os 60 de antes, detalhadas, e a janela diz a verdade sobre elas.
    EXPECT_LT(s.doc().model().sections().at(*sections.begin()).dimensions.back(), 0.60);
    EXPECT_EQ(s.doc().designs().size(), 10u);
    int failing = 0;
    for (const auto& [id, d] : s.doc().designs()) failing += !d.ok();
    const auto text = dialog->findChild<QLabel*>("sizingStatus")->text();
    EXPECT_EQ(failing == 0, text.contains("todas atendem")) << text.toStdString();
    // Tudo num passo só de desfazer.
    s.doc().undoStack()->undo();
    EXPECT_TRUE(s.doc().model() == before);
}

TEST(SizingUi, ColumnsAndFootingsInFewTypes) {
    Screen s;
    s.building();
    ASSERT_TRUE(s.doc().analyze());
    s.act("actionSizing");
    auto* dialog = s.w.findChild<SizingDialog*>();
    ASSERT_NE(dialog, nullptr);
    auto* table = dialog->findChild<QTableWidget*>("sizingTable");
    dialog->findChild<QComboBox*>("sizingKind")->setCurrentIndex(SizingDialog::Columns);
    dialog->findChild<QPushButton*>("sizingRun")->click();
    ASSERT_EQ(table->rowCount(), 6);
    shot(dialog, "sugerir-pilares");
    dialog->findChild<QComboBox*>("sizingTypes")->setCurrentIndex(2);
    dialog->findChild<QPushButton*>("sizingApply")->click();
    std::set<int> sections;
    for (const auto& [id, e] : s.doc().model().elements())
        if (s.doc().model().vertical(id)) sections.insert(e.section);
    EXPECT_LE(sections.size(), 2u);
    EXPECT_EQ(s.doc().columnDesigns().size(), 6u);

    // Sapatas: seis, em um tamanho só.
    model::Footing data;
    data.material = s.doc().model().elements().begin()->second.material;
    data.soil = 200e3;
    ASSERT_EQ(s.doc().createFootings(data), 6);
    dialog->findChild<QComboBox*>("sizingKind")->setCurrentIndex(SizingDialog::Footings);
    dialog->findChild<QComboBox*>("sizingTypes")->setCurrentIndex(1);
    dialog->findChild<QPushButton*>("sizingRun")->click();
    ASSERT_EQ(table->rowCount(), 6);
    shot(dialog, "padronizar-sapatas");
    dialog->findChild<QPushButton*>("sizingApply")->click();
    std::set<std::tuple<double, double, double>> sizes;
    for (const auto& [id, f] : s.doc().model().footings()) {
        sizes.insert({std::max(f.a, f.b), std::min(f.a, f.b), f.h});
        EXPECT_TRUE(s.doc().footingDesigns().at(id).ok());
    }
    EXPECT_EQ(sizes.size(), 1u);
}

TEST(SizingUi, ElasticSoilKeepsTheAnalysisAndShowsSettlements) {
    Screen s;
    s.building();
    // Projeto novo ignora o solo: o botão de Considerações é que libera o kv.
    s.w.findChild<QCheckBox*>("considerSoil")->click();
    ASSERT_TRUE(s.doc().analysisOptions().soil);
    ASSERT_TRUE(s.doc().analyze());
    s.act("actionFootings");
    auto* dialog = s.w.findChild<FootingDialog*>();
    ASSERT_NE(dialog, nullptr);
    dialog->findChild<QPushButton*>("footingEstimate")->click();
    EXPECT_EQ(dialog->findChild<QLineEdit*>("footingSubgrade")->text(), "24000");
    dialog->findChild<QPushButton*>("footingCreate")->click();
    ASSERT_EQ(s.doc().model().footings().size(), 6u);
    // Criadas, com a estrutura já calculada sobre as molas.
    ASSERT_TRUE(s.doc().solved());
    const auto& r = *s.doc().spatialResults();
    double largest = 0;
    for (const auto& [id, f] : s.doc().model().footings()) {
        EXPECT_DOUBLE_EQ(f.subgrade, 24e6);
        const auto& d = s.doc().footingDesigns().at(id);
        EXPECT_TRUE(d.ok()) << (d.failures.empty() ? "" : d.failures.front());
        EXPECT_GT(d.settlement, 1e-3);
        largest = std::max(largest, d.settlement);
        for (const auto& moved : r.displacements)
            if (moved.node == f.node) EXPECT_LT(moved.value[2], -1e-3);
    }
    EXPECT_LT(largest, 0.02);
    dialog->select(1);
    EXPECT_TRUE(dialog->findChild<QTextEdit*>("footingReport")->toPlainText().contains("Recalque"));
    shot(dialog, "sapatas-recalque");
    EXPECT_TRUE(reportHtml(s.doc(), {}, 700).contains(QString::fromUtf8("Maior recalque diferencial")));
    // Mudar o solo recalcula na hora; um desfazer volta tudo.
    s.doc().changeFootings({1}, [](model::Footing& f) { f.subgrade = 0; });
    EXPECT_TRUE(s.doc().solved());
    EXPECT_TRUE(s.doc().footingDesigns().at(1).settlements.empty());
}

TEST(SizingUi, DoubleAndSuspensionSteelAreShown) {
    Screen s;
    // Principal de 6 m entre pilares e secundária apoiada no meio.
    auto next = s.doc().model();
    int c25 = 0;
    for (const auto& item : model::presetMaterials())
        if (item.name.find("C25") != std::string::npos) ASSERT_FALSE(next.putMaterial(item, &c25));
    const int main = viga::sizing::sectionFor(next, {0.20, 0.50}), other = viga::sizing::sectionFor(next, {0.15, 0.40});
    for (const model::Point3 p : {model::Point3{0, 0, 3}, {3, 0, 3}, {6, 0, 3}, {3, 5, 3}}) ASSERT_FALSE(next.addNode3d(p, false));
    ASSERT_FALSE(next.addElement(1, 2));
    ASSERT_FALSE(next.addElement(2, 3));
    ASSERT_FALSE(next.addElement(2, 4));
    ASSERT_FALSE(next.assign({1, 2}, c25, main));
    ASSERT_FALSE(next.assign({3}, c25, other));
    for (int node : {1, 3, 4}) ASSERT_FALSE(next.setSupport(node, model::kPinned3d));
    ASSERT_FALSE(next.setSupport(1, model::Support{true, true, false, true, true, true}));
    ASSERT_FALSE(next.setReleases(3, model::kReleaseMoment, model::kReleaseMoment));
    s.doc().restore(next);
    model::Load load{0, model::LoadType::Distributed, -30e3};
    ASSERT_TRUE(s.doc().addLoadOnBars(load, {1, 2, 3}));
    ASSERT_TRUE(s.doc().analyze());
    s.doc().select({}, {1, 2});
    s.act("actionDetail");
    auto* dialog = s.w.findChild<DetailDialog*>();
    ASSERT_NE(dialog, nullptr);
    const auto& d = dialog->design();
    ASSERT_TRUE(d.errors.empty()) << d.errors.front();
    EXPECT_TRUE(d.doubled());
    ASSERT_EQ(d.hangings.size(), 1u);
    const auto report = dialog->findChild<QTextEdit*>("detailReport")->toPlainText();
    EXPECT_TRUE(report.contains(QString::fromUtf8("Armadura de suspensão")));
    EXPECT_TRUE(report.contains("Armadura dupla"));
    shot(dialog, "detalhe-dupla-suspensao");
    // Sem permitir a dupla, a viga não atende.
    dialog->findChild<QComboBox*>("detailDouble")->setCurrentIndex(0);
    EXPECT_FALSE(dialog->design().ok());
    EXPECT_FALSE(dialog->design().doubled());
}
