// 0.53.0 na tela: laje como mesa, nó com todas as barras em 3D, lista do que mudou, e a vista 3D que só
// projeta ao girar.
#include "persistence/ProjectSerializer.h"
#include "ui/Canvas3D.h"
#include "ui/Changes.h"
#include "ui/ConsiderationsPanel.h"
#include "ui/DetailDialog.h"
#include "ui/MainWindow.h"
#include "ui/NodeDialog.h"
#include "ui/Pending.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QElapsedTimer>
#include <QMouseEvent>
#include <QPushButton>
#include <QTabWidget>
#include <QTest>
#include <QTextEdit>
#include <gtest/gtest.h>

#include <cmath>
#include <iostream>

using namespace viga::ui;
namespace model = viga::model;
namespace concrete = viga::concrete;
namespace persistence = viga::persistence;

namespace {
void shot(QWidget* widget, const char* name) {
    QApplication::processEvents();
    if (const char* folder = std::getenv("VIGA_SHOTS")) widget->grab().save(QString("%1/%2.png").arg(folder, name));
}

// Prédio de concreto: nx × ny vãos de 6 × 5 m, com lajes, combinações, vigas e pilares detalhados.
persistence::Project tower(int nx, int ny, int floors) {
    persistence::Project p;
    auto& m = p.model;
    int c30 = 0, beam = 0, post = 0;
    EXPECT_FALSE(m.putMaterial({0, "C30", 27e9, "GPa", 25e3, 30e6, 0, 0.2}, &c30));
    EXPECT_FALSE(m.putSection({0, "V 20x50", 0, 0, "cm2", "cm4", "rectangle", {0.2, 0.5}, "cm"}, &beam));
    EXPECT_FALSE(m.putSection({0, "P 40x40", 0, 0, "cm2", "cm4", "rectangle", {0.4, 0.4}, "cm"}, &post));
    std::map<std::array<int, 3>, int> at;
    for (int k = 0; k <= floors; ++k)
        for (int j = 0; j <= ny; ++j)
            for (int i = 0; i <= nx; ++i) EXPECT_FALSE(m.addNode3d({6.0 * i, 5.0 * j, 3.0 * k}, false, &at[{i, j, k}]));
    const auto bar = [&](int a, int b, int section) {
        int id = 0;
        EXPECT_FALSE(m.addElement(a, b, &id));
        EXPECT_FALSE(m.assign({id}, c30, section));
        return id;
    };
    for (int j = 0; j <= ny; ++j)
        for (int i = 0; i <= nx; ++i) {
            EXPECT_FALSE(m.setSupport(at[{i, j, 0}], model::kFixed3d));
            std::vector<int> line;
            for (int k = 0; k < floors; ++k) line.push_back(bar(at[{i, j, k}], at[{i, j, k + 1}], post));
            EXPECT_FALSE(m.setDetail({0, line, {}, true}));
        }
    for (int k = 1; k <= floors; ++k) {
        for (int j = 0; j <= ny; ++j) {
            std::vector<int> line;
            for (int i = 0; i < nx; ++i) line.push_back(bar(at[{i, j, k}], at[{i + 1, j, k}], beam));
            EXPECT_FALSE(m.setDetail({0, line, {}}));
        }
        for (int i = 0; i <= nx; ++i) {
            std::vector<int> line;
            for (int j = 0; j < ny; ++j) line.push_back(bar(at[{i, j, k}], at[{i, j + 1, k}], beam));
            EXPECT_FALSE(m.setDetail({0, line, {}}));
        }
        for (int j = 0; j < ny; ++j)
            for (int i = 0; i < nx; ++i) {
                model::Slab s;
                s.corners = {at[{i, j, k}], at[{i + 1, j, k}], at[{i + 1, j + 1, k}], at[{i, j + 1, k}]};
                s.material = c30, s.thickness = 0.12;
                EXPECT_FALSE(m.putSlab(s));
            }
    }
    p.analysis.selfWeight = true, p.analysis.combinations.enabled = true, p.analysis.slabEdgeSteel = true;
    return p;
}

struct Screen {
    MainWindow w{"inexistente"};
    explicit Screen(persistence::Project p) {
        w.confirmDiscard = [] { return true; };
        doc().confirm = [](const QString&) { return true; };
        w.resize(1366, 768);
        w.show();
        EXPECT_TRUE(QTest::qWaitForWindowExposed(&w));
        doc().adopt(std::move(p));
        EXPECT_TRUE(doc().analyze());
    }
    Document& doc() { return *w.document(); }
};

void mouse(QWidget& w, QEvent::Type type, QPointF at, Qt::MouseButton button, Qt::MouseButtons held) {
    QMouseEvent event(type, at, w.mapToGlobal(at), button, held, Qt::NoModifier);
    QApplication::sendEvent(&w, &event);
}
}

TEST(EncounterUi, SlabFlangeInOneBeamAndInAll) {
    Screen s(tower(2, 1, 2));
    const auto steel = [&] {
        double sum = 0;
        for (const auto& [id, d] : s.doc().designs()) sum += d.steelMass;
        return sum;
    };
    for (const auto& [id, d] : s.doc().designs()) EXPECT_TRUE(d.ok()) << (d.failures.empty() ? "" : d.failures.front());
    const double before = steel();
    const auto json = persistence::toJson(s.doc().project());
    EXPECT_EQ(s.doc().beamsUnderSlabs().size(), s.doc().designs().size());
    // Uma, pela janela dela.
    const int first = s.doc().beamsUnderSlabs().front();
    {
        DetailDialog dialog(&s.doc(), s.doc().model().details().at(first).elements);
        auto* box = dialog.findChild<QCheckBox*>("detailSlabFlange");
        ASSERT_TRUE(box);
        EXPECT_FALSE(box->isChecked());
        box->click();
        QTest::qWait(30);
        // Pouco carregada, a viga pode ficar retangular; a escolha aparece nas observações.
        const auto& d = dialog.design();
        EXPECT_TRUE(d.slabFlange > 0.20 || std::any_of(d.notes.begin(), d.notes.end(), [](const auto& n) { return n.find("Laje como mesa") != std::string::npos; }));
    }
    // Todas, pelo painel.
    auto* all = s.w.findChild<QCheckBox*>("considerSlabFlange");
    ASSERT_TRUE(all);
    all->click();
    ASSERT_TRUE(s.doc().solved());
    for (const auto& [id, detail] : s.doc().model().details()) EXPECT_EQ(detail.params.slabFlange, !detail.column);
    EXPECT_LE(steel(), before * 1.001) << "a mesa só entra onde poupa";
    for (const auto& item : pendingItems(s.doc())) EXPECT_FALSE(item.problem.contains("trabalha como mesa")) << item.problem.toStdString();
    s.doc().undoStack()->undo();
    EXPECT_EQ(persistence::toJson(s.doc().project()), json);
}

TEST(EncounterUi, NodeWithEveryBarInThreeDimensions) {
    Screen s(tower(2, 2, 2));
    // A viga do meio passa por um pilar com vigas nos quatro lados.
    int middle = 0;
    std::size_t support = 0;
    for (const auto& [id, d] : s.doc().designs())
        for (std::size_t k = 0; k < d.holders.size(); ++k)
            if (d.holders[k].x > 1 && d.holders[k].x < d.length - 1 && !d.crossings.empty() && !middle) middle = id, support = k;
    ASSERT_TRUE(middle);
    DetailDialog dialog(&s.doc(), s.doc().model().details().at(middle).elements);
    dialog.show();
    dialog.findChild<QPushButton*>("detailNodes")->click();
    QTest::qWait(30);
    auto* nodes = dialog.findChild<NodeDialog*>("nodeDialog");
    ASSERT_TRUE(nodes);
    nodes->findChild<QComboBox*>("nodeList")->setCurrentIndex(static_cast<int>(support));
    auto* tabs = nodes->findChild<QTabWidget*>("nodeTabs");
    ASSERT_EQ(tabs->count(), 2);
    shot(nodes, "no_corte");
    tabs->setCurrentIndex(1);
    QTest::qWait(20);
    auto* view = nodes->findChild<CageView*>("cageView");
    ASSERT_TRUE(view);
    EXPECT_GT(view->shown().bars.size(), 30u);
    shot(nodes, "no_3d");
    const auto still = view->grab().toImage();
    mouse(*view, QEvent::MouseButtonPress, {200, 200}, Qt::LeftButton, Qt::LeftButton);
    mouse(*view, QEvent::MouseMove, {260, 220}, Qt::NoButton, Qt::LeftButton);
    EXPECT_NE(view->grab().toImage(), still);
    nodes->findChild<QCheckBox*>("cageStirrups")->click();
    // A lista do que mudou fala das barras que sobem, e nada reprova por isso neste prédio.
    int rising = 0;
    for (const auto& c : changesOf(s.doc(), 40)) rising += c.what.contains("Barras de baixo mais altas");
    EXPECT_GT(rising, 0);
    EXPECT_TRUE(changesOf(s.doc(), persistence::kDetailingRules).empty());
    for (const auto& item : pendingItems(s.doc())) EXPECT_FALSE(item.problem.contains("não cabem na altura")) << item.problem.toStdString();
}

TEST(FastView, TurningOnlyProjectsWhatIsReady) {
    Screen s(tower(4, 3, 4));
    ASSERT_GT(s.doc().model().elements().size(), 120u);
    Canvas3D view(&s.doc());
    view.resize(1200, 800);
    view.show();
    view.reset();
    for (const unsigned diagrams : {0u, 15u})
        for (const unsigned solids : {0u, static_cast<unsigned>(Canvas3D::AllSolids)}) {
            view.setDiagrams(diagrams), view.setSolids(solids);
            view.setShowLoads(true), view.setShowReactions(true);
            view.grab();
            const int baked = view.sceneBakes(), drawn = view.sceneRenders();
            mouse(view, QEvent::MouseButtonPress, {600, 400}, Qt::RightButton, Qt::RightButton);
            QElapsedTimer clock;
            clock.start();
            for (int i = 1; i <= 10; ++i) mouse(view, QEvent::MouseMove, {600.0 + 6 * i, 400.0 + i}, Qt::NoButton, Qt::RightButton), view.grab();
            const double each = clock.nsecsElapsed() / 1e7;
            EXPECT_TRUE(view.lightFrame());
            mouse(view, QEvent::MouseButtonRelease, {660, 410}, Qt::RightButton, Qt::NoButton);
            const auto after = view.grab().toImage();
            EXPECT_EQ(view.sceneBakes(), baked) << "girar não refaz cores, diagramas nem volumes";
            EXPECT_GE(view.sceneRenders(), drawn + 11);
            std::cout << "[giro] " << s.doc().model().elements().size() << " barras, diagramas " << diagrams << ", seções " << solids << ": " << each << " ms por quadro\n";
            // O que ficou pronto continua valendo: refazer tudo dá a mesma imagem.
            view.setShowLoads(true);
            EXPECT_EQ(view.grab().toImage(), after);
            EXPECT_EQ(view.sceneBakes(), baked + 1);
        }
    // Selecionar muda as cores sem refazer os diagramas.
    const int baked = view.sceneBakes();
    const auto plain = view.grab().toImage();
    s.doc().select({}, {s.doc().model().elements().begin()->first});
    EXPECT_NE(view.grab().toImage(), plain);
    EXPECT_EQ(view.sceneBakes(), baked);
    // Mudar o modelo refaz.
    ASSERT_TRUE(s.doc().analyze());
    view.grab();
    EXPECT_GT(view.sceneBakes(), baked);
}

TEST(FastView, DiagramsLookTheSameInBothPainters) {
    // Na tela, o pintor rápido; numa figura ampliada, os traços do Qt. As duas formas precisam coincidir.
    Screen s(tower(1, 1, 2));
    Canvas3D view(&s.doc());
    view.resize(900, 700);
    view.show();
    view.reset();
    view.setShowLoads(false), view.setShowReactions(false), view.setShowValues(false);
    for (const unsigned diagrams : {static_cast<unsigned>(Canvas3D::BendingMoment), static_cast<unsigned>(Canvas3D::ShearForce)}) {
        view.setDiagrams(diagrams);
        QImage quick(900, 700, QImage::Format_RGB32), slow(900, 700, QImage::Format_RGB32);
        {
            QPainter p(&quick);
            view.paintScene(p);
        }
        {
            QPainter p(&slow);
            p.scale(1.00001, 1.00001);  // qualquer ampliação leva ao outro caminho
            view.paintScene(p);
        }
        double difference = 0;
        int far = 0, inked = 0;
        for (int y = 150; y < 700; ++y)
            for (int x = 0; x < 900; ++x) {
                const QColor a = quick.pixelColor(x, y), b = slow.pixelColor(x, y);
                const int apart = std::max({std::abs(a.red() - b.red()), std::abs(a.green() - b.green()), std::abs(a.blue() - b.blue())});
                difference += apart, far += apart > 110;
                inked += b != QColor(Qt::white);
            }
        ASSERT_GT(inked, 2000);
        EXPECT_LT(difference / inked, 10);
        EXPECT_LT(far, inked / 100);
    }
}
