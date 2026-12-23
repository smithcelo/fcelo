#include "audit/Audit.h"
#include "ui/AuditDialog.h"
#include "ui/MainWindow.h"

#include <QAction>
#include <QDockWidget>
#include <QLabel>
#include <QMenuBar>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QToolBar>
#include <gtest/gtest.h>

#include <filesystem>

using viga::ui::AuditDialog;
using viga::ui::MainWindow;

TEST(MainWindowUi, OpensWithExpectedLayout) {
    MainWindow w("inexistente");
    w.show();
    ASSERT_TRUE(QTest::qWaitForWindowExposed(&w));
    ASSERT_NE(w.centralWidget(), nullptr);
    EXPECT_NE(w.centralWidget()->findChild<QWidget*>("drawingArea"), nullptr);
    for (const char* name : {"propertiesDock", "messagesDock"}) {
        auto* dock = w.findChild<QDockWidget*>(name);
        ASSERT_NE(dock, nullptr) << name;
        EXPECT_TRUE(dock->isVisible()) << name;
    }
    EXPECT_NE(w.findChild<QToolBar*>("mainToolBar"), nullptr);
    EXPECT_EQ(w.menuBar()->actions().size(), 6);
}

TEST(MainWindowUi, HasProgramIcon) {
    viga::ui::MainWindow w{"inexistente"};
    const QImage image = w.windowIcon().pixmap(256, 256).toImage();
    ASSERT_FALSE(image.isNull());
    // Ícone do SIGMA: traço ciano embaixo, fundo azul-marinho.
    const QColor line = image.pixelColor(image.width() / 2, image.height() * 72 / 100);
    EXPECT_LT(line.red(), 120);
    EXPECT_GT(line.green(), 140);
    EXPECT_GT(line.blue(), 180);
    const QColor back = image.pixelColor(image.width() / 5, image.height() / 2);
    EXPECT_LT(back.red(), 60);
    EXPECT_GT(back.blue(), back.red());
}

TEST(MainWindowUi, QuitActionClosesWindow) {
    MainWindow w("inexistente");
    w.show();
    auto* quit = w.findChild<QAction*>("actionQuit");
    ASSERT_NE(quit, nullptr);
    quit->trigger();
    EXPECT_FALSE(w.isVisible());
}

TEST(MainWindowUi, AuditActionOpensDialog) {
    MainWindow w("inexistente");
    w.show();
    w.findChild<QAction*>("actionAudit")->trigger();
    bool found = false;
    for (auto* child : w.children())
        if (auto* d = dynamic_cast<AuditDialog*>(child)) found = d->isVisible();
    EXPECT_TRUE(found);
}

TEST(AuditDialogUi, ListsFeaturesFromFile) {
    QTemporaryDir dir;
    const std::filesystem::path path(dir.path().toStdU16String());
    viga::audit::writeJson(path / "feature_status.json",
        {{"features", {{{"id", "F-1"}, {"name", "Exemplo"}, {"status", "PARTIAL"}, {"lastRun", nullptr}}}}});
    AuditDialog d(dir.path());
    auto* table = d.findChild<QTableWidget*>("auditTable");
    ASSERT_EQ(table->rowCount(), 1);
    EXPECT_EQ(table->item(0, 2)->text(), "PARTIAL");
    EXPECT_EQ(table->item(0, 3)->text(), "nunca");
}

TEST(AuditDialogUi, ReportsMissingFiles) {
    AuditDialog d("inexistente");
    auto* summary = d.findChild<QLabel*>("auditSummary");
    EXPECT_TRUE(summary->text().startsWith("Não foi possível ler a auditoria"));
    EXPECT_EQ(d.findChild<QTableWidget*>("auditTable")->rowCount(), 0);
}
