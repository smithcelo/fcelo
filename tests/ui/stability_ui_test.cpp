// Etapas C e D na interface: tipo de análise, flambagem, gerador e molas.
#include "ui/AnalysisDialog.h"
#include "ui/FrameDialog.h"
#include "ui/MainWindow.h"

#include <QAction>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTest>
#include <QTextEdit>
#include <gtest/gtest.h>

using namespace viga::ui;
using viga::solver::AnalysisType;
namespace model = viga::model;

namespace {
struct Screen {
    MainWindow w{"inexistente"};
    Screen() {
        w.confirmDiscard = [] { return true; };
        doc().confirm = [](const QString&) { return true; };
        w.resize(1200, 750);
        w.show();
        EXPECT_TRUE(QTest::qWaitForWindowExposed(&w));
    }
    // Balanço vertical de 4 m com 100 kN de compressão e 5 kN laterais no topo.
    void buildColumn(double vertical = -100e3) {
        doc().addNode(0, 0);
        doc().addNode(0, 4);
        doc().addElement(1, 2);
        doc().select({}, {1});
        EXPECT_TRUE(doc().assignToSelection(1, 1));
        doc().setSupport({1}, model::kFixed);
        doc().addLoad(model::Load{0, model::LoadType::PointForce, vertical}, {0, 4}, {0, 4});
        model::Load side{0, model::LoadType::PointForce, 5e3};
        side.direction = model::LoadDirection::X;
        doc().addLoad(side, {0, 4}, {0, 4});
        doc().clearSelection();
    }
    Document& doc() { return *w.document(); }
    void action(const char* name) { w.findChild<QAction*>(name)->trigger(); }
    void chooseType(AnalysisType type) {
        auto* box = w.findChild<QComboBox*>("analysisType");
        const int index = box->findData(static_cast<int>(type));
        box->setCurrentIndex(index);
        emit box->activated(index);
    }
    QString results() { return w.findChild<QTextEdit*>("results")->toPlainText(); }
    void type(QWidget* parent, const char* name, const QString& value) {
        auto* edit = parent->findChild<QLineEdit*>(name);
        ASSERT_NE(edit, nullptr) << name;
        edit->setText(value);
    }
    static void accept(QDialog* dialog) {
        dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
    }
};
}

TEST(StabilityUi, BucklingViewListsModes) {
    Screen s;
    s.buildColumn();
    s.chooseType(AnalysisType::Buckling);
    s.action("actionAnalyze");
    ASSERT_TRUE(s.doc().results());
    EXPECT_EQ(s.w.canvas()->plot(), Plot::Buckling);
    auto* modes = s.w.findChild<QComboBox*>("bucklingMode");
    ASSERT_GE(modes->count(), 2);
    EXPECT_TRUE(modes->currentText().startsWith("Modo 1: λ = "));
    const auto first = s.w.canvas()->diagram();
    ASSERT_FALSE(first.title.isEmpty());
    EXPECT_TRUE(first.title.first().contains("modo 1 de"));
    modes->setCurrentIndex(1);
    EXPECT_TRUE(s.w.canvas()->diagram().title.first().contains("modo 2 de"));
    EXPECT_NE(s.w.canvas()->diagram().area, first.area);
    EXPECT_TRUE(s.results().contains("Cargas críticas de flambagem"));
    EXPECT_TRUE(s.results().contains("Comprimento de flambagem"));
    // As outras vistas continuam disponíveis, com a análise linear.
    s.action("plotMoment");
    EXPECT_EQ(s.w.canvas()->plot(), Plot::Moment);
}

TEST(StabilityUi, ViewSevenSwitchesAnalysisAndTensionRestoresIt) {
    Screen s;
    s.buildColumn();
    s.action("plotBuckling");
    EXPECT_EQ(s.w.canvas()->plot(), Plot::Buckling);
    EXPECT_EQ(s.doc().analysisOptions().type, AnalysisType::Buckling);

    Screen t;
    t.buildColumn(100e3);  // tração: não há flambagem
    t.action("plotBuckling");
    EXPECT_EQ(t.w.canvas()->plot(), Plot::Structure);
    EXPECT_EQ(t.doc().analysisOptions().type, AnalysisType::Linear);
    t.action("plotMoment");
    EXPECT_EQ(t.w.canvas()->plot(), Plot::Moment);
}

TEST(StabilityUi, ChangingAnalysisRecalculatesAndKeepsView) {
    Screen s;
    s.buildColumn(-1000e3);
    s.action("plotMoment");
    const double linear = -s.doc().results()->minMoment.value + s.doc().results()->maxMoment.value;
    s.action("analysisPDelta");
    EXPECT_EQ(s.w.canvas()->plot(), Plot::Moment);
    ASSERT_TRUE(s.doc().results());
    EXPECT_GT(-s.doc().results()->minMoment.value + s.doc().results()->maxMoment.value, linear);
    EXPECT_EQ(s.w.findChild<QComboBox*>("analysisType")->currentData().toInt(),
              static_cast<int>(AnalysisType::PDelta));
    EXPECT_TRUE(s.results().contains("segunda ordem"));
    EXPECT_TRUE(s.results().contains("Comparação com a análise linear"));
    s.action("analysisLarge");
    ASSERT_TRUE(s.doc().results());
    EXPECT_TRUE(s.results().contains("grandes deslocamentos"));
    s.action("plotDeformed");
    EXPECT_EQ(s.w.canvas()->plot(), Plot::Deformed);
}

TEST(StabilityUi, ImperfectionDialogChangesResults) {
    Screen s;
    s.buildColumn(-1000e3);
    s.chooseType(AnalysisType::PDelta);
    s.action("actionAnalyze");
    const double before = s.doc().results()->displacements.back().u;
    AnalysisDialog dialog(&s.doc());
    s.type(&dialog, "plumbInverse", "5");  // inválido
    Screen::accept(&dialog);
    EXPECT_FALSE(dialog.findChild<QLabel*>("analysisError")->text().isEmpty());
    EXPECT_EQ(s.doc().analysisOptions().plumb, 0);
    s.type(&dialog, "plumbInverse", "200");
    s.type(&dialog, "bowAmplitude", "8");
    Screen::accept(&dialog);
    EXPECT_DOUBLE_EQ(s.doc().analysisOptions().plumb, 0.005);
    EXPECT_DOUBLE_EQ(s.doc().analysisOptions().bow, 0.008);
    EXPECT_FALSE(s.doc().results());
    EXPECT_TRUE(s.doc().isModified());
    s.action("actionAnalyze");
    ASSERT_TRUE(s.doc().results());
    EXPECT_NE(s.doc().results()->displacements.back().u, before);
}

TEST(FrameGeneratorUi, ParsesListsOfSpans) {
    const auto list = FrameDialog::parseList(" 5; 4,5 ;2x3 ");
    ASSERT_TRUE(list);
    EXPECT_EQ(*list, (std::vector<double>{5, 4.5, 3, 3}));
    for (const char* bad : {"", "a", "5;x3", "0x3", "3x", "2x3x4", "1000x1"})
        EXPECT_FALSE(FrameDialog::parseList(bad)) << bad;
}

TEST(FrameGeneratorUi, DialogBuildsFrameAsOneUndoStep) {
    Screen s;
    FrameDialog dialog(&s.doc());
    s.type(&dialog, "frameSpans", "0");
    Screen::accept(&dialog);
    EXPECT_FALSE(dialog.findChild<QLabel*>("frameError")->text().isEmpty());
    EXPECT_TRUE(s.doc().model().nodes().empty());

    s.type(&dialog, "frameSpans", "5; 4");
    s.type(&dialog, "frameHeights", "3x3");
    Screen::accept(&dialog);
    EXPECT_EQ(s.doc().model().nodes().size(), 12u);
    EXPECT_EQ(s.doc().model().elements().size(), 15u);
    s.action("actionSelectColumns");
    EXPECT_EQ(s.doc().selectedElements().size(), 9);
    s.action("actionSelectBeams");
    EXPECT_EQ(s.doc().selectedElements().size(), 6);
    s.action("actionSelectAll");
    EXPECT_EQ(s.doc().selectedElements().size(), 15);
    s.action("actionAnalyze");
    ASSERT_TRUE(s.doc().results());
    EXPECT_TRUE(s.results().contains("Deslocamento lateral por pavimento"));
    s.action("actionUndo");
    EXPECT_TRUE(s.doc().model().nodes().empty());

    // Recusar a substituição mantém a estrutura atual.
    s.doc().addNode(7, 0);
    s.doc().confirm = [](const QString&) { return false; };
    Screen::accept(&dialog);
    EXPECT_EQ(s.doc().model().nodes().size(), 1u);
}

TEST(FrameGeneratorUi, PanelSetsSemiRigidConnection) {
    Screen s;
    s.buildColumn();
    s.doc().select({}, {1});
    EXPECT_EQ(s.w.findChild<QLabel*>("elementKind")->text(), "Pilar");
    auto* spring = s.w.findChild<QLineEdit*>("springStart");
    ASSERT_NE(spring, nullptr);
    EXPECT_EQ(spring->placeholderText(), "rígida");
    spring->setFocus();
    QTest::keyClicks(spring, "20000");
    QTest::keyClick(spring, Qt::Key_Return);
    EXPECT_DOUBLE_EQ(s.doc().model().elements().at(1).springStart, 2e7);
    EXPECT_EQ(s.w.findChild<QLineEdit*>("springStart")->text(), "20000");
    s.action("actionUndo");
    EXPECT_EQ(s.doc().model().elements().at(1).springStart, 0);
}
