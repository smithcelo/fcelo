#include "ui/MainWindow.h"

#include <QAction>
#include <QTextEdit>
#include <QPlainTextEdit>
#include <QTest>
#include <gtest/gtest.h>

#include <filesystem>

using viga::ui::MainWindow;

namespace {
QString beamFile(const char* name) {
    return QString::fromStdString(std::string(VIGA_TESTS_DIR) + "/beams/" + name + "/" + name + ".viga");
}
}

TEST(ResultsUi, CalculateShowsReactionsAndEditingClearsThem) {
    MainWindow w("inexistente");
    w.show();
    ASSERT_TRUE(w.openProject(beamFile("cantilever_point_load")));
    auto* results = w.findChild<QTextEdit*>("results");
    w.findChild<QAction*>("actionAnalyze")->trigger();
    ASSERT_TRUE(w.document()->results());
    const QString text = results->toPlainText();
    EXPECT_TRUE(text.contains("Reações de apoio"));
    EXPECT_TRUE(text.contains("anti-horário"));
    EXPECT_TRUE(text.contains("60"));
    // Mudar só o snap não invalida o cálculo; mudar o modelo invalida.
    w.document()->setSnap(false, 1);
    EXPECT_TRUE(w.document()->results());
    ASSERT_TRUE(w.document()->moveNode(2, 4));
    EXPECT_FALSE(w.document()->results());
    EXPECT_TRUE(results->toPlainText().contains("O modelo mudou"));
    w.document()->undoStack()->undo();
    EXPECT_FALSE(w.document()->results());
}

TEST(ResultsUi, UnstableModelShowsReasonAndNoResults) {
    MainWindow w("inexistente");
    w.confirmDiscard = [] { return true; };
    w.show();
    ASSERT_TRUE(w.openProject(beamFile("cantilever_point_load")));
    w.document()->setSupport({1}, {});
    w.findChild<QAction*>("actionAnalyze")->trigger();
    EXPECT_FALSE(w.document()->results());
    EXPECT_TRUE(w.findChild<QPlainTextEdit*>("messages")->toPlainText().contains("instável"));
}
