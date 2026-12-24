// Ligações viga-pilar e torção de compatibilidade nos menus e no detalhamento.
#include "ui/DetailDialog.h"
#include "ui/MainWindow.h"
#include "core/materials/Presets.h"
#include "persistence/ProjectSerializer.h"

#include <QAction>
#include <QInputDialog>
#include <QMessageBox>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTest>
#include <QTextEdit>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>

using namespace viga::ui;
namespace model = viga::model;
namespace concrete = viga::concrete;

namespace {
void shot(QWidget* widget, const char* name) {
    if (const char* folder = std::getenv("VIGA_SHOTS"))
        widget->grab().save(QString("%1/%2.png").arg(folder, name));
}

// Piso com vigas de 14 cm: a secundária (barra 11) torce a principal (5 e 6). Em balanço,
// a principal precisa da torção para o equilíbrio.
model::StructuralModel floor(bool cantilever) {
    model::StructuralModel m;
    int c25 = 0, beam = 0, column = 0;
    for (const auto& item : model::presetMaterials())
        if (item.name.find("C25") != std::string::npos) EXPECT_FALSE(m.putMaterial(item, &c25));
    EXPECT_FALSE(m.putSection({0, "V", 0, 0, "cm2", "cm4", "rectangle", {0.14, 0.5}, "cm"}, &beam));
    EXPECT_FALSE(m.putSection({0, "P", 0, 0, "cm2", "cm4", "rectangle", {0.4, 0.4}, "cm"}, &column));
    std::vector<model::Point3> at{{0, 0, 0}, {6, 0, 0}, {0, 5, 0}, {6, 5, 0}, {0, 0, 3},
                                  {6, 0, 3}, {0, 5, 3}, {6, 5, 3}, {3, 0, 3}, {3, 5, 3}};
    if (cantilever) at.push_back({3, 1.5, 3});
    for (const auto& p : at) EXPECT_FALSE(m.addNode3d(p, false));
    const auto bar = [&](int a, int b, int section) {
        int id = 0;
        EXPECT_FALSE(m.addElement(a, b, &id));
        EXPECT_FALSE(m.assign({id}, c25, section));
        return id;
    };
    for (int i = 1; i <= 4; ++i) {
        bar(i, i + 4, column);
        EXPECT_FALSE(m.setSupport(i, model::kFixed3d));
    }
    bar(5, 9, beam), bar(9, 6, beam), bar(7, 10, beam), bar(10, 8, beam), bar(5, 7, beam), bar(6, 8, beam);
    const int secondary = bar(9, cantilever ? 11 : 10, beam);
    model::Load q{1, model::LoadType::Distributed, -45e3};
    q.segments = {{secondary, 0, m.length(secondary)}};
    EXPECT_TRUE(m.insertLoad(q));
    return m;
}

struct Screen {
    MainWindow w{"inexistente"};
    QStringList messages;
    explicit Screen(const model::StructuralModel& m) {
        w.confirmDiscard = [] { return true; };
        doc().confirm = [](const QString&) { return true; };
        w.resize(1400, 850);
        w.show();
        QObject::connect(&doc(), &Document::message, &w, [this](const QString& text) { messages << text; });
        QTemporaryDir folder;
        viga::persistence::Project project;
        project.model = m;
        const std::string file = folder.filePath("piso.viga").toStdString();
        viga::persistence::save(file, project);
        EXPECT_TRUE(w.openProject(QString::fromStdString(file)));
    }
    ~Screen() { w.close(); }
    Document& doc() { return *w.document(); }
    void action(const char* name) {
        auto* a = w.findChild<QAction*>(name);
        ASSERT_NE(a, nullptr) << name;
        a->trigger();
    }
};
}

TEST(JointsUi, MenuSoftensJointsAndRecalculates) {
    Screen s(floor(false));
    ASSERT_TRUE(s.doc().analyze());
    s.action("actionJoints");
    auto* dialog = s.w.findChild<QInputDialog*>("jointsDialog");
    ASSERT_NE(dialog, nullptr);
    EXPECT_EQ(dialog->textValue(), QString::fromUtf8("Rígidas (padrão)"));
    EXPECT_TRUE(dialog->labelText().contains(QString::fromUtf8("não fixa esse número")));
    shot(dialog, "ligacoes");
    dialog->setTextValue(dialog->comboBoxItems().last());
    dialog->accept();
    EXPECT_EQ(s.doc().analysisOptions().jointReduction, 4);
    ASSERT_TRUE(s.doc().solved());  // recalculou sozinho
    const auto& notes = s.doc().spatialResults()->notes;
    EXPECT_TRUE(std::any_of(notes.begin(), notes.end(),
                            [](const std::string& t) { return t.find("flexibilizad") != std::string::npos; }));
}

TEST(JointsUi, TorsionDialogReducesOnlyWhenEquilibriumAllows) {
    Screen s(floor(false));
    ASSERT_TRUE(s.doc().analyze());
    s.action("actionReduceTorsion");
    auto* box = s.w.findChild<QMessageBox*>("torsionReduction");
    ASSERT_NE(box, nullptr);
    ASSERT_NE(box->button(QMessageBox::Yes), nullptr);
    shot(box, "torcao-reduzir");
    box->button(QMessageBox::Yes)->click();
    EXPECT_NEAR(s.doc().analysisOptions().torsionStiffness, 0.15, 1e-12);
    EXPECT_TRUE(s.doc().solved());
    // Já em 15%, resta desprezar; depois disso, só informa.
    QTest::qWait(1);
    s.action("actionReduceTorsion");
    box = s.w.findChild<QMessageBox*>("torsionReduction");
    ASSERT_NE(box, nullptr);
    EXPECT_EQ(box->button(QMessageBox::Yes), nullptr);
    ASSERT_NE(box->button(QMessageBox::Ignore), nullptr);
    shot(box, "torcao-desprezar");
    box->button(QMessageBox::Ignore)->click();
    EXPECT_NEAR(s.doc().analysisOptions().torsionStiffness, 0.01, 1e-12);
    QTest::qWait(1);
    s.action("actionReduceTorsion");
    box = s.w.findChild<QMessageBox*>("torsionReduction");
    ASSERT_NE(box, nullptr);
    EXPECT_EQ(box->button(QMessageBox::Ignore), nullptr);
    box->close();

    Screen other(floor(true));
    ASSERT_TRUE(other.doc().analyze());
    other.action("actionReduceTorsion");
    auto* refused = other.w.findChild<QMessageBox*>("torsionReduction");
    ASSERT_NE(refused, nullptr);
    EXPECT_EQ(refused->button(QMessageBox::Yes), nullptr);
    EXPECT_EQ(refused->button(QMessageBox::Ignore), nullptr);
    EXPECT_TRUE(refused->text().contains(QString::fromUtf8("dependem da torção")));
    shot(refused, "torcao-equilibrio");
    refused->close();
    EXPECT_EQ(other.doc().analysisOptions().torsionStiffness, 1.0);
}

TEST(JointsUi, DetailDialogOffersReductionWhenTorsionFails) {
    Screen s(floor(false));
    ASSERT_TRUE(s.doc().analyze());
    s.doc().select({}, {5, 6});
    s.action("actionDetail");
    auto* dialog = s.w.findChild<DetailDialog*>("detailDialog");
    ASSERT_NE(dialog, nullptr);
    ASSERT_TRUE(dialog->design().torsionFails()) << dialog->findChild<QTextEdit*>("detailReport")->toPlainText().toStdString();
    auto* button = dialog->findChild<QPushButton*>("detailTorsion");
    ASSERT_NE(button, nullptr);
    EXPECT_FALSE(button->isHidden());
    shot(dialog, "detalhe-torcao");
    // Salvo assim, o cálculo avisa.
    dialog->findChild<QPushButton*>("detailSave")->click();
    s.messages.clear();
    ASSERT_TRUE(s.doc().analyze());
    EXPECT_EQ(s.doc().torsionFailures().size(), 1u);
    EXPECT_TRUE(s.messages.join(' ').contains(QString::fromUtf8("não passam por torção")));
    button->click();
    auto* box = dialog->findChild<QMessageBox*>("torsionReduction");
    ASSERT_NE(box, nullptr);
    ASSERT_NE(box->button(QMessageBox::Yes), nullptr);
    box->button(QMessageBox::Yes)->click();
    EXPECT_FALSE(dialog->design().torsionFails());  // a janela aberta já mostra o novo cálculo
    EXPECT_TRUE(button->isHidden());
    EXPECT_TRUE(s.doc().torsionFailures().empty());
    shot(dialog, "detalhe-torcao-depois");
    dialog->close();
}
