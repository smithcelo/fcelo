// Natureza das cargas, combinações, vento e paredes na tela.
#include "ui/ActionDialogs.h"
#include "ui/MainWindow.h"
#include "ui/Report.h"
#include "ui/SlabDialog.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QTest>
#include <QTextEdit>
#include <gtest/gtest.h>

#include <cstdlib>

using namespace viga::ui;

namespace model = viga::model;
namespace solver = viga::solver;

namespace {
void shot(QWidget* widget, const char* name) {
    QCoreApplication::processEvents();
    if (const char* folder = std::getenv("VIGA_SHOTS"))
        widget->grab().save(QString("%1/%2.png").arg(folder, name));
}

struct Screen {
    MainWindow w{"inexistente"};
    Screen() {
        w.confirmDiscard = [] { return true; };
        doc().confirm = [](const QString&) { return true; };
        w.resize(1600, 900);
        w.show();
        EXPECT_TRUE(QTest::qWaitForWindowExposed(&w));
    }
    Document& doc() { return *w.document(); }
    int section(double b, double h) {
        const std::string name = "S " + std::to_string(int(b * 100)) + "x" + std::to_string(int(h * 100));
        EXPECT_TRUE(doc().putSection({0, name, 0, 0, "cm2", "cm4", "rectangle", {b, h}, "cm"}));
        return doc().model().sections().rbegin()->first;
    }
    void bar(model::Point3 a, model::Point3 b, int section) {
        EXPECT_TRUE(doc().addBar(a, b));
        const int id = doc().model().elements().rbegin()->first;
        doc().select({}, {id});
        EXPECT_TRUE(doc().assignToSelection(2, section));
        doc().clearSelection();
    }
    // Prédio de 2 x 1 vãos e três pavimentos, com lajes.
    void building() {
        const int column = section(0.25, 0.4), beam = section(0.15, 0.45);
        for (int k = 0; k < 3; ++k) {
            const double z = 3.0 * k;
            for (double x : {0.0, 4.0, 8.0})
                for (double y : {0.0, 5.0}) bar({x, y, z}, {x, y, z + 3}, column);
            for (double y : {0.0, 5.0})
                for (double x : {0.0, 4.0}) bar({x, y, z + 3}, {x + 4, y, z + 3}, beam);
            for (double x : {0.0, 4.0, 8.0}) bar({x, 0, z + 3}, {x, 5, z + 3}, beam);
        }
        QSet<int> base;
        for (const auto& [id, n] : doc().model().nodes())
            if (std::abs(n.y) < 1e-9) base.insert(id);
        EXPECT_TRUE(doc().setSupport(base, model::kFixed3d));
        EXPECT_TRUE(doc().createSlabs({0, {}, 2}));
    }
    QSet<int> beamsAt(double z) {
        QSet<int> out;
        for (const auto& [id, e] : doc().model().elements())
            if (doc().model().level(id) && std::abs(doc().model().point3d(e.start).z - z) < 1e-6) out.insert(id);
        return out;
    }
    template <class T> T* open(const char* action, const char* name) {
        w.findChild<QAction*>(action)->trigger();
        return w.findChild<T*>(name);
    }
    QComboBox* shown() { return w.findChild<QComboBox*>("shownCombination"); }
};
}

TEST(ActionsUi, LoadNatureIsChosenWhenDrawingAndInThePanel) {
    Screen s;
    const int id = s.section(0.2, 0.5);
    s.bar({0, 0, 0}, {6, 0, 0}, id);
    auto* box = s.w.findChild<QComboBox*>("newLoadAction");
    ASSERT_TRUE(box);
    s.w.findChild<QAction*>("toolDistributed")->trigger();
    box->setCurrentIndex(box->findData(static_cast<int>(model::Action::Live)));
    EXPECT_EQ(s.w.canvas()->loadAction, model::Action::Live);
    s.w.findChild<QAction*>("toolSelect")->trigger();

    ASSERT_TRUE(s.doc().addLoad(model::LoadType::Distributed, 0, 6, -10e3));
    s.doc().select({}, {}, {1});
    auto* nature = s.w.findChild<QComboBox*>("loadAction");
    ASSERT_TRUE(nature);
    EXPECT_EQ(nature->currentData().toInt(), static_cast<int>(model::Action::Permanent));
    const int index = nature->findData(static_cast<int>(model::Action::Live));
    nature->setCurrentIndex(index);
    emit nature->activated(index);
    EXPECT_EQ(s.doc().model().loads().at(1).action, model::Action::Live);
    s.doc().undoStack()->undo();
    EXPECT_EQ(s.doc().model().loads().at(1).action, model::Action::Permanent);
}

TEST(ActionsUi, CombinationDialogEditsCoefficients) {
    Screen s;
    const int id = s.section(0.2, 0.5);
    s.bar({0, 0, 0}, {6, 0, 0}, id);
    ASSERT_TRUE(s.doc().setSupport({1}, model::kPinned));
    ASSERT_TRUE(s.doc().setSupport({2}, model::kRoller));
    model::Load live{0, model::LoadType::Distributed, -10e3};
    live.action = model::Action::Live;
    ASSERT_TRUE(s.doc().addLoad(live, {0, 0}, {6, 0}));
    ASSERT_TRUE(s.doc().analyze());
    EXPECT_TRUE(s.doc().combined());

    auto* dialog = s.open<CombinationDialog>("actionCombinations", "combinationDialog");
    ASSERT_TRUE(dialog);
    auto* table = dialog->findChild<QTableWidget*>("combinationTable");
    EXPECT_GT(table->rowCount(), 4);
    auto* use = dialog->findChild<QComboBox*>("combinationUse");
    EXPECT_EQ(use->currentIndex(), 0);  // residencial
    use->setCurrentIndex(1);
    emit use->activated(1);
    EXPECT_EQ(dialog->findChild<QLineEdit*>("psi2")->text(), "0,4");
    shot(dialog, "combinacoes");
    QMetaObject::invokeMethod(dialog, "accept");
    // "accept" direto não aplica: só o botão OK.
    EXPECT_DOUBLE_EQ(s.doc().analysisOptions().combinations.psi2, 0.3);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

    dialog = s.open<CombinationDialog>("actionCombinations", "combinationDialog");
    ASSERT_TRUE(dialog);
    auto* gamma = dialog->findChild<QLineEdit*>("gammaQ");
    const auto type = [](QLineEdit* edit, const char* text) {
        edit->clear();
        QTest::keyClicks(edit, text);
    };
    type(gamma, "0,5");
    EXPECT_TRUE(dialog->findChild<QLabel*>("combinationError")->text().contains("menores que 1"));
    type(gamma, "1,5");
    for (auto* button : dialog->findChildren<QPushButton*>())
        if (button->text().contains("OK")) button->click();
    EXPECT_DOUBLE_EQ(s.doc().analysisOptions().combinations.gammaQ, 1.5);
    ASSERT_TRUE(s.doc().combined());  // recalculou
    // Mudou o γq: o momento último é 1,4·peso próprio + 1,5·Q.
    const auto& top = s.doc().combined()->envelope.bars[0].max[5];
    EXPECT_NEAR(top.value, (1.4 * 0.1 * 25e3 + 1.5 * 10e3) * 36 / 8, 5);
}

TEST(ActionsUi, WindAndWallsReachTheCombinationsAndTheDesign) {
    Screen s;
    s.building();
    // Paredes no primeiro pavimento.
    s.doc().select({}, s.beamsAt(3));
    auto* walls = s.open<WallDialog>("actionWalls", "wallDialog");
    ASSERT_TRUE(walls);
    EXPECT_TRUE(walls->findChild<QLabel*>("wallStatus")->text().contains("150,2 kN no total"));  // 1,9 x (3 - 0,45) x 31 m
    shot(walls, "paredes");
    walls->findChild<QPushButton*>("wallApply")->click();
    EXPECT_EQ(s.doc().model().loads().size(), 7u);
    s.doc().clearSelection();

    auto* wind = s.open<WindDialog>("actionWind", "windDialog");
    ASSERT_TRUE(wind);
    EXPECT_TRUE(wind->findChild<QTextEdit*>("windReport")->toPlainText().contains("Vento em Y"));
    shot(wind, "vento");
    wind->findChild<QPushButton*>("windApply")->click();
    // 4 sentidos x 3 níveis x filas (2 em X, 3 em Y) x 2 pontas.
    EXPECT_EQ(s.doc().model().loads().size(), 7u + 2 * 3 * 2 * 2 + 2 * 3 * 3 * 2);
    wind->close();
    QCoreApplication::processEvents();
    shot(&s.w, "vento_cargas");

    ASSERT_TRUE(s.doc().analyze());
    ASSERT_TRUE(s.doc().combined());
    EXPECT_TRUE(s.doc().combined()->failures.empty());
    EXPECT_EQ(s.doc().combined()->ultimate().size(), 27u);
    EXPECT_EQ(s.shown()->count(), 2 + static_cast<int>(s.doc().combined()->list.size()));
    shot(&s.w, "combinado");
    EXPECT_TRUE(s.shown()->isVisible());
    // Também em tela estreita.
    const QSize before = s.w.size();
    s.w.resize(1000, 700);
    QCoreApplication::processEvents();
    EXPECT_TRUE(s.shown()->isVisible());
    EXPECT_FALSE(s.shown()->visibleRegion().isEmpty());
    s.w.resize(before);

    // Detalhar uma viga e um pilar: a combinação que manda aparece.
    const int beam = *s.beamsAt(3).begin();
    ASSERT_TRUE(s.doc().setDetail({0, {beam}, {}}));
    viga::concrete::BeamDetail post{0, viga::concrete::columnThrough(s.doc().model(), 1), {}};
    post.column = true;
    ASSERT_TRUE(s.doc().setDetail(post));
    ASSERT_EQ(s.doc().designs().size(), 1u);
    EXPECT_EQ(s.doc().designs().begin()->second.cases.size(), 27u);
    EXPECT_EQ(s.doc().columnDesigns().begin()->second.combinations.size(), 27u);
    s.doc().select({}, {beam});
    s.w.findChild<QAction*>("actionDetail")->trigger();
    auto* detail = s.w.findChild<QDialog*>("detailDialog");
    ASSERT_TRUE(detail);
    EXPECT_FALSE(detail->findChild<QLineEdit*>("detailGammaF")->isEnabled());
    shot(detail, "viga_combinada");
    detail->close();
    s.doc().select({}, {1});
    s.w.findChild<QAction*>("actionDetail")->trigger();
    auto* column = s.w.findChild<QDialog*>("columnDialog");
    ASSERT_TRUE(column);
    EXPECT_TRUE(column->findChild<QTextEdit*>("columnReport")->toPlainText().contains("ELU"));
    shot(column, "pilar_combinado");
    column->close();
    s.doc().clearSelection();

    // Envoltória e uma combinação na tela.
    auto* canvas = s.w.view3d()->canvas();
    canvas->setDiagrams(Canvas3D::BendingMoment);
    shot(&s.w, "dmf_caracteristico");
    ASSERT_TRUE(s.doc().showCombination(Document::kEnvelope));
    EXPECT_TRUE(s.doc().shownEnvelope());
    canvas->grab();
    shot(&s.w, "dmf_envoltoria");
    const int index = s.shown()->findData(4);
    s.shown()->setCurrentIndex(index);
    emit s.shown()->activated(index);
    EXPECT_EQ(s.doc().shownCombination(), 4);
    canvas->grab();
    shot(&s.w, "dmf_elu5");
    // Os avisos e o dimensionamento não mudam com o que se mostra.
    EXPECT_EQ(s.doc().designs().size(), 1u);
    const QString text = s.w.findChild<QTextEdit*>("results")->toPlainText();
    EXPECT_TRUE(text.contains("H/1700"));
    EXPECT_TRUE(text.contains("ELU 5"));

    // Editar volta ao característico e apaga as combinações.
    ASSERT_TRUE(s.doc().removeWind());
    EXPECT_FALSE(s.doc().combined());
    EXPECT_EQ(s.doc().shownCombination(), Document::kCharacteristic);
}

TEST(ActionsUi, PlaneFrameShowsTheEnvelope) {
    Screen s;
    const int column = s.section(0.2, 0.4), beam = s.section(0.2, 0.5);
    s.bar({0, 0, 0}, {0, 0, 4}, column);
    s.bar({6, 0, 0}, {6, 0, 4}, column);
    s.bar({0, 0, 4}, {6, 0, 4}, beam);
    ASSERT_TRUE(s.doc().setSupport({1, 3}, model::kFixed));
    model::Load load{0, model::LoadType::Distributed, -15e3};
    ASSERT_TRUE(s.doc().addLoad(load, {0, 4}, {6, 4}));
    ASSERT_FALSE(s.doc().model().spatial());
    ASSERT_TRUE(s.doc().applyWind({}));
    EXPECT_FALSE(s.doc().model().spatial());
    ASSERT_TRUE(s.doc().analyze());
    ASSERT_TRUE(s.doc().setDetail({0, {3}, {}}));
    ASSERT_TRUE(s.doc().results());
    ASSERT_TRUE(s.w.showPlot(Plot::Moment));
    shot(&s.w, "dmf_2d");
    ASSERT_TRUE(s.doc().showCombination(Document::kEnvelope));
    const auto layout = s.w.canvas()->grab();
    EXPECT_FALSE(layout.isNull());
    shot(&s.w, "dmf_2d_envoltoria");
}

TEST(ActionsUi, OldProjectsKeepWorkingWithoutCombinations) {
    Screen s;
    ASSERT_TRUE(s.w.openProject(QString(VIGA_TESTS_DIR) + "/integration/exemplo_3d.viga"));
    EXPECT_FALSE(s.doc().analysisOptions().combinations.enabled);
    ASSERT_TRUE(s.doc().analyze());
    EXPECT_FALSE(s.doc().combined());
    EXPECT_FALSE(s.shown()->isVisible());
    // Projeto novo: ligadas.
    s.doc().reset();
    EXPECT_TRUE(s.doc().analysisOptions().combinations.enabled);
}

TEST(ActionsUi, ReportAndCsvCarryTheCombinations) {
    Screen s;
    s.building();
    ASSERT_TRUE(s.doc().applyWind({}));
    ASSERT_TRUE(s.doc().analyze());
    const auto figures = reportFigures(s.doc());
    EXPECT_EQ(s.doc().shownCombination(), Document::kCharacteristic);
    int envelopes = 0;
    for (const auto& f : figures) envelopes += f.title.contains(QString::fromUtf8("Envoltória"));
    EXPECT_EQ(envelopes, 2);
    const QString html = reportHtml(s.doc(), figures, 600);
    for (const char* piece : {"NBR 8681", "categoria IV", "Envoltória ELU das reações", "1,4 G + 1,4 Q + 0,84 W+X"})
        EXPECT_TRUE(html.contains(QString::fromUtf8(piece))) << piece;
    const QString csv = resultsCsv(s.doc());
    EXPECT_TRUE(csv.contains(QString::fromUtf8("COMBINAÇÕES")));
    EXPECT_TRUE(csv.contains(QString::fromUtf8("ENVOLTÓRIA ELU DAS REAÇÕES")));
    if (const char* folder = std::getenv("VIGA_SHOTS"))
        EXPECT_TRUE(writeReport(s.doc(), QString("%1/memorial22.pdf").arg(folder)).isEmpty());
}
