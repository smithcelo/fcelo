// 0.36.0 na tela: bitolas misturadas, nós, pilares que mudam de seção, largura dos pilares e a lista do
// que mudou em projetos antigos.
#include "core/concrete/Node.h"
#include "core/drawing/Sheets.h"
#include "persistence/ProjectSerializer.h"
#include "ui/Changes.h"
#include "ui/ColumnDialog.h"
#include "ui/DetailDialog.h"
#include "ui/MainWindow.h"
#include "ui/NodeDialog.h"
#include "ui/Pending.h"
#include "ui/Report.h"
#include "ui/SheetExport.h"

#include <QAction>
#include <QComboBox>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTextEdit>
#include <QTreeWidget>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>

using namespace viga::ui;
namespace model = viga::model;
namespace concrete = viga::concrete;
namespace persistence = viga::persistence;

namespace {
void shot(QWidget* widget, const char* name) {
    if (const char* folder = std::getenv("VIGA_SHOTS"))
        widget->grab().save(QString("%1/%2.png").arg(folder, name));
}

// Dois andares, quatro pilares de 40 × 40 embaixo e 20 × 40 em cima, e vigas 20 × 50 nos dois pisos.
persistence::Project building() {
    persistence::Project p;
    auto& m = p.model;
    int c25 = 0, beam = 0, low = 0, high = 0;
    EXPECT_FALSE(m.putMaterial({0, "C25", 25e9, "GPa", 0, 25e6, 0, 0.2}, &c25));
    EXPECT_FALSE(m.putSection({0, "V 20x50", 0, 0, "cm2", "cm4", "rectangle", {0.2, 0.5}, "cm"}, &beam));
    EXPECT_FALSE(m.putSection({0, "P 40x40", 0, 0, "cm2", "cm4", "rectangle", {0.4, 0.4}, "cm"}, &low));
    EXPECT_FALSE(m.putSection({0, "P 20x40", 0, 0, "cm2", "cm4", "rectangle", {0.2, 0.4}, "cm"}, &high));
    const double at[4][2] = {{0, 0}, {6, 0}, {6, 5}, {0, 5}};
    for (int floor = 0; floor < 3; ++floor)
        for (const auto& q : at) EXPECT_FALSE(m.addNode3d({q[0], q[1], 3.0 * floor}, false));
    const auto bar = [&](int a, int b, int section) {
        int id = 0;
        EXPECT_FALSE(m.addElement(a, b, &id));
        EXPECT_FALSE(m.assign({id}, c25, section));
        return id;
    };
    for (int i = 1; i <= 4; ++i) {
        EXPECT_FALSE(m.setSupport(i, model::kFixed3d));
        const int a = bar(i, i + 4, low), b = bar(i + 4, i + 8, high);
        EXPECT_FALSE(m.setDetail({0, {a, b}, {}, true}));
    }
    int load = 0;
    for (int floor : {4, 8})
        for (int k = 0; k < 4; ++k) {
            const int id = bar(floor + k + 1, floor + (k + 1) % 4 + 1, beam);
            EXPECT_FALSE(m.setDetail({0, {id}, {}}));
            model::Load q{++load, model::LoadType::Distributed, -22e3};
            q.segments = {{id, 0, m.length(id)}};
            EXPECT_TRUE(m.insertLoad(q));
        }
    return p;
}

struct Screen {
    MainWindow w{"inexistente"};
    QTemporaryDir folder;
    QString path;
    explicit Screen(bool old = false) {
        w.confirmDiscard = [] { return true; };
        doc().confirm = [](const QString&) { return true; };
        w.resize(1400, 850);
        w.show();
        path = folder.filePath("predio.viga");
        QByteArray text = QByteArray::fromStdString(persistence::toJson(building()));
        if (old) {
            const auto from = text.indexOf("\"detailingRules\"");
            EXPECT_GE(from, 0);
            text.remove(from, text.indexOf(',', from) - from + 1);
        }
        QFile file(path);
        EXPECT_TRUE(file.open(QIODevice::WriteOnly));
        file.write(text);
        file.close();
        EXPECT_TRUE(w.openProject(path));
        EXPECT_TRUE(QTest::qWaitForWindowExposed(&w));
    }
    Document& doc() { return *w.document(); }
    int column() {
        for (const auto& [id, d] : doc().model().details())
            if (d.column) return id;
        return 0;
    }
    int beam() {
        for (const auto& [id, d] : doc().model().details())
            if (!d.column) return id;
        return 0;
    }
    void pick(int detail) {
        const auto& e = doc().model().details().at(detail).elements;
        doc().select({}, QSet<int>(e.begin(), e.end()));
        w.findChild<QAction*>("actionDetail")->trigger();
    }
};
}

TEST(NodeUi, BeamDialogMixesDiametersAndDrawsItsNodes) {
    Screen s;
    ASSERT_TRUE(s.doc().analyze());
    s.pick(s.beam());
    auto* dialog = s.w.findChild<DetailDialog*>("detailDialog");
    ASSERT_NE(dialog, nullptr);
    ASSERT_TRUE(dialog->design().errors.empty());
    EXPECT_EQ(dialog->design().holders.size(), 2u);
    // Escolher a bitola abre a segunda, com as vizinhas da tabela.
    auto* second = dialog->findChild<QComboBox*>("detailSecondBottom");
    ASSERT_NE(second, nullptr);
    EXPECT_FALSE(second->isEnabled());
    auto* table = dialog->findChild<QTableWidget*>("optionsBottom");
    int row = -1;
    for (int r = 0; r < table->rowCount(); ++r)
        if (std::abs(table->item(r, 0)->data(Qt::UserRole).toDouble() - 0.0125) < 1e-9 && table->item(r, 0)->data(Qt::UserRole + 1).toDouble() == 0) row = r;
    ASSERT_GE(row, 0);
    emit table->cellClicked(row, 0);
    EXPECT_NEAR(dialog->draft().params.phiBottom, 0.0125, 1e-9);
    EXPECT_TRUE(second->isEnabled());
    ASSERT_EQ(second->count(), 3);  // nenhuma, φ10 e φ16
    second->setCurrentIndex(second->findText(QString::fromUtf8("φ10 mm")));
    emit second->activated(second->currentIndex());
    EXPECT_NEAR(dialog->design().phiBottom, 0.0125, 1e-9);
    EXPECT_NEAR(dialog->design().phiBottom2, 0.010, 1e-9);
    // Não misturar vale para a escolha automática.
    dialog->findChild<QComboBox*>("detailMixed")->setCurrentIndex(0);
    EXPECT_FALSE(dialog->draft().params.mixed);
    EXPECT_EQ(dialog->design().phiTop2, 0);
    // Vibrador e nível do topo.
    auto* vibrator = dialog->findChild<QLineEdit*>("detailVibrator");
    vibrator->setText("45");
    emit vibrator->editingFinished();
    EXPECT_NEAR(dialog->draft().params.vibrator, 0.045, 1e-9);
    auto* drop = dialog->findChild<QLineEdit*>("detailDrop");
    drop->setText("10");
    emit drop->editingFinished();
    EXPECT_NEAR(dialog->draft().params.drop, 0.10, 1e-9);
    const QString report = dialog->findChild<QTextEdit*>("detailReport")->toPlainText();
    EXPECT_TRUE(report.contains(QString::fromUtf8("Ancoragem no pilar"))) << report.toStdString();
    shot(dialog, "detalhe-duas-bitolas");
    // Os nós, com o rascunho ainda não gravado.
    dialog->findChild<QPushButton*>("detailNodes")->click();
    auto* nodes = dialog->findChild<NodeDialog*>("nodeDialog");
    ASSERT_NE(nodes, nullptr);
    EXPECT_EQ(nodes->findChild<QComboBox*>("nodeList")->count(), 2);
    EXPECT_FALSE(nodes->view()->shown().paths.empty());
    const auto first = nodes->view()->shown().paths.size();
    shot(nodes, "no-da-viga");
    nodes->findChild<QComboBox*>("nodeList")->setCurrentIndex(1);
    EXPECT_FALSE(nodes->view()->shown().paths.empty());
    EXPECT_GT(first, 10u);
}

TEST(NodeUi, ColumnWithAnAlignedFaceRecalculatesTheBuilding) {
    Screen s;
    ASSERT_TRUE(s.doc().analyze());
    const int id = s.column();
    const auto before = s.doc().columnDesigns().at(id);
    ASSERT_EQ(before.transitions.size(), 1u);
    s.pick(id);
    auto* dialog = s.w.findChild<ColumnDialog*>("columnDialog");
    ASSERT_NE(dialog, nullptr);
    auto* align = dialog->findChild<QComboBox*>("columnAlignB");
    ASSERT_NE(align, nullptr);
    ASSERT_EQ(align->count(), 3);
    EXPECT_TRUE(align->itemText(1).contains("alinhada"));
    align->setCurrentIndex(2);
    EXPECT_EQ(dialog->draft().alignB, 1);
    EXPECT_TRUE(dialog->findChild<QLabel*>("columnStatus")->text().contains("quando você salvar"));
    dialog->findChild<QPushButton*>("columnSave")->click();
    ASSERT_TRUE(s.doc().solved());
    EXPECT_FALSE(dialog->findChild<QLabel*>("columnStatus")->text().contains("quando você salvar"));
    const auto& after = s.doc().columnDesigns().at(id);
    ASSERT_EQ(after.transitions.size(), 1u);
    EXPECT_NEAR(std::abs(after.transitions[0].shift[0]), 0.10, 1e-9);
    // O momento do desvio apareceu nos esforços.
    double change = 0;
    for (int axis = 0; axis < 2; ++axis) {
        change = std::max(change, std::abs(after.lances[0].direction[static_cast<std::size_t>(axis)].top - before.lances[0].direction[static_cast<std::size_t>(axis)].top));
        change = std::max(change, std::abs(after.lances[1].direction[static_cast<std::size_t>(axis)].base - before.lances[1].direction[static_cast<std::size_t>(axis)].base));
    }
    EXPECT_GT(change, 500);
    dialog->findChild<QPushButton*>("columnPassages")->click();
    auto* nodes = dialog->findChild<NodeDialog*>("nodeDialog");
    ASSERT_NE(nodes, nullptr);
    EXPECT_FALSE(nodes->view()->shown().paths.empty());
    shot(nodes, "passagem-do-pilar");
    shot(dialog, "pilar-que-muda");
    // Desfazer volta ao centralizado, com os esforços de antes.
    dialog->close();
    s.w.findChild<QAction*>("actionUndo")->trigger();
    EXPECT_EQ(s.doc().model().details().at(id).alignB, 0);
}

TEST(NodeUi, ColumnWidthIsAnOptionOfTheAnalysis) {
    Screen s;
    ASSERT_TRUE(s.doc().analyze());
    const int id = s.beam();
    const double axis = s.doc().designs().at(id).stations.front().mdMin;
    auto* action = s.w.findChild<QAction*>("actionColumnWidth");
    ASSERT_NE(action, nullptr);
    EXPECT_FALSE(action->isChecked());
    action->trigger();
    ASSERT_TRUE(s.doc().solved());
    EXPECT_TRUE(s.doc().analysisOptions().rigidJoints);
    EXPECT_GT(s.doc().designs().at(id).stations.front().mdMin, axis);  // menos negativo na face
    EXPECT_TRUE(reportHtml(s.doc(), {}, 700).contains(QString::fromUtf8("Largura dos pilares no cálculo")));
    action->trigger();
    EXPECT_NEAR(s.doc().designs().at(id).stations.front().mdMin, axis, std::abs(axis) * 1e-9);
}

TEST(NodeUi, OldProjectsListWhatChangedOnce) {
    {
        Screen s(true);
        ASSERT_TRUE(s.doc().analyze());
        QTest::qWait(50);
        auto* dialog = s.w.findChild<ChangesDialog*>("changesDialog");
        ASSERT_NE(dialog, nullptr);
        EXPECT_GT(dialog->count(), 0);
        auto* list = dialog->findChild<QTreeWidget*>("changesList");
        EXPECT_EQ(list->topLevelItemCount(), dialog->count());
        shot(dialog, "o-que-mudou");
        const auto changes = changesOf(s.doc());
        // Só as da 0.37.0 para quem já tinha gravado na 0.36.0.
        const auto newer = changesOf(s.doc(), 36);
        EXPECT_LT(newer.size(), changes.size());
        EXPECT_TRUE(std::any_of(newer.begin(), newer.end(), [](const Change& c) { return c.what.contains("Barras de cima mais baixas"); }));
        EXPECT_FALSE(std::any_of(newer.begin(), newer.end(), [](const Change& c) { return c.what.contains("arranque") || c.what.contains("ancora"); }));
        // Os quatro pilares têm barras que param ou arranques na mudança de seção.
        EXPECT_GE(std::count_if(changes.begin(), changes.end(), [](const Change& c) { return c.what.contains("arranque"); }), 4);
        // Dois cliques levam à peça.
        emit list->itemDoubleClicked(list->topLevelItem(0), 0);
        EXPECT_FALSE(s.doc().selectedElements().isEmpty());
        dialog->close();
        // Salvo com as regras de agora, não avisa mais.
        ASSERT_TRUE(s.doc().save(s.path));
        EXPECT_EQ(s.doc().project().rules, persistence::kDetailingRules);
    }
    Screen fresh;
    ASSERT_TRUE(fresh.doc().analyze());
    QTest::qWait(50);
    EXPECT_EQ(fresh.w.findChild<ChangesDialog*>("changesDialog"), nullptr);
    // A lista continua no menu.
    fresh.w.findChild<QAction*>("actionChanges")->trigger();
    EXPECT_NE(fresh.w.findChild<ChangesDialog*>("changesDialog"), nullptr);
}

TEST(NodeUi, SheetsAndReportBringNodesAndPassages) {
    Screen s;
    ASSERT_TRUE(s.doc().analyze());
    const auto sheets = sheetsOf(s.doc());
    const auto holds = [&](const std::string& text) {
        return std::any_of(sheets.begin(), sheets.end(), [&](const auto& sheet) {
            return std::any_of(sheet.drawing.texts.begin(), sheet.drawing.texts.end(), [&](const auto& t) { return t.text.find(text) != std::string::npos; });
        });
    };
    EXPECT_TRUE(std::any_of(sheets.begin(), sheets.end(), [](const auto& sheet) { return sheet.title.find("DETALHES DOS NÓS") == 0; }));
    EXPECT_TRUE(holds("Passagem na cota 3,00 m"));
    EXPECT_TRUE(holds("arranques"));
    // Quem passa por cima no nó e o cortante dele.
    EXPECT_TRUE(holds("As barras de cima passam por baixo das da V"));
    EXPECT_TRUE(holds("As barras de cima passam por cima das da V"));
    EXPECT_TRUE(holds("Cortante no nó (critério do ACI 318)"));
    const QString report = reportHtml(s.doc(), {}, 700);
    EXPECT_TRUE(report.contains("Ancoragem nas pontas"));
    EXPECT_TRUE(report.contains("Cortante nos nós com os pilares"));
    EXPECT_TRUE(report.contains(QString::fromUtf8("Passagens de um lance ao de cima")));
}

TEST(NodeUi, LongTextsInTheListsAreShownWhole) {
    Screen s(true);
    ASSERT_TRUE(s.doc().analyze());
    QTest::qWait(50);
    auto* dialog = s.w.findChild<ChangesDialog*>("changesDialog");
    ASSERT_NE(dialog, nullptr);
    auto* list = dialog->findChild<QTreeWidget*>("changesList");
    ASSERT_GT(list->topLevelItemCount(), 0);
    for (const int width : {980, 640}) {
        dialog->resize(width, 560);
        QTest::qWait(20);
        for (int i = 0; i < list->topLevelItemCount(); ++i) {
            const auto* item = list->topLevelItem(i);
            EXPECT_GE(list->columnWidth(0), list->fontMetrics().horizontalAdvance(item->text(0)));
            for (int c = 1; c < 4; ++c) {
                const int needed = list->fontMetrics().boundingRect(QRect(0, 0, std::max(40, list->columnWidth(c) - 8), 4000), Qt::TextWordWrap, item->text(c)).height();
                EXPECT_GE(list->visualItemRect(item).height(), needed) << width << " " << item->text(c).toStdString();
            }
        }
    }
    shot(dialog, "o-que-mudou");
}

TEST(NodeUi, BeamBarsAreRearrangedToPassBetweenTheColumnBars) {
    // Muitas barras finas por camada na viga, e pilar com barra no meio da face.
    Screen s;
    ASSERT_TRUE(s.doc().analyze());
    int fitted = 0;
    for (int bars : {2, 3, 4}) {
        for (const auto& [id, d] : std::map(s.doc().model().details())) {
            if (!d.column) continue;
            auto next = d;
            next.barsB = bars, next.barsH = bars;
            ASSERT_TRUE(s.doc().setDetail(next));
        }
        ASSERT_TRUE(s.doc().solved());
        for (const auto& [id, d] : s.doc().designs()) {
            const auto& detail = s.doc().model().details().at(id);
            const bool limited = d.most[0] > 0 || d.most[1] > 0;
            fitted += limited;
            for (const auto& check : concrete::checkNodes(s.doc().model(), detail, d, s.doc().columnDesigns()))
                if (limited) EXPECT_TRUE(check.passes) << check.problem;
            if (limited) EXPECT_TRUE(d.ok());
        }
    }
    EXPECT_GT(fitted, 0);
}
