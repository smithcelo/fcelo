// Fundações novas na janela, vigas baldrame, teclas das vistas no 3D, botão do painel de
// propriedades e rolagem no detalhamento.
#include "core/materials/Presets.h"
#include "ui/DetailDialog.h"
#include "ui/DetailViews.h"
#include "ui/FootingDialog.h"
#include "ui/GroundBeamDialog.h"
#include "ui/MainWindow.h"
#include "ui/Report.h"
#include "ui/SheetExport.h"
#include "ui/View3D.h"

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDockWidget>
#include <QFile>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTextEdit>
#include <gtest/gtest.h>

#include <cstdlib>

using namespace viga;
using namespace viga::ui;
using model::FootingKind;

namespace {
struct Site {
    MainWindow w{"inexistente"};
    int c25 = 0;
    Site() {
        w.confirmDiscard = [] { return true; };
        doc().confirm = [](const QString&) { return true; };
        w.resize(1500, 900);
        w.show();
        EXPECT_TRUE(QTest::qWaitForWindowExposed(&w));
    }
    Document& doc() { return *w.document(); }
    Canvas3D& view() { return *w.findChild<View3D*>()->canvas(); }
    QAction* action(const char* name) { return w.findChild<QAction*>(name); }
    void shot(QWidget* widget, const char* name) {
        if (const char* folder = std::getenv("VIGA_SHOTS")) widget->grab().save(QString("%1/%2.png").arg(folder, name));
    }
    // Um piso: pilares em x = 0, 5 e 7 e y = 0 e 5, com vigas e carga.
    void raise() {
        auto m = doc().model();
        for (const auto& item : model::presetMaterials())
            if (item.name.find("C25") != std::string::npos) ASSERT_FALSE(m.putMaterial(item, &c25));
        const int column = sizing::sectionFor(m, {0.25, 0.30}), beam = sizing::sectionFor(m, {0.20, 0.50});
        const auto node = [&](double x, double y, double z) {
            if (const auto found = m.nodeAtPoint({x, y, z})) return *found;
            int id = 0;
            EXPECT_FALSE(m.addNode3d({x, y, z}, false, &id));
            return id;
        };
        const auto bar = [&](int a, int b, int section) {
            int id = 0;
            EXPECT_FALSE(m.addElement(a, b, &id));
            EXPECT_FALSE(m.assign({id}, c25, section));
            return id;
        };
        const double xs[] = {0, 5, 7};
        for (double x : xs)
            for (double y : {0.0, 5.0}) {
                bar(node(x, y, 0), node(x, y, 3), column);
                ASSERT_FALSE(m.setSupport(node(x, y, 0), model::kFixed3d));
                model::Load load{0, model::LoadType::PointForce, -400e3};
                load.direction = model::LoadDirection::Y;
                ASSERT_FALSE(m.addLoadOnNode(load, node(x, y, 3)));
            }
        for (double y : {0.0, 5.0})
            for (int i = 0; i < 2; ++i) bar(node(xs[i], y, 3), node(xs[i + 1], y, 3), beam);
        for (double x : xs) bar(node(x, 0, 3), node(x, 5, 3), beam);
        doc().restore(m);
        ASSERT_TRUE(doc().analyze());
    }
    int at(double x, double y) { return *doc().model().nodeAtPoint({x, y, 0}); }
};
}

TEST(FoundationUi, EveryKindIsCreatedDrawnListedAndUndone) {
    Site s;
    s.raise();
    s.action("actionFootings")->trigger();
    auto* dialog = s.w.findChild<FootingDialog*>("footingDialog");
    ASSERT_NE(dialog, nullptr);
    auto* kind = dialog->findChild<QComboBox*>("footingKind");
    auto* create = dialog->findChild<QPushButton*>("footingCreate");
    const auto shown = [&](const char* name) { return dialog->findChild<QWidget*>(name)->isVisibleTo(dialog); };
    dialog->findChild<QLineEdit*>("footingSoil")->setText("250");
    // Divisa à esquerda: os dois pilares de x = 0, cada um com o interno alinhado.
    kind->setCurrentIndex(1);
    EXPECT_TRUE(shown("footingLimitSide") && shown("footingBeamHeight") && shown("footingGap"));
    EXPECT_FALSE(shown("footingPile") || shown("footingSubgrade"));
    create->click();
    ASSERT_EQ(s.doc().model().footings().size(), 2u);
    for (const auto& [id, f] : s.doc().model().footings()) {
        EXPECT_EQ(f.kind, FootingKind::Boundary);
        EXPECT_NEAR(s.doc().model().point3d(f.partner).x, 5, 1e-9);
        const auto& d = s.doc().footingDesigns().at(id);
        EXPECT_TRUE(d.ok()) << (d.failures.empty() ? "" : d.failures.front());
        EXPECT_GT(d.lift, 0);
    }
    EXPECT_TRUE(dialog->findChild<QTextEdit*>("footingReport")->toPlainText().contains("viga de equilíbrio"));
    s.shot(dialog, "fundacao_divisa");
    // Associada para x = 5 e 7 em y = 0.
    kind->setCurrentIndex(2);
    const auto choose = [&](const char* name, int node) {
        auto* box = dialog->findChild<QComboBox*>(name);
        box->setCurrentIndex(box->findData(node));
        EXPECT_GE(box->currentIndex(), 0);
    };
    choose("footingColumn", s.at(5, 0)), choose("footingOther", s.at(7, 0));
    create->click();
    ASSERT_EQ(s.doc().model().footings().size(), 3u);
    EXPECT_EQ(s.doc().model().footings().rbegin()->second.kind, FootingKind::Combined);
    EXPECT_TRUE(s.doc().footingDesigns().rbegin()->second.ok());
    s.shot(dialog, "fundacao_associada");
    // Blocos nos que sobraram, com o número de estacas automático.
    kind->setCurrentIndex(3);
    EXPECT_TRUE(shown("footingPile") && shown("footingTurned"));
    EXPECT_FALSE(shown("footingSoil") || shown("footingA"));
    dialog->findChild<QComboBox*>("footingPiles")->setCurrentIndex(0);
    dialog->findChild<QLineEdit*>("footingPileLoad")->setText("300");
    create->click();
    ASSERT_EQ(s.doc().model().footings().size(), 5u);
    int caps = 0;
    for (const auto& [id, f] : s.doc().model().footings())
        if (f.kind == FootingKind::PileCap) {
            ++caps;
            const auto& d = s.doc().footingDesigns().at(id);
            EXPECT_TRUE(d.ok()) << (d.failures.empty() ? "" : d.failures.front());
            EXPECT_LE(d.pilePeak, 300e3 * (1 + 1e-6));
            EXPECT_GE(f.piles, 2);
        }
    EXPECT_EQ(caps, 2);
    s.shot(dialog, "fundacao_bloco");
    // Memorial, planilha, 3D e pranchas.
    const QString report = reportHtml(s.doc(), {}, 700), csv = resultsCsv(s.doc());
    for (const char* piece : {"viga de rigidez", "bloco sobre", "tirante"}) EXPECT_TRUE(report.contains(QString::fromUtf8(piece))) << piece;
    EXPECT_TRUE(csv.contains("BLOCOS SOBRE ESTACAS"));
    std::set<std::string> texts;
    for (const auto& sheet : sheetsOf(s.doc())) {
        const auto box = sheet.drawing.bounds();
        EXPECT_GE(box.x0, -1e-6);
        EXPECT_LE(box.x1, sheet.width + 1e-6);
        for (const auto& text : sheet.drawing.texts) texts.insert(text.text);
    }
    EXPECT_TRUE(texts.count("ARMAÇÃO DAS FUNDAÇÕES 1") || texts.count("ARMAÇÃO DAS FUNDAÇÕES"));
    const auto has = [&](const char* piece) {
        return std::any_of(texts.begin(), texts.end(), [&](const auto& text) { return text.find(piece) != std::string::npos; });
    };
    EXPECT_TRUE(has("Viga da S") && has("tirante") && has("B4"));
    s.view().setSolids(Canvas3D::AllSolids);
    s.view().fit();
    QApplication::processEvents();
    s.shot(&s.view(), "fundacoes_3d");
    // Cada criação desfaz de uma vez, e o arquivo guarda tudo.
    QTemporaryDir folder;
    const QString file = folder.filePath("f.viga");
    ASSERT_TRUE(s.doc().save(file));
    const auto kept = s.doc().model().footings();
    s.doc().undoStack()->undo();
    EXPECT_EQ(s.doc().model().footings().size(), 3u);
    ASSERT_TRUE(s.doc().open(file));
    EXPECT_EQ(s.doc().model().footings(), kept);
}

TEST(FoundationUi, InnerFootingIsCheckedWithAndWithoutTheStrapRelief) {
    Site s;
    s.raise();
    model::Footing f;
    f.material = s.c25, f.soil = 250e3;
    ASSERT_EQ(s.doc().createFootings(f, {s.at(5, 0)}), 1);
    const int inner = s.doc().model().footingAt(s.at(5, 0));
    const double before = s.doc().footingDesigns().at(inner).peak;
    f.kind = FootingKind::Boundary, f.node = 0;
    ASSERT_EQ(s.doc().createFootings(f, {s.at(0, 0)}, 0), 1);
    // O alívio não conta a favor: a tensão que manda continua a mesma.
    EXPECT_NEAR(s.doc().footingDesigns().at(inner).peak, before, 1);
}

TEST(FoundationUi, GroundBeamsAreCreatedDetailedAndLoaded) {
    Site s;
    s.raise();
    s.action("actionGroundBeams")->trigger();
    auto* dialog = s.w.findChild<GroundBeamDialog*>("groundBeamDialog");
    ASSERT_NE(dialog, nullptr);
    dialog->findChild<QLineEdit*>("groundWallHeight")->setText("2,8");
    auto* material = dialog->findChild<QComboBox*>("groundMaterial");
    material->setCurrentIndex(material->findData(s.c25));
    s.shot(dialog, "baldrame");
    const auto bars = s.doc().model().elements().size(), loads = s.doc().model().loads().size();
    dialog->findChild<QPushButton*>("groundCreate")->click();
    EXPECT_EQ(s.doc().model().elements().size(), bars + 7);  // 4 em X e 3 em Y
    EXPECT_EQ(s.doc().model().loads().size(), loads + 7);
    ASSERT_TRUE(s.doc().solved());
    // Uma viga por alinhamento, com 4 cm de cobrimento.
    ASSERT_EQ(s.doc().model().details().size(), 5u);
    for (const auto& [id, d] : s.doc().model().details()) EXPECT_NEAR(d.params.cover, 0.04, 1e-12);
    for (const auto& [id, d] : s.doc().designs()) EXPECT_TRUE(d.errors.empty());
    s.doc().undoStack()->undo();
    EXPECT_EQ(s.doc().model().elements().size(), bars);
}

TEST(ShortcutsUi, NumberKeysChangeThePlotIn3dToo) {
    Site s;
    s.raise();
    ASSERT_TRUE(s.w.spatialView());
    s.action("toolSelect")->trigger();
    s.view().setFocus();
    const std::pair<Qt::Key, const char*> keys[] = {{Qt::Key_2, "plotShear"}, {Qt::Key_3, "plotMoment"}, {Qt::Key_4, "plotAxial"},
                                                    {Qt::Key_5, "plotDeformed"}, {Qt::Key_1, "plotStructure"}};
    for (const auto& [key, name] : keys) {
        QTest::keyClick(&s.view(), key);
        EXPECT_TRUE(s.action(name)->isChecked()) << name;
    }
    QTest::keyClick(&s.view(), Qt::Key_3, Qt::KeypadModifier);
    EXPECT_TRUE(s.action("plotMoment")->isChecked()) << "teclado numérico";
    EXPECT_TRUE(s.w.findChild<QLineEdit*>("coordX")->text().isEmpty());
    // Desenhando, o número continua sendo coordenada.
    s.action("toolNode")->trigger();
    s.view().setFocus();
    QTest::keyClick(&s.view(), Qt::Key_2);
    EXPECT_EQ(s.w.findChild<QLineEdit*>("coordX")->text(), "2");
}

TEST(PanelsUi, PropertiesComeBackByButtonAndKey) {
    Site s;
    s.raise();
    auto* dock = s.w.findChild<QDockWidget*>("propertiesDock");
    auto* button = s.action("actionProperties");
    ASSERT_NE(button, nullptr);
    EXPECT_TRUE(dock->isVisible() && button->isChecked());
    dock->close();
    EXPECT_FALSE(dock->isVisible() || button->isChecked());
    s.doc().select({}, {1});
    button->trigger();
    EXPECT_TRUE(dock->isVisible() && button->isChecked());
    EXPECT_NE(dock->findChild<QComboBox*>("elementSection"), nullptr) << "a seção da barra escolhida volta a poder mudar";
    QTest::keyClick(&s.w, Qt::Key_F4);
    EXPECT_FALSE(dock->isVisible());
    QTest::keyClick(&s.w, Qt::Key_F4);
    EXPECT_TRUE(dock->isVisible());
    // Atrás da aba Grupos, o botão traz para a frente em vez de fechar.
    s.action("actionGroups")->trigger();
    QApplication::processEvents();
    EXPECT_FALSE(button->isChecked());
    button->trigger();
    QApplication::processEvents();
    EXPECT_TRUE(button->isChecked());
    EXPECT_FALSE(dock->visibleRegion().isEmpty());
}

TEST(DetailUi, LongDrawingsScrollDownToTheMoments) {
    Site s;
    s.raise();
    int beam = 0;
    for (const auto& [id, e] : s.doc().model().elements())
        if (s.doc().model().level(id)) beam = id;
    s.doc().select({}, {beam});
    s.action("actionDetail")->trigger();
    auto* dialog = s.w.findChild<DetailDialog*>("detailDialog");
    ASSERT_NE(dialog, nullptr);
    dialog->resize(980, 520);
    QApplication::processEvents();
    auto* drawing = dialog->findChild<BeamElevation*>("beamElevation");
    auto* area = qobject_cast<QScrollArea*>(drawing->parentWidget()->parentWidget());
    ASSERT_NE(area, nullptr);
    // As posições, a viga e 170 px de diagrama.
    EXPECT_GE(drawing->height(), 170 + 19 * (3 + static_cast<int>(dialog->design().positions.size())) + 100);
    EXPECT_LT(area->viewport()->height(), drawing->height());
    auto* bar = area->verticalScrollBar();
    EXPECT_GT(bar->maximum(), 0);
    bar->setValue(bar->maximum());
    QApplication::processEvents();
    EXPECT_FALSE(drawing->visibleRegion().boundingRect().bottom() < drawing->height() - 5) << "o fim do diagrama aparece";
    s.shot(dialog, "detalhamento_rolagem");
    // Janela grande: sem rolagem.
    dialog->resize(1500, 1100);
    QApplication::processEvents();
    EXPECT_EQ(bar->maximum(), 0);
}
