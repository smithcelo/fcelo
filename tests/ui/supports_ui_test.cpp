// Forças centradas no nó, giro dos apoios, reações ocultáveis, atalhos e o aviso
// vermelho de flambagem.
#include "ui/LibraryDialog.h"
#include "ui/MainWindow.h"
#include "visualization/Symbols.h"

#include <QCheckBox>
#include <QAction>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTest>
#include <QTextEdit>
#include <gtest/gtest.h>

#include <cmath>
#include <numbers>

using namespace viga::ui;
namespace model = viga::model;

namespace {
struct Screen {
    MainWindow w{"inexistente"};
    Screen() {
        w.confirmDiscard = [] { return true; };
        doc().confirm = [](const QString&) { return true; };
        w.resize(1200, 750);
        w.show();
        EXPECT_TRUE(QTest::qWaitForWindowExposed(&w));
    }
    Document& doc() { return *w.document(); }
    void action(const char* name) { w.findChild<QAction*>(name)->trigger(); }
    void column(double load) {
        doc().addNode(0, 0);
        doc().addNode(0, 8);
        doc().addElement(1, 2);
        doc().select({}, {1});
        EXPECT_TRUE(doc().assignToSelection(1, 1));
        doc().setSupport({1}, model::kFixed);
        doc().addLoad(model::Load{0, model::LoadType::PointForce, -load}, {0, 8}, {0, 8});
        doc().clearSelection();
        w.canvas()->fitToModel();
    }
    QPointF node(int id) {
        const auto at = doc().model().position(id);
        return w.canvas()->camera().toScreen({at.x, at.y});
    }
    LoadShape shape(int id) {
        for (const auto& s : loadShapes(doc().model(), w.canvas()->camera()))
            if (s.id == id) return s;
        ADD_FAILURE() << "carga sem desenho";
        return {};
    }
    // Pixels de uma cor exata na área de desenho.
    int pixels(QColor color) {
        const QImage image = w.canvas()->grab().toImage();
        int count = 0;
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x) count += image.pixelColor(x, y) == color;
        return count;
    }
};
// Balanço de 8 m, aço, seção 20x40 cm: π²EI/(4L²).
const double kPcr = std::numbers::pi * std::numbers::pi * 200e9 * (0.2 * 0.064 / 12) / (4 * 64);
}

TEST(Marco10Ui, ForcesAlongABarStayCenteredOnTheNode) {
    Screen s;
    s.column(10e3);
    const QPointF top = s.node(2);
    const QLineF down = s.shape(1).arrows.at(0);
    EXPECT_NEAR(down.x1(), top.x(), 0.01);
    EXPECT_NEAR(down.x2(), top.x(), 0.01);
    EXPECT_LT(down.y1(), down.y2());
    EXPECT_LT(down.y2(), top.y());
    // Para cima no topo: a seta sai do nó, acima, sem cobrir o pilar.
    s.doc().addLoad(model::Load{0, model::LoadType::PointForce, 10e3}, {0, 8}, {0, 8});
    const QLineF up = s.shape(2).arrows.at(0);
    EXPECT_NEAR(up.x2(), top.x(), 0.01);
    EXPECT_LT(up.y2(), up.y1());
    EXPECT_LT(up.y1(), top.y());
    // Horizontal na ponta de uma viga, puxando: também na linha do nó.
    s.doc().reset();
    s.doc().addNode(0, 0);
    s.doc().addNode(5, 0);
    s.doc().addElement(1, 2);
    model::Load pull{0, model::LoadType::PointForce, 10e3};
    pull.direction = model::LoadDirection::X;
    s.doc().addLoad(pull, {5, 0}, {5, 0});
    const QLineF out = s.shape(1).arrows.at(0);
    EXPECT_NEAR(out.y1(), s.node(2).y(), 0.01);
    EXPECT_GT(out.x1(), s.node(2).x());
    EXPECT_GT(out.x2(), out.x1());
}

TEST(Marco10Ui, ClickNearTheNodeLoadsTheNode) {
    Screen s;
    s.column(10e3);
    s.doc().setSnap(false, 1);
    s.action("toolForce");
    QTest::mouseClick(s.w.canvas(), Qt::LeftButton, {}, s.node(2).toPoint() + QPoint(3, 11));
    ASSERT_EQ(s.doc().model().loads().size(), 2u);
    EXPECT_EQ(s.doc().model().loads().at(2).node, 2);
}

TEST(Marco10Ui, RotateSupportByKeyAndButton) {
    Screen s;
    s.column(10e3);
    s.doc().setSupport({2}, model::kRoller);
    EXPECT_EQ(s.doc().model().supportFacing(2), model::Facing::Up);
    s.doc().select({}, {}, {}, {2});
    s.w.canvas()->setFocus();
    QTest::keyClick(s.w.canvas(), Qt::Key_G);
    EXPECT_EQ(s.doc().model().supportFacing(2), model::Facing::Right);
    EXPECT_EQ(s.doc().model().supports().at(2), (model::Support{true, false, false}));
    auto* button = s.w.findChild<QPushButton*>("rotateSupport");
    ASSERT_NE(button, nullptr);
    button->click();
    EXPECT_EQ(s.doc().model().supportFacing(2), model::Facing::Down);
    s.action("actionUndo");
    s.action("actionUndo");
    EXPECT_EQ(s.doc().model().supportFacing(2), model::Facing::Up);
    EXPECT_EQ(s.doc().model().supports().at(2), model::kRoller);
}

TEST(Marco10Ui, ReactionsCanBeHidden) {
    Screen s;
    s.column(10e3);
    s.action("actionAnalyze");
    ASSERT_TRUE(s.doc().results());
    const QColor green(20, 130, 60);
    EXPECT_GT(s.pixels(green), 20);
    QTest::keyClick(s.w.canvas(), Qt::Key_V);
    EXPECT_FALSE(s.w.canvas()->showReactions());
    EXPECT_EQ(s.pixels(green), 0);
    EXPECT_TRUE(s.doc().results());  // o cálculo continua lá
    s.action("actionReactions");
    EXPECT_GT(s.pixels(green), 20);
}

TEST(Marco10Ui, HotkeysSelectBeamsAndColumns) {
    Screen s;
    s.column(10e3);
    s.doc().addNode(4, 8);
    s.doc().addElement(2, 3);
    s.w.canvas()->setFocus();
    QTest::keyClick(s.w.canvas(), Qt::Key_V, Qt::ControlModifier | Qt::ShiftModifier);
    EXPECT_EQ(s.doc().selectedElements(), QSet<int>{2});
    QTest::keyClick(s.w.canvas(), Qt::Key_P, Qt::ControlModifier | Qt::ShiftModifier);
    EXPECT_EQ(s.doc().selectedElements(), QSet<int>{1});
    EXPECT_EQ(s.w.findChild<QAction*>("actionGenerateFrame"), nullptr);
}

TEST(Marco10Ui, RedWarningAboveCriticalLoad) {
    Screen s;
    // Valores conferidos à mão, sem o peso das barras.
    s.w.findChild<QCheckBox*>("selfWeight")->setChecked(false);
    s.column(1.25 * kPcr);
    const QColor red(200, 30, 30);
    EXPECT_EQ(s.pixels(red), 0);
    s.action("actionAnalyze");
    ASSERT_TRUE(s.doc().overload());
    auto* banner = s.w.findChild<QLabel*>("overloadBanner");
    ASSERT_NE(banner, nullptr);
    EXPECT_TRUE(banner->isVisible());
    EXPECT_TRUE(banner->text().contains("ACIMA DA CRÍTICA") && banner->text().contains("P1"));
    EXPECT_TRUE(banner->text().contains("0,800"));
    const auto boxes = s.w.canvas()->alertBoxes();
    ASSERT_EQ(boxes.size(), 1);
    EXPECT_EQ(boxes[0].type, Canvas::Alert::Buckling);
    // O permitido em cima, o atuante embaixo, à esquerda do pilar.
    ASSERT_EQ(boxes[0].lines.size(), 2);
    EXPECT_TRUE(boxes[0].lines[0].startsWith("N máximo permitido: "));
    EXPECT_TRUE(boxes[0].lines[1].startsWith("N atuante: "));
    EXPECT_LT(boxes[0].box.right(), s.node(1).x());
    EXPECT_GT(s.pixels(red), 500);
    EXPECT_TRUE(s.w.findChild<QTextEdit*>("results")->toPlainText().contains("CARGA ACIMA DA CRÍTICA"));
    // Editar o modelo tira o aviso junto com os resultados.
    s.doc().addNode(3, 0);
    EXPECT_FALSE(s.doc().overload());
    EXPECT_FALSE(banner->isVisible());
}

TEST(Marco11Ui, StressAndDeflectionHaveTheirOwnWarnings) {
    Screen s;
    s.w.findChild<QCheckBox*>("selfWeight")->setChecked(false);
    // Balanço de 2 m, seção 20x40 cm, aço 250 MPa: σ = 300 MPa na engaste.
    s.doc().addNode(0, 0);
    s.doc().addNode(2, 0);
    s.doc().addElement(1, 2);
    s.doc().select({}, {1});
    ASSERT_TRUE(s.doc().assignToSelection(1, 1));
    s.doc().setSupport({1}, model::kFixed);
    s.doc().addLoad(model::LoadType::PointForce, 2, 2, -800e3);
    s.doc().clearSelection();
    s.w.canvas()->fitToModel();
    s.action("actionAnalyze");
    ASSERT_TRUE(s.doc().results());
    const auto boxes = s.w.canvas()->alertBoxes();
    ASSERT_EQ(boxes.size(), 2);
    EXPECT_EQ(boxes[0].type, Canvas::Alert::Stress);
    EXPECT_EQ(boxes[0].lines[0], "σ máxima permitida: 250,0 MPa");
    EXPECT_EQ(boxes[0].bar, "V1");  // cada caixa diz de que barra é
    EXPECT_TRUE(boxes[0].lines[1].startsWith("σ atuante: 300,0 MPa"));
    EXPECT_EQ(boxes[1].type, Canvas::Alert::Deflection);
    EXPECT_TRUE(boxes[1].lines[0].startsWith("Flecha máxima permitida: 8,0 mm"));
    EXPECT_FALSE(boxes[0].box.intersects(boxes[1].box));
    EXPECT_NE(Canvas::alertColor(Canvas::Alert::Stress), Canvas::alertColor(Canvas::Alert::Buckling));
    auto* stress = s.w.findChild<QLabel*>("stressBanner");
    auto* sag = s.w.findChild<QLabel*>("deflectionBanner");
    EXPECT_TRUE(stress->isVisible() && stress->text().contains("RESISTÊNCIA"));
    EXPECT_TRUE(sag->isVisible() && sag->text().contains("L/250"));
    EXPECT_FALSE(s.w.findChild<QLabel*>("overloadBanner")->isVisible());
    // Barra com os dois problemas aparece nas duas cores.
    EXPECT_GT(s.pixels(Canvas::alertColor(Canvas::Alert::Stress)), 200);
    EXPECT_GT(s.pixels(Canvas::alertColor(Canvas::Alert::Deflection)), 200);
    EXPECT_TRUE(s.w.findChild<QTextEdit*>("results")->toPlainText().contains("Verificações de limite"));
}

TEST(Marco11Ui, DeflectionLimitIsEditable) {
    Screen s;
    s.doc().addNode(0, 0);
    s.doc().addNode(6, 0);
    s.doc().addElement(1, 2);
    s.doc().select({}, {1});
    ASSERT_TRUE(s.doc().assignToSelection(1, 1));
    s.doc().setSupport({1}, model::kPinned);
    s.doc().setSupport({2}, model::kRoller);
    s.doc().addLoad(model::Load{0, model::LoadType::Distributed, -379259}, {0, 0}, {6, 0});  // δ ≈ 30 mm
    s.action("actionAnalyze");
    auto* sag = s.w.findChild<QLabel*>("deflectionBanner");
    EXPECT_TRUE(sag->isVisible());
    auto* limit = s.w.findChild<QLineEdit*>("deflectionRatio");
    ASSERT_NE(limit, nullptr);
    EXPECT_EQ(limit->text(), "250");
    const auto type = [&](const QString& text) {
        limit->setFocus();
        limit->selectAll();
        QTest::keyClicks(limit, text);
        QTest::keyClick(limit, Qt::Key_Return);
    };
    type("150");  // 40 mm: passa
    EXPECT_EQ(s.doc().analysisOptions().deflectionRatio, 150);
    ASSERT_TRUE(s.doc().results());
    EXPECT_FALSE(sag->isVisible());
    type("500");
    EXPECT_TRUE(sag->isVisible() && sag->text().contains("L/500"));
    type("0,5");  // recusado
    EXPECT_EQ(s.doc().analysisOptions().deflectionRatio, 500);
    EXPECT_EQ(limit->text(), "500");
}

TEST(Marco11Ui, MaterialDialogEditsStrength) {
    Screen s;
    LibraryDialog d(&s.doc(), LibraryDialog::Kind::Materials);
    auto* tension = d.findChild<QLineEdit*>("strengthTension");
    auto* compression = d.findChild<QLineEdit*>("strengthCompression");
    ASSERT_TRUE(tension && compression);
    EXPECT_EQ(tension->text(), "250");  // aço de exemplo
    tension->setText("300,5");
    compression->clear();
    d.findChild<QPushButton*>("updateItem")->click();
    EXPECT_DOUBLE_EQ(s.doc().model().materials().at(1).strengthTension, 300.5e6);
    EXPECT_EQ(s.doc().model().materials().at(1).strengthCompression, 0);
    tension->setText("abc");
    d.findChild<QPushButton*>("updateItem")->click();
    EXPECT_DOUBLE_EQ(s.doc().model().materials().at(1).strengthTension, 300.5e6);
}
