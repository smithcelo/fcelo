// Arquivo > Importar do Robot.
#include "helpers/RobotSample.h"
#include "ui/Document.h"
#include "ui/MainWindow.h"

#include <QAction>
#include <QFile>
#include <QMessageBox>
#include <QTemporaryDir>
#include <gtest/gtest.h>

using namespace viga;

namespace {
QString write(const QTemporaryDir& dir, const QString& name, const tests::Bytes& bytes) {
    QFile f(dir.filePath(name));
    EXPECT_TRUE(f.open(QIODevice::WriteOnly));
    f.write(reinterpret_cast<const char*>(bytes.data()), static_cast<qint64>(bytes.size()));
    return f.fileName();
}
}

TEST(RobotUi, ImportsAsANewProjectAndTellsWhatToCheck) {
    QTemporaryDir dir;
    tests::RobotSample sample;
    sample.columnName = "B R30x40";
    const QString path = write(dir, "prédio.rtd", tests::compound(sample.files()));
    ui::MainWindow w("inexistente");
    QStringList messages;
    QObject::connect(w.document(), &ui::Document::message, &w, [&messages](const QString& t) { messages << t; });
    ASSERT_NE(w.findChild<QAction*>("actionImportRobot"), nullptr);
    ASSERT_TRUE(w.importRobot(path));
    auto& doc = *w.document();
    EXPECT_EQ(doc.model().elements().size(), 63u);
    EXPECT_TRUE(doc.isModified()) << "ainda por salvar";
    EXPECT_TRUE(doc.filePath().isEmpty()) << "Salvar nunca grava por cima do arquivo do Robot";
    EXPECT_TRUE(doc.analysisOptions().selfWeight);
    auto* box = w.findChild<QMessageBox*>("robotSummary");
    ASSERT_NE(box, nullptr);
    EXPECT_TRUE(box->informativeText().contains("36 nós"));
    EXPECT_TRUE(box->informativeText().contains("mede 20 × 30 cm"));
    box->close();
    EXPECT_TRUE(messages.join('\n').contains("P1 = 1, P2 = 2"));
    EXPECT_TRUE(doc.analyze());
    const QString saved = dir.filePath("obra.viga");
    ASSERT_TRUE(doc.save(saved));
    EXPECT_FALSE(doc.isModified());
}

TEST(RobotUi, ARefusedFileKeepsTheCurrentProject) {
    QTemporaryDir dir;
    ui::MainWindow w("inexistente");
    ASSERT_TRUE(w.document()->addNode(1, 0));
    EXPECT_FALSE(w.importRobot(write(dir, "outro.rtd", tests::Bytes(2000, 'x'))));
    EXPECT_EQ(w.document()->model().nodes().size(), 1u);
    auto* box = w.findChild<QMessageBox*>("robotRefused");
    ASSERT_NE(box, nullptr);
    EXPECT_TRUE(box->informativeText().contains("não é do Robot"));
    box->close();
}
