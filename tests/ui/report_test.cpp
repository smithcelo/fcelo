// Memorial de cálculo em PDF e resultados em CSV: conteúdo conferido com os
// próprios resultados, sem mudar o projeto.
#include "ui/MainWindow.h"
#include "ui/Report.h"

#include <QFile>
#include <QMessageBox>
#include <QTemporaryDir>
#include <QTest>
#include <QTextDocument>
#include <gtest/gtest.h>

#include <cstdlib>

using namespace viga::ui;

namespace model = viga::model;

namespace {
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
    void bar(model::Point3 a, model::Point3 b, int section) {
        EXPECT_TRUE(doc().addBar(a, b));
        const int id = doc().model().elements().rbegin()->first;
        doc().select({}, {id});
        EXPECT_TRUE(doc().assignToSelection(2, section));
        doc().clearSelection();
    }
    int section(double b, double h) {
        const std::string name = "S " + std::to_string(int(b * 100)) + "x" + std::to_string(int(h * 100));
        EXPECT_TRUE(doc().putSection({0, name, 0, 0, "cm2", "cm4", "rectangle", {b, h}, "cm"}));
        return doc().model().sections().rbegin()->first;
    }
    // Um vão de 4 x 3 m com pilares, lajes, um pilar e uma viga detalhados.
    void floor() {
        const int column = section(0.2, 0.4), beam = section(0.15, 0.4);
        for (double x : {0.0, 4.0})
            for (double y : {0.0, 3.0}) bar({x, y, 0}, {x, y, 3}, column);
        for (double y : {0.0, 3.0}) bar({0, y, 3}, {4, y, 3}, beam);
        for (double x : {0.0, 4.0}) bar({x, 0, 3}, {x, 3, 3}, beam);
        std::vector<int> base;
        for (const auto& [id, n] : doc().model().nodes())
            if (std::abs(n.y) < 1e-9) base.push_back(id);
        EXPECT_TRUE(doc().setSupport(QSet<int>(base.begin(), base.end()), model::kFixed3d));
        ASSERT_TRUE(doc().createSlabs({0, {}, 2}));
        ASSERT_TRUE(doc().analyze());
        ASSERT_TRUE(doc().setDetail({0, {5}, {}}));
        viga::concrete::BeamDetail post{0, {1}, {}};
        post.column = true;
        ASSERT_TRUE(doc().setDetail(post));
    }
};
}

TEST(Report, MemorialHasEveryPartAndThePdfIsWritten) {
    Screen s;
    s.floor();
    const auto figures = reportFigures(s.doc());
    ASSERT_GE(figures.size(), 4u);
    for (const auto& f : figures) EXPECT_FALSE(f.image.isNull());
    QTextDocument text;
    text.setHtml(reportHtml(s.doc(), figures, 600));
    const QString plain = text.toPlainText();
    for (const char* part : {"Memorial de cálculo", "Critérios", "Materiais e seções", "Geometria", "Cargas",
                             "Resultados da análise", "Vigas e pilares", "Viga V1", "Pilar P1", "Lajes", "L1",
                             "Quantitativo de materiais", "Limitações", "NBR 6118"})
        EXPECT_TRUE(plain.contains(QString::fromUtf8(part))) << part;

    QTemporaryDir folder;
    const auto before = s.doc().model();
    const QString path = folder.filePath("memorial");
    ASSERT_TRUE(s.w.exportReport(path));
    QFile file(path + ".pdf");
    ASSERT_TRUE(file.open(QIODevice::ReadOnly));
    const QByteArray bytes = file.readAll();
    EXPECT_TRUE(bytes.startsWith("%PDF"));
    EXPECT_GT(bytes.size(), 20000);
    EXPECT_TRUE(s.doc().model() == before);
    if (const char* shots = std::getenv("VIGA_SHOTS"))
        QFile::copy(path + ".pdf", QString("%1/memorial.pdf").arg(shots));
}

TEST(Report, CsvCarriesReactionsEffortsAndSteel) {
    Screen s;
    s.floor();
    QTemporaryDir folder;
    ASSERT_TRUE(s.w.exportCsv(folder.filePath("dados.csv")));
    QFile file(folder.filePath("dados.csv"));
    ASSERT_TRUE(file.open(QIODevice::ReadOnly));
    const QByteArray bytes = file.readAll();
    EXPECT_TRUE(bytes.startsWith("\xEF\xBB\xBF"));
    const QString text = QString::fromUtf8(bytes);
    for (const char* part : {"REAÇÕES DE APOIO", "DESLOCAMENTOS DOS NÓS", "ESFORÇOS NAS BARRAS",
                             "ARMADURAS DAS VIGAS", "ARMADURAS DOS PILARES", "ARMADURAS DAS LAJES", "AÇO POR BITOLA"})
        EXPECT_TRUE(text.contains(QString::fromUtf8(part))) << part;
    // As reações verticais do arquivo somam o peso total (vírgula decimal).
    const auto lines = text.split("\r\n");
    double vertical = 0, expected = 0;
    bool inside = false;
    for (const QString& line : lines) {
        if (line.startsWith(QString::fromUtf8("REAÇÕES"))) { inside = true; continue; }
        if (inside && line.isEmpty()) break;
        if (inside && line.startsWith('N') && !line.startsWith(QString::fromUtf8("Nó")))
            vertical += line.split(';').at(3).split(' ').first().replace(',', '.').toDouble();
    }
    for (const auto& r : s.doc().spatialResults()->reactions) expected += r.value[2] / 1000;
    EXPECT_GT(expected, 50);
    EXPECT_NEAR(vertical, expected, 0.01);
}

TEST(Report, RefusesWithoutResults) {
    Screen s;
    QTemporaryDir folder;
    EXPECT_FALSE(s.w.exportCsv(folder.filePath("nada.csv")));
    EXPECT_FALSE(QFile::exists(folder.filePath("nada.csv")));
    EXPECT_NE(s.w.findChild<QMessageBox*>("exportRefused"), nullptr);
}
