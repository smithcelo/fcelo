// Flambagem, P-Delta e frequências naturais na janela, em estruturas 3D e 2D.
#include "ui/MainWindow.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QPushButton>
#include <QSpinBox>
#include <QTest>
#include <QTextEdit>
#include <gtest/gtest.h>

using namespace viga::ui;

namespace {
struct Window {
    MainWindow w{"inexistente"};
    explicit Window(const char* file) {
        w.confirmDiscard = [] { return true; };
        w.resize(1400, 850);
        w.show();
        EXPECT_TRUE(QTest::qWaitForWindowExposed(&w));
        EXPECT_TRUE(w.openProject(QString(VIGA_TESTS_DIR) + "/integration/" + file));
        QApplication::processEvents();
    }
    void trigger(const char* name) {
        w.findChild<QAction*>(name)->trigger();
        QApplication::processEvents();
    }
    QString results() {
        for (auto* text : w.findChildren<QTextEdit*>())
            if (text->toPlainText().contains("Análise") || text->toPlainText().contains("Frequências"))
                return text->toPlainText();
        return {};
    }
    QComboBox* modes() { return w.findChild<QComboBox*>("bucklingMode"); }
    Canvas3D& view() { return *w.view3d()->canvas(); }
};
}

TEST(Stability3dUi, BucklingModesAreDrawnOnThe3dView) {
    Window s("exemplo_3d.viga");
    ASSERT_TRUE(s.w.spatialView());
    s.trigger("plotBuckling");
    ASSERT_TRUE(s.w.document()->spatialResults());
    ASSERT_FALSE(s.w.document()->spatialResults()->modes.empty());
    EXPECT_TRUE(s.view().showingShape());
    EXPECT_TRUE(s.view().shapeTitle().startsWith("Flambagem, modo 1"));
    EXPECT_TRUE(s.view().animated());
    ASSERT_GT(s.modes()->count(), 0);
    EXPECT_TRUE(s.results().contains("Cargas críticas de flambagem"));
    if (s.modes()->count() > 1) {
        s.modes()->setCurrentIndex(1);
        EXPECT_TRUE(s.view().shapeTitle().startsWith("Flambagem, modo 2"));
    }
    // A animação redesenha; desligada, a imagem fica parada.
    const double before = s.view().phase();
    QTest::qWait(200);
    EXPECT_NE(s.view().phase(), before);
    s.w.findChild<QCheckBox*>("animateMode")->setChecked(false);
    EXPECT_FALSE(s.view().animated());
    s.trigger("plotStructure");
    EXPECT_FALSE(s.view().showingShape());
    EXPECT_FALSE(s.modes()->isVisible());
}

TEST(Stability3dUi, SecondOrderAndGammaZAppearInTheResults) {
    Window s("exemplo_3d.viga");
    s.trigger("analysisPDelta");
    s.trigger("actionAnalyze");
    ASSERT_TRUE(s.w.document()->spatialResults());
    const QString text = s.results();
    EXPECT_TRUE(text.contains("segunda ordem (P-Delta)"));
    EXPECT_TRUE(text.contains("Comparação com a análise linear"));
    EXPECT_TRUE(text.contains("Coeficiente γz"));
    EXPECT_TRUE(text.contains("Deslocamento lateral por pavimento"));
}

TEST(Stability3dUi, NaturalFrequenciesFor3dAndPlaneStructures) {
    for (const char* file : {"exemplo_3d.viga", "exemplo_portico.viga"}) {
        SCOPED_TRACE(file);
        Window s(file);
        s.trigger("actionVibration");
        auto* dialog = s.w.findChild<QDialog*>("vibrationDialog");
        ASSERT_TRUE(dialog);
        dialog->findChild<QSpinBox*>("vibrationModes")->setValue(4);
        dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
        QApplication::processEvents();
        ASSERT_TRUE(s.w.document()->vibration());
        ASSERT_EQ(s.w.document()->vibration()->modes.size(), 4u);
        EXPECT_GT(s.w.document()->vibration()->modes.front().frequency, 0);
        EXPECT_TRUE(s.w.spatialView());
        EXPECT_TRUE(s.view().showingShape());
        EXPECT_EQ(s.modes()->count(), 4);
        EXPECT_TRUE(s.modes()->itemText(0).contains("Hz"));
        EXPECT_TRUE(s.results().contains("Frequências naturais"));
        // Editar o modelo apaga os modos.
        s.w.document()->select({}, {1});
        ASSERT_TRUE(s.w.document()->deleteSelection());
        EXPECT_FALSE(s.w.document()->vibration());
        EXPECT_FALSE(s.view().showingShape());
    }
}

// Regressão: apagar o que está selecionado depois de calcular derrubava o
// painel de propriedades, avisado antes de a seleção ser limpa.
TEST(Stability3dUi, DeletingTheSelectionAfterCalculatingKeepsTheWindowAlive) {
    for (const char* file : {"exemplo_3d.viga", "exemplo_portico.viga"}) {
        SCOPED_TRACE(file);
        Window s(file);
        ASSERT_TRUE(s.w.document()->analyze());
        QApplication::processEvents();
        const auto elements = s.w.document()->model().elements().size();
        s.w.document()->select({}, {1});
        QApplication::processEvents();
        EXPECT_NO_THROW(s.w.document()->deleteSelection());
        QApplication::processEvents();
        EXPECT_LT(s.w.document()->model().elements().size(), elements);
    }
}
