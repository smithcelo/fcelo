// A barra por etapas, o painel Considerações, a busca, a tabela e a memória do programa.
#include "core/materials/Presets.h"
#include "persistence/ProjectSerializer.h"
#include "ui/Document.h"
#include "ui/MainWindow.h"
#include "ui/SearchBox.h"
#include "ui/Session.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QFileInfo>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QTabBar>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QToolBar>
#include <QToolButton>
#include <gtest/gtest.h>

#include <cmath>
#include <memory>

using namespace viga;
using ui::MainWindow;
using Stage = MainWindow::Stage;

namespace {
const char* const kBars[] = {"stageModel", "stageLoads", "stageCalc", "stageResults", "stageDesign", "stageDeliver"};

struct Window {
    std::unique_ptr<MainWindow> w = std::make_unique<MainWindow>("inexistente");
    Window() {
        w->resize(1366, 760);
        w->show();
        EXPECT_TRUE(QTest::qWaitForWindowExposed(w.get()));
        w->activateWindow();
        w->confirmDiscard = [] { return true; };
        doc().confirm = [](const QString&) { return true; };
    }
    ui::Document& doc() { return *w->document(); }
    template <class T> T* find(const char* name) { return w->findChild<T*>(name); }
    void act(const char* name) {
        auto* a = find<QAction>(name);
        ASSERT_NE(a, nullptr) << name;
        a->trigger();
        QCoreApplication::processEvents();
    }
    std::vector<std::string> visibleBars() {
        std::vector<std::string> out;
        for (const char* name : kBars)
            if (find<QToolBar>(name)->isVisible()) out.push_back(name);
        return out;
    }
    void open(const char* example) {
        ASSERT_TRUE(w->openProject(QString(VIGA_TESTS_DIR "/beams/%1/%1.viga").arg(example)));
    }
    QString cell(int row, int column) { return find<QTableWidget>("resultsTable")->item(row, column)->text(); }
};
std::vector<std::string> only(const char* name) { return {name}; }
}

TEST(InterfaceUi, TabsShowOnlyTheButtonsOfTheStage) {
    Window s;
    auto* tabs = s.find<QTabBar>("stageTabs");
    ASSERT_NE(tabs, nullptr);
    QStringList names;
    for (int i = 0; i < tabs->count(); ++i) names << tabs->tabText(i);
    EXPECT_EQ(names.join(' '), "Modelar Cargas Calcular Resultados Dimensionar Entregar");
    EXPECT_EQ(s.visibleBars(), only("stageModel"));
    for (int i = 0; i < tabs->count(); ++i) {
        tabs->setCurrentIndex(i);
        EXPECT_EQ(s.visibleBars(), only(kBars[i]));
        EXPECT_FALSE(s.find<QToolBar>(kBars[i])->actions().isEmpty()) << kBars[i];
    }
    // A carga que se lança leva à aba Cargas e abre as opções dela; Selecionar fica onde está.
    s.w->showStage(Stage::Model);
    EXPECT_FALSE(s.find<QToolBar>("contextToolBar")->isVisible());
    s.act("toolForce");
    EXPECT_EQ(s.w->stage(), Stage::Loads);
    EXPECT_TRUE(s.find<QToolBar>("contextToolBar")->isVisible());
    EXPECT_TRUE(s.find<QLineEdit>("newLoadValue")->isVisible());
    s.act("toolSelect");
    EXPECT_EQ(s.w->stage(), Stage::Loads);
    EXPECT_FALSE(s.find<QToolBar>("contextToolBar")->isVisible());
    s.act("toolElement");
    EXPECT_EQ(s.w->stage(), Stage::Model);
    s.act("plotDetailing");
    EXPECT_EQ(s.w->stage(), Stage::Design);
}

TEST(InterfaceUi, DiagramGoesToResultsWithItsScale) {
    Window s;
    s.open("simply_supported_uniform_load");
    s.act("plotMoment");
    EXPECT_EQ(s.w->stage(), Stage::Results);
    EXPECT_TRUE(s.find<QWidget>("diagramScale")->isVisible());
    s.act("plotStructure");
    EXPECT_EQ(s.w->stage(), Stage::Results);
    EXPECT_FALSE(s.find<QToolBar>("contextToolBar")->isVisible());
}

TEST(InterfaceUi, ShortcutsWorkWithTheirBarHidden) {
    Window s;
    s.w->showStage(Stage::Deliver);
    ASSERT_TRUE(QTest::qWaitForWindowActive(s.w.get()));
    s.w->canvas()->setFocus();
    QTest::keyClick(s.w->canvas(), Qt::Key_N);
    EXPECT_EQ(s.w->canvas()->tool(), ui::Canvas::Tool::AddNode);
    EXPECT_EQ(s.w->stage(), Stage::Model);
    QTest::keyClick(s.w->canvas(), Qt::Key_F, Qt::ControlModifier);
    EXPECT_TRUE(s.find<QLineEdit>("search")->hasFocus());
}

TEST(InterfaceUi, SoilButtonUnlocksTheSubgrade) {
    Window s;
    auto* soil = s.find<QCheckBox>("considerSoil");
    auto* edit = s.find<QPushButton>("considerSoilEdit");
    ASSERT_TRUE(soil && edit);
    EXPECT_FALSE(s.doc().analysisOptions().soil) << "projeto novo ignora o solo";
    EXPECT_FALSE(soil->isChecked());
    EXPECT_FALSE(edit->isEnabled());
    soil->click();
    EXPECT_TRUE(s.doc().analysisOptions().soil);
    EXPECT_TRUE(edit->isEnabled());
    soil->click();
    EXPECT_FALSE(s.doc().analysisOptions().soil);
}

TEST(InterfaceUi, ConsiderationsAndToolbarStayTogether) {
    Window s;
    s.open("simply_supported_uniform_load");
    ASSERT_TRUE(s.doc().analyze());
    s.act("actionConsiderations");
    auto* weight = s.find<QCheckBox>("considerSelfWeight");
    const bool before = weight->isChecked();
    weight->click();
    EXPECT_EQ(s.doc().analysisOptions().selfWeight, !before);
    EXPECT_EQ(s.find<QCheckBox>("selfWeight")->isChecked(), !before);
    EXPECT_TRUE(s.doc().solved()) << "quem já tinha calculado vê o efeito";
    s.find<QCheckBox>("selfWeight")->click();
    EXPECT_EQ(weight->isChecked(), before);
    auto* type = s.find<QComboBox>("considerType");
    type->setCurrentIndex(1);
    emit type->activated(1);
    EXPECT_EQ(s.doc().analysisOptions().type, solver::AnalysisType::PDelta);
    EXPECT_EQ(s.find<QComboBox>("analysisType")->currentIndex(), 1);
    auto* limit = s.find<QLineEdit>("considerDeflection");
    limit->setText("350");
    emit limit->editingFinished();
    EXPECT_DOUBLE_EQ(s.doc().analysisOptions().deflectionRatio, 350);
    EXPECT_EQ(s.find<QLineEdit>("deflectionRatio")->text(), "350");
    s.find<QCheckBox>("considerCombinations")->click();
    EXPECT_EQ(s.find<QCheckBox>("considerAlternate")->isEnabled(), s.doc().analysisOptions().combinations.enabled);
}

TEST(InterfaceUi, SearchSelectsThePieceAndRunsCommands) {
    Window s;
    s.open("multi_element_beam");
    auto* search = dynamic_cast<ui::SearchBox*>(s.find<QLineEdit>("search"));
    ASSERT_NE(search, nullptr);
    ASSERT_GE(s.doc().model().elements().size(), 2u);
    const int second = std::next(s.doc().model().elements().begin())->first;
    EXPECT_TRUE(search->run("v2"));
    EXPECT_EQ(s.doc().selectedElements(), QSet<int>{second});
    EXPECT_TRUE(search->text().isEmpty());
    EXPECT_TRUE(search->run("N1"));
    EXPECT_EQ(s.doc().selectedNodes(), QSet<int>{1});
    EXPECT_TRUE(search->run("Grupos de barras"));
    EXPECT_TRUE(s.find<QDockWidget>("groupsDock")->isVisible());
    EXPECT_FALSE(search->run("peça que não existe"));
    // Pelo teclado: digitar e Enter.
    search->open();
    search->setText("V1");
    QTest::keyClick(search, Qt::Key_Return);
    QCoreApplication::processEvents();
    EXPECT_EQ(s.doc().selectedElements(), QSet<int>{s.doc().model().elements().begin()->first});
}

TEST(InterfaceUi, TableShowsTheNumbersAndGoesToThePiece) {
    Window s;
    s.open("simply_supported_uniform_load");  // 10 kN/m em 8 m, duas barras de 4 m
    s.act("actionResultsTable");
    auto* table = s.find<QTableWidget>("resultsTable");
    ASSERT_NE(table, nullptr);
    EXPECT_TRUE(table->isVisible());
    ASSERT_EQ(table->rowCount(), 2) << "antes de calcular, as peças já estão listadas";
    EXPECT_EQ(s.cell(0, 2), "—");
    ASSERT_TRUE(s.doc().analyze());
    ASSERT_EQ(table->rowCount(), 2);
    EXPECT_EQ(s.cell(0, 0), "V1");
    EXPECT_EQ(s.cell(0, 2), "40,00");  // V = qL/2
    EXPECT_EQ(s.cell(0, 3), "80,00");  // M = qL²/8
    EXPECT_EQ(s.cell(0, 4), "0,00");
    emit table->cellClicked(1, 0);
    EXPECT_EQ(s.doc().selectedElements().size(), 1);
    auto* kind = s.find<QComboBox>("tableKind");
    kind->setCurrentIndex(5);  // reações
    ASSERT_EQ(table->rowCount(), 2);
    EXPECT_EQ(s.cell(0, 2), "40,00");
    EXPECT_EQ(s.cell(1, 2), "40,00");
    emit table->cellClicked(0, 0);
    EXPECT_EQ(s.doc().selectedNodes().size(), 1);
}

TEST(InterfaceUi, TableOrdersByNumber) {
    Window s;
    for (int i = 0; i <= 11; ++i) ASSERT_TRUE(s.doc().addNode(double(i)));
    for (int i = 0; i < 11; ++i) ASSERT_TRUE(s.doc().addElement(i + 1, i + 2));
    s.act("actionResultsTable");
    ASSERT_EQ(s.find<QTableWidget>("resultsTable")->rowCount(), 11);
    EXPECT_EQ(s.cell(1, 0), "V2") << "V2 antes de V10";
    EXPECT_EQ(s.cell(10, 0), "V11");
}

TEST(InterfaceUi, RemembersRecentProjectsAndTheWindow) {
    QTemporaryDir dir;
    const QString example = QString(VIGA_TESTS_DIR "/beams/internal_hinge/internal_hinge.viga");
    const QString copy = dir.filePath("meu projeto.viga");
    ASSERT_TRUE(QFile::copy(example, copy));
    QFile::setPermissions(copy, QFile::ReadOwner | QFile::WriteOwner);
    {
        Window s;
        s.w->enableSession(dir.filePath("dados"));
        auto* menu = s.find<QMenu>("recentMenu");
        EXPECT_FALSE(menu->isEnabled());
        ASSERT_TRUE(s.w->openProject(example));
        ASSERT_TRUE(s.w->openProject(copy));
        EXPECT_TRUE(menu->isEnabled());
        ASSERT_EQ(s.w->session()->recent().size(), 2);
        EXPECT_EQ(s.w->session()->recent().first(), QFileInfo(copy).absoluteFilePath());
        emit menu->aboutToShow();
        ASSERT_NE(menu->findChild<QAction*>("recent1"), nullptr);
        menu->findChild<QAction*>("recent1")->trigger();
        QCoreApplication::processEvents();
        EXPECT_EQ(QFileInfo(s.doc().filePath()), QFileInfo(example));
        for (int i = 0; i < 12; ++i) s.w->session()->remember(dir.filePath(QString("p%1.viga").arg(i)));
        EXPECT_EQ(s.w->session()->recent().size(), ui::Session::kRecent);
        s.w->session()->remember(copy);
        s.w->showStage(Stage::Deliver);
        s.find<QDockWidget>("messagesDock")->hide();
        s.w->close();
    }
    Window again;
    again.w->enableSession(dir.filePath("dados"));
    QCoreApplication::processEvents();
    EXPECT_EQ(again.w->stage(), Stage::Deliver);
    EXPECT_EQ(again.visibleBars(), only("stageDeliver"));
    EXPECT_FALSE(again.find<QDockWidget>("messagesDock")->isVisible());
    again.act("actionResetLayout");
    EXPECT_TRUE(again.find<QDockWidget>("messagesDock")->isVisible());
    EXPECT_TRUE(again.find<QDockWidget>("propertiesDock")->isVisible());
    EXPECT_EQ(again.w->session()->recent().first(), QFileInfo(copy).absoluteFilePath());
}

TEST(InterfaceUi, RecoversTheUnsavedWork) {
    QTemporaryDir dir;
    const QString data = dir.filePath("dados");
    const QString original = dir.filePath("obra.viga");
    {
        Window s;
        s.w->enableSession(data);
        ASSERT_TRUE(s.doc().addNode(0, 0));
        ASSERT_TRUE(s.doc().save(original));
        ASSERT_TRUE(s.doc().addNode(4, 0));  // ainda não salvo
        s.w->session()->keep();
        ASSERT_TRUE(QFileInfo::exists(s.w->session()->copyFile()));
        // Outra janela aberta ao mesmo tempo não oferece a cópia desta.
        Window other;
        other.w->enableSession(data);
        QCoreApplication::processEvents();
        EXPECT_EQ(other.find<QMessageBox>("recoveryBox"), nullptr);
        // Fim sem fechar: a janela some sem passar por closeEvent.
    }
    Window s;
    s.w->enableSession(data);
    QCoreApplication::processEvents();
    auto* box = s.find<QMessageBox>("recoveryBox");
    ASSERT_NE(box, nullptr);
    s.find<QPushButton>("recoveryAccept")->click();
    QCoreApplication::processEvents();
    EXPECT_EQ(s.doc().model().nodes().size(), 2u);
    EXPECT_TRUE(s.doc().isModified());
    EXPECT_EQ(QFileInfo(s.doc().filePath()), QFileInfo(original));
    // O arquivo do usuário continua como foi salvo, e há uma cópia nova do trabalho.
    EXPECT_EQ(persistence::load(original.toStdWString()).model.nodes().size(), 1u);
    EXPECT_TRUE(QFileInfo::exists(s.w->session()->copyFile()));
    EXPECT_EQ(s.w->session()->orphans().size(), 0u);
    ASSERT_TRUE(s.doc().save(original));
    EXPECT_FALSE(QFileInfo::exists(s.w->session()->copyFile())) << "salvo, a cópia sai";
}

TEST(InterfaceUi, DiscardedRecoveryAndNormalCloseLeaveNothing) {
    QTemporaryDir dir;
    const QString data = dir.filePath("dados");
    {
        Window s;
        s.w->enableSession(data);
        ASSERT_TRUE(s.doc().addNode(0, 0));
        s.w->session()->keep();
    }
    {
        Window s;
        s.w->enableSession(data);
        QCoreApplication::processEvents();
        ASSERT_NE(s.find<QPushButton>("recoveryDiscard"), nullptr);
        s.find<QPushButton>("recoveryDiscard")->click();
        QCoreApplication::processEvents();
        EXPECT_EQ(s.w->session()->orphans().size(), 0u);
        ASSERT_TRUE(s.doc().addNode(1, 0));
        s.w->session()->keep();
        const QString copy = s.w->session()->copyFile();
        ASSERT_TRUE(QFileInfo::exists(copy));
        s.w->close();  // fechar normalmente, descartando
        EXPECT_FALSE(QFileInfo::exists(copy));
    }
    Window s;
    s.w->enableSession(data);
    QCoreApplication::processEvents();
    EXPECT_EQ(s.find<QMessageBox>("recoveryBox"), nullptr);
}

// O topo da vista 3D é uma fileira só: o que se usa menos fica no botão Exibir.
TEST(View3DUi, TheTopIsOneRowAndTheRestIsInTheMenu) {
    viga::ui::MainWindow w("inexistente");
    w.resize(1100, 700);
    w.show();
    ASSERT_TRUE(QTest::qWaitForWindowExposed(&w));
    w.findChild<QAction*>("actionView3d")->trigger();
    QTest::qWait(20);
    // Em relação aos campos de coordenadas, que têm duas fileiras: a letra dos testes muda com o sistema. A
    // largura da janela de verdade é conferida ao abrir o pacote (src/app/main.cpp).
    EXPECT_LE(w.view3d()->minimumSizeHint().width(), 1.45 * w.view3d()->findChild<QWidget*>("view3dCoordinates")->minimumSizeHint().width());
    auto* view = w.view3d();
    auto* more = view->findChild<QToolButton*>("view3dMore");
    ASSERT_NE(more, nullptr);
    ASSERT_NE(more->menu(), nullptr);
    int top = -1;
    for (const char* name : {"view3dIso", "view3dTop", "view3dFront", "view3dSide", "view3dMore"}) {
        auto* b = view->findChild<QWidget*>(name);
        ASSERT_NE(b, nullptr) << name;
        EXPECT_TRUE(b->isVisible()) << name;
        const int middle = b->mapTo(view, b->rect().center()).y();
        if (top < 0) top = middle;
        EXPECT_NEAR(middle, top, 3) << name;
    }
    for (const char* name : {"showBeams", "showColumns", "showSlabs", "showFootings", "showStairs", "solidBeams", "solidSlabs"}) {
        auto* box = view->findChild<QCheckBox*>(name);
        ASSERT_NE(box, nullptr) << name;
        EXPECT_FALSE(box->isVisible()) << name << " só aparece com o menu aberto";
    }
    auto* beams = view->findChild<QCheckBox*>("showBeams");
    beams->click();
    EXPECT_FALSE(w.document()->kindShown(viga::ui::Document::kBeams));
    beams->click();
    EXPECT_TRUE(w.document()->kindShown(viga::ui::Document::kBeams));
}

TEST(InterfaceUi, ExamplesOpenAsCopies) {
    QTemporaryDir dir;
    const QDir from(QString(VIGA_TESTS_DIR "/integration"));
    for (const char* name : {"creche_cei_10_salas.viga", "museu_projeto_da_faculdade.viga", "museu_versao_do_claude.viga"}) ASSERT_TRUE(QFile::copy(from.filePath(name), dir.filePath(name)));
    for (const char* name : {"cobertura_com_tesouras", "galpao_de_aco", "galpao_escoras_e_beiral", "galpao_todo_em_aco", "galpao_fechado_com_portao", "galpao_tercas_dobradas"}) ASSERT_TRUE(QFile::copy(from.filePath("exemplo_galpao.viga"), dir.filePath(QString(name) + ".viga")));
    ASSERT_TRUE(QFile::copy(QString(VIGA_TESTS_DIR "/beams/internal_hinge/internal_hinge.viga"), dir.filePath("internal_hinge.viga")));
    Window s;
    s.w->enableSession(dir.filePath("dados"));
    auto* menu = s.find<QMenu>("exampleMenu");
    ASSERT_TRUE(menu);
    // Sem a pasta ao lado do programa, o menu diz isso e não abre nada.
    s.w->setExamplesFolder(dir.filePath("nada"));
    emit menu->aboutToShow();
    ASSERT_EQ(menu->actions().size(), 1);
    EXPECT_FALSE(menu->actions().first()->isEnabled());
    s.w->setExamplesFolder(dir.path());
    emit menu->aboutToShow();
    const auto item = [&](const char* name) { return menu->findChild<QAction*>(QString("example_") + name); };
    for (const char* name : {"creche_cei_10_salas", "museu_projeto_da_faculdade", "museu_versao_do_claude", "galpao_de_aco", "internal_hinge"}) ASSERT_TRUE(item(name)) << name;
    // Em ordem alfabética dentro de cada grupo.
    QStringList labels;
    for (const auto* a : menu->actions()) {
        if (!a->isSeparator()) {
            if (!a->menu()) labels << a->text();
            continue;
        }
        for (int i = 0; i + 1 < labels.size(); ++i) EXPECT_LT(QString::localeAwareCompare(labels[i], labels[i + 1]), 0) << labels[i].toStdString();
        labels.clear();
    }
    item("museu_versao_do_claude")->trigger();
    QCoreApplication::processEvents();
    EXPECT_GT(s.doc().model().elements().size(), 300u);
    EXPECT_TRUE(s.doc().filePath().isEmpty()) << "cópia: salvar pede outro lugar";
    EXPECT_FALSE(s.doc().isModified());
    EXPECT_TRUE(s.w->session()->recent().isEmpty());
}

// Os três projetos grandes dos exemplos abrem, calculam e dão o que davam na 0.62.0: o maior deslocamento de cada um, em mm.
// Se uma mudança de propósito alterar estes números, o relatório da versão precisa dizer.
TEST(InterfaceUi, ShippedBuildingsCalculate) {
    for (const auto& [name, known] : {std::pair{"creche_cei_10_salas", 29.377}, std::pair{"museu_projeto_da_faculdade", 198.375}, std::pair{"museu_versao_do_claude", 88.195}}) {
        ui::Document doc;
        doc.confirm = [](const QString&) { return true; };
        ASSERT_TRUE(doc.open(QString(VIGA_TESTS_DIR "/integration/") + name + ".viga")) << name;
        ASSERT_TRUE(doc.analyze()) << name;
        ASSERT_TRUE(doc.spatialResults()) << name;
        double most = 0;
        for (const auto& d : doc.spatialResults()->displacements)
            for (int k : {0, 1, 2}) most = std::max(most, std::abs(d.value[k]));
        EXPECT_NEAR(most * 1000, known, 0.01) << name;
        EXPECT_FALSE(doc.designs().empty()) << name;
    }
}
