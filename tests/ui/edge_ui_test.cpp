// Refazer só as ligações que não atendem, e os estribos que elas pedem no topo dos pedestais.
#include "ui/Document.h"
#include "ui/MainWindow.h"
#include "ui/Pending.h"

#include <QAction>
#include <QApplication>
#include <gtest/gtest.h>

using namespace viga::ui;
namespace model = viga::model;

namespace {
int failing(const Document& doc) {
    int out = 0;
    for (const auto& d : doc.jointDesigns()) out += !d.ok();
    return out;
}
// Pedestais com os estribos do topo apertados.
int tied(const Document& doc) {
    int out = 0;
    for (const auto& [id, d] : doc.columnDesigns()) out += !d.lances.empty() && d.lances.back().closeTop > 0.149 && d.lances.back().closeSpacing < 0.051;
    return out;
}
// As bases do galpão do exemplo, todas com a mesma barra e com o concreto sozinho ou com os estribos.
int bases(Document& doc, double lug, bool steel) {
    const auto joints = doc.model().joints();
    for (const auto& [id, j] : joints)
        if (j.kind == model::JointKind::Base) {
            auto other = j;
            other.blockSteel = steel, other.lug = lug;
            if (!(other == j)) EXPECT_TRUE(doc.putJoint(other));
        }
    return failing(doc);
}
}

TEST(RedoJoints, OnlyTheOnesThatFailInOneStep) {
    MainWindow w{"inexistente"};
    w.confirmDiscard = [] { return true; };
    auto& doc = *w.document();
    doc.confirm = [](const QString&) { return true; };
    ASSERT_TRUE(doc.open(QString(VIGA_TESTS_DIR "/integration/exemplo_galpao_aco.viga")));
    ASSERT_TRUE(doc.analyze());
    ASSERT_EQ(failing(doc), 0);
    // Com os estribos, a barra de 50 mm basta, e os dez pedestais se ajustam sem calcular de novo.
    EXPECT_EQ(bases(doc, 0.05, true), 0);
    EXPECT_EQ(tied(doc), 10);
    ASSERT_GT(bases(doc, 0.05, false), 0) << "só o concreto, a borda não segura";
    EXPECT_EQ(tied(doc), 0) << "sem a ligação pedir, o pedestal volta ao espaçamento comum";
    bool told = false;
    for (const auto& item : pendingItems(doc)) told = told || item.advice.contains("Refazer ligações que não atendem");
    EXPECT_TRUE(told);
    const auto was = doc.model().joints();
    const int steps = doc.undoStack()->index();
    auto* command = w.findChild<QAction*>("actionRedoJoints");
    ASSERT_TRUE(command);
    command->trigger();
    EXPECT_EQ(failing(doc), 0);
    EXPECT_EQ(doc.undoStack()->index(), steps + 1);
    int changed = 0;
    ASSERT_EQ(doc.model().joints().size(), was.size());
    for (const auto& [id, j] : doc.model().joints())
        if (!(j == was.at(id))) {
            ++changed;
            EXPECT_EQ(j.kind, model::JointKind::Base);
            EXPECT_TRUE(j.node == was.at(id).node && j.bar == was.at(id).bar);
        }
    EXPECT_GT(changed, 0);
    // De novo: nada a refazer, e nada muda.
    QString said;
    QObject::connect(&doc, &Document::message, [&](const QString& text) { said = text; });
    command->trigger();
    EXPECT_TRUE(said.contains("nada a refazer")) << said.toStdString();
    EXPECT_EQ(doc.undoStack()->index(), steps + 1);
    doc.undoStack()->undo();
    EXPECT_TRUE(doc.model().joints() == was);
    EXPECT_EQ(tied(doc), 0);
}

TEST(RedoJoints, StoppingChangesNothing) {
    Document doc;
    doc.confirm = [](const QString&) { return true; };
    ASSERT_TRUE(doc.open(QString(VIGA_TESTS_DIR "/integration/exemplo_galpao_aco.viga")));
    ASSERT_TRUE(doc.analyze());
    ASSERT_GT(bases(doc, 0.05, false), 0);
    const auto was = doc.model();
    EXPECT_EQ(doc.redoJoints([](int, int) { return false; }), 0);
    EXPECT_TRUE(doc.model() == was);
}

// A bitola que falta: os estribos do pedestal engrossam sozinhos, ou o pilar diz qual usar se ela foi escolhida à mão.
TEST(RedoJoints, ThickerTiesWhenTheForceAsks) {
    Document doc;
    doc.confirm = [](const QString&) { return true; };
    ASSERT_TRUE(doc.open(QString(VIGA_TESTS_DIR "/integration/exemplo_galpao_aco.viga")));
    auto project = doc.project();
    // O vento quatro vezes maior só para as bases pedirem mais estribo.
    for (const auto& [id, load] : std::map<int, model::Load>(project.model.loads()))
        if (model::isWind(load.action)) {
            auto more = load;
            more.value *= 4;
            if (more.valueEnd) *more.valueEnd *= 4;
            ASSERT_FALSE(project.model.changeLoad(more));
        }
    doc.adopt(project);
    ASSERT_TRUE(doc.analyze());
    bases(doc, 0.05, true);
    double most = 0;
    for (const auto& d : doc.jointDesigns()) most = std::max(most, d.ties);
    ASSERT_GT(most, 3 * 2 * 0.196e-4) << "o caso precisa de mais do que φ5";
    bool thicker = false;
    for (const auto& [id, d] : doc.columnDesigns()) thicker = thicker || (!d.lances.empty() && d.lances.back().closeTop > 0.149 && d.lances.back().phiStirrup > 0.0051);
    EXPECT_TRUE(thicker);
}
