// "Detalhar tudo" (F6): todas as vigas e pilares de uma vez, num passo de desfazer.
#include "ui/MainWindow.h"

#include <QAction>
#include <QMessageBox>
#include <QTest>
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
    void trigger(const char* name) { w.findChild<QAction*>(name)->trigger(); }
    int section(double b, double h) {
        const std::string name = "S " + std::to_string(int(b * 100)) + "x" + std::to_string(int(h * 100));
        EXPECT_TRUE(doc().putSection({0, name, 0, 0, "cm2", "cm4", "rectangle", {b, h}, "cm"}));
        return doc().model().sections().rbegin()->first;
    }
    int bar(model::Point3 a, model::Point3 b, int section, int material = 2) {
        EXPECT_TRUE(doc().addBar(a, b));
        const int id = doc().model().elements().rbegin()->first;
        doc().select({}, {id});
        EXPECT_TRUE(doc().assignToSelection(material, section));
        doc().clearSelection();
        return id;
    }
    // Pórtico de dois vãos e um pavimento, com carga nas vigas.
    void frame() {
        const int column = section(0.2, 0.4), beam = section(0.2, 0.5);
        for (double x : {0.0, 5.0, 10.0}) bar({x, 0, 0}, {x, 0, 3}, column);
        const int left = bar({0, 0, 3}, {5, 0, 3}, beam), right = bar({5, 0, 3}, {10, 0, 3}, beam);
        std::vector<int> base;
        for (const auto& [id, n] : doc().model().nodes())
            if (std::abs(n.y) < 1e-9) base.push_back(id);
        ASSERT_TRUE(doc().setSupport(QSet<int>(base.begin(), base.end()), model::kFixed3d));
        ASSERT_TRUE(doc().addLoadOnBars({0, model::LoadType::Distributed, -20e3}, {left, right}));
    }
    QMessageBox* summary() { return w.findChild<QMessageBox*>("detailAllSummary"); }
};
}

TEST(DetailAllUi, F6DetailsEveryBeamAndColumnInOneUndoStep) {
    Screen s;
    s.frame();
    auto* action = s.w.findChild<QAction*>("actionDetailAll");
    ASSERT_NE(action, nullptr);
    EXPECT_EQ(action->shortcut(), QKeySequence(Qt::Key_F6));
    EXPECT_NE(s.w.findChild<QAction*>("actionVibration")->shortcut(), QKeySequence(Qt::Key_F6));
    ASSERT_TRUE(s.doc().model().details().empty());
    const int steps = s.doc().undoStack()->index();

    QTest::keyClick(&s.w, Qt::Key_F6);  // sem resultados: calcula antes
    ASSERT_TRUE(s.doc().solved());
    ASSERT_EQ(s.doc().model().details().size(), 4u);  // uma viga de dois vãos e três pilares
    EXPECT_EQ(s.doc().designs().size(), 1u);
    EXPECT_EQ(s.doc().columnDesigns().size(), 3u);
    EXPECT_EQ(s.doc().designs().begin()->second.elements.size(), 2u);
    EXPECT_TRUE(s.doc().designs().begin()->second.ok());
    EXPECT_EQ(s.doc().undoStack()->index(), steps + 1);
    ASSERT_NE(s.summary(), nullptr);
    if (const char* folder = std::getenv("VIGA_SHOTS")) {
        s.summary()->grab().save(QString("%1/detail_all_summary.png").arg(folder));
        s.w.grab().save(QString("%1/detail_all_window.png").arg(folder));
    }
    EXPECT_TRUE(s.summary()->text().contains("1 viga(s) e 3 pilar(es)"));
    s.summary()->close();

    // De novo, sem nada novo: não acrescenta passo de desfazer.
    const auto done = s.doc().detailAll();
    ASSERT_TRUE(done.has_value());
    EXPECT_EQ(done->beams + done->columns, 0);
    EXPECT_EQ(done->total, 4);
    EXPECT_EQ(s.doc().undoStack()->index(), steps + 1);

    s.doc().undoStack()->undo();
    EXPECT_TRUE(s.doc().model().details().empty());
}

TEST(DetailAllUi, KeepsAChosenBarUnlessItFailsAndJoinsNewSpans) {
    Screen s;
    s.frame();
    ASSERT_TRUE(s.doc().detailAll().has_value());
    int beam = 0;
    for (const auto& [id, d] : s.doc().model().details())
        if (!d.column) beam = id;
    // Uma bitola escolhida à mão que passa fica como está.
    auto own = s.doc().model().details().at(beam);
    own.params.phiBottom = 0.016;
    ASSERT_TRUE(s.doc().setDetail(own));
    ASSERT_TRUE(s.doc().designs().at(beam).ok());
    auto done = s.doc().detailAll();
    ASSERT_TRUE(done.has_value());
    EXPECT_EQ(done->kept, 1);
    EXPECT_EQ(s.doc().model().details().at(beam).params.phiBottom, 0.016);

    // Um vão novo emendado entra na mesma viga; o pilar novo ganha o seu.
    const int section = s.doc().model().elements().at(own.elements.front()).section;
    const int column = s.doc().model().elements().at(1).section;
    s.bar({10, 0, 3}, {13, 0, 3}, section);
    s.bar({13, 0, 0}, {13, 0, 3}, column);
    std::vector<int> base;
    for (const auto& [id, n] : s.doc().model().nodes())
        if (std::abs(n.y) < 1e-9) base.push_back(id);
    ASSERT_TRUE(s.doc().setSupport(QSet<int>(base.begin(), base.end()), model::kFixed3d));
    done = s.doc().detailAll();
    ASSERT_TRUE(done.has_value());
    EXPECT_EQ(done->extended, 1);
    EXPECT_EQ(done->columns, 1);
    EXPECT_EQ(done->beams, 0);
    EXPECT_EQ(s.doc().model().details().at(beam).elements.size(), 3u);
}

TEST(DetailAllUi, LeavesOutWhatItCannotDetailAndSaysWhy) {
    Screen s;
    s.frame();
    const int section = s.doc().model().elements().at(1).section;
    const int steel = s.bar({0, 0, 3}, {0, 4, 3}, section, 1);      // não é concreto
    const int brace = s.bar({0, 0, 0}, {-3, 0, 3}, section);        // inclinada
    std::vector<int> ends;
    for (const auto& [id, n] : s.doc().model().nodes())
        if (std::abs(n.y) < 1e-9 || n.depth > 1 || n.x < -1) ends.push_back(id);
    ASSERT_TRUE(s.doc().setSupport(QSet<int>(ends.begin(), ends.end()), model::kFixed3d));
    const auto done = s.doc().detailAll();
    ASSERT_TRUE(done.has_value());
    EXPECT_EQ(done->skipped, (std::vector<int>{steel, brace}));
    EXPECT_FALSE(done->why.empty());
    EXPECT_EQ(done->beams, 1);
    EXPECT_EQ(done->columns, 3);
    EXPECT_EQ(s.doc().model().detailOf(steel), 0);
    EXPECT_EQ(s.doc().model().detailOf(brace), 0);
}
