// Lajes de contorno livre na tela: desenhar em balanço e em L, abrir vão, ver o cálculo por malha,
// e o giro leve da vista 3D.
#include "ui/MainWindow.h"
#include "ui/ResultsText.h"
#include "ui/SlabDialog.h"
#include "ui/View3D.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPushButton>
#include <QTableWidget>
#include <QTest>
#include <QTextEdit>
#include <gtest/gtest.h>

#include <cstdlib>

using namespace viga::ui;
namespace model = viga::model;

namespace {
void shot(QWidget* widget, const char* name) {
    QApplication::processEvents();
    if (const char* folder = std::getenv("VIGA_SHOTS")) widget->grab().save(QString("%1/%2.png").arg(folder, name));
}

struct Screen {
    MainWindow w{"inexistente"};
    int column = 0, beam = 0, concrete = 0;
    Screen() {
        w.confirmDiscard = [] { return true; };
        doc().confirm = [](const QString&) { return true; };
        w.resize(1400, 850);
        w.show();
        EXPECT_TRUE(QTest::qWaitForWindowExposed(&w));
        model::StructuralModel m;
        EXPECT_FALSE(m.putMaterial({0, "C25", 25e9, "GPa", 2.6e6, 25e6, 25e3, 0.2}, &concrete));
        EXPECT_FALSE(m.putSection({0, "V", 0, 0, "cm2", "cm4", "rectangle", {0.2, 0.5}, "cm"}, &beam));
        EXPECT_FALSE(m.putSection({0, "P", 0, 0, "cm2", "cm4", "rectangle", {0.3, 0.3}, "cm"}, &column));
        doc().restore(m);
    }
    Document& doc() { return *w.document(); }
    Canvas3D* canvas() { return w.view3d()->canvas(); }
    // Piso em L na cota 3: 8 × 8 m sem o quadrado de 4 m do canto.
    void corner() {
        auto m = doc().model();
        const auto node = [&](double x, double y, double z) {
            if (const auto found = m.nodeAtPoint({x, y, z})) return *found;
            int id = 0;
            EXPECT_FALSE(m.addNode3d({x, y, z}, false, &id));
            return id;
        };
        const auto bar = [&](int a, int b, int section) {
            int id = 0;
            EXPECT_FALSE(m.addElement(a, b, &id));
            EXPECT_FALSE(m.assign({id}, concrete, section));
        };
        const std::vector<std::pair<double, double>> at{{0, 0}, {4, 0}, {8, 0}, {8, 4}, {4, 4}, {4, 8}, {0, 8}, {0, 4}};
        for (const auto& [x, y] : at) {
            bar(node(x, y, 0), node(x, y, 3), column);
            EXPECT_FALSE(m.setSupport(node(x, y, 0), model::kFixed3d));
        }
        for (std::size_t i = 0; i < at.size(); ++i) {
            const auto &a = at[i], &b = at[(i + 1) % at.size()];
            bar(node(a.first, a.second, 3), node(b.first, b.second, 3), beam);
        }
        doc().restore(m);
        EXPECT_TRUE(doc().model().spatial());
        QApplication::processEvents();
    }
    void click(const char* name) {
        auto* b = w.findChild<QAction*>(name);
        ASSERT_NE(b, nullptr) << name;
        b->trigger();
    }
    void at(double x, double y, double z = 3) {
        canvas()->setLock(Canvas3D::X, x, false), canvas()->setLock(Canvas3D::Y, y, false), canvas()->setLock(Canvas3D::Z, z, true);
        EXPECT_TRUE(canvas()->confirm());
    }
    void key(Qt::Key k) { QTest::keyClick(canvas(), k); }
};
}

TEST(FreeSlabUi, DrawnCornerByCorner) {
    Screen s;
    s.corner();
    s.click("toolSlab");
    EXPECT_TRUE(s.w.spatialView());
    EXPECT_EQ(s.canvas()->tool(), Canvas::Tool::AddSlab);
    for (const auto& [x, y] : std::vector<std::pair<double, double>>{{0, 0}, {8, 0}, {8, 4}, {4, 4}, {4, 8}, {0, 8}}) s.at(x, y);
    EXPECT_EQ(s.canvas()->slabPath().size(), 6u);
    EXPECT_TRUE(s.canvas()->confirm());  // Enter fecha
    ASSERT_EQ(s.doc().model().slabs().size(), 1u);
    EXPECT_TRUE(s.canvas()->slabPath().empty());
    const auto d = s.doc().slabDesigns().front();
    ASSERT_TRUE(d.errors.empty()) << d.errors.front();
    EXPECT_TRUE(d.meshed);
    EXPECT_NEAR(d.region.area(), 48, 1e-6);
    EXPECT_EQ(s.doc().selectedSlabs(), QSet<int>{d.id});
    s.canvas()->setSolids(31);
    s.canvas()->fit();
    shot(&s.w, "laje_em_l");
    QString said;
    QObject::connect(&s.doc(), &Document::message, [&](const QString& text) { said = text; });
    // Um retângulo por dois cantos em diagonal, dentro dela: abertura.
    s.at(1, 1), s.at(2.5, 2);
    ASSERT_EQ(s.doc().model().slabs().size(), 1u);
    ASSERT_EQ(s.doc().model().slabs().begin()->second.openings.size(), 1u);
    EXPECT_NEAR(s.doc().slabDesigns().front().region.area(), 46.5, 1e-6);
    EXPECT_TRUE(said.contains(QString("L%1.").arg(d.id))) << said.toStdString();
    // O painel mostra a laje e fecha as aberturas.
    QApplication::processEvents();
    EXPECT_NE(s.w.findChild<QLineEdit*>("slabPanelEdge"), nullptr);
    auto* fill = s.w.findChild<QPushButton*>("slabPanelFill");
    ASSERT_NE(fill, nullptr);
    shot(&s.w, "laje_em_l_abertura");
    s.doc().undoStack()->undo();
    EXPECT_TRUE(s.doc().model().slabs().begin()->second.openings.empty());
    s.doc().undoStack()->undo();
    EXPECT_TRUE(s.doc().model().slabs().empty());
}

TEST(FreeSlabUi, CantileverLoadsTheBeamsAndIsReported) {
    Screen s;
    s.corner();
    s.click("toolSlab");
    s.at(0, 0), s.at(4, -1.2);
    ASSERT_EQ(s.doc().model().slabs().size(), 1u);
    const int id = s.doc().model().slabs().begin()->first;
    s.doc().changeSlabs({id}, [](model::Slab& slab) { slab.edgeLoad = 2e3, slab.thickness = 0.15; });
    ASSERT_TRUE(s.doc().analyze());
    const auto d = s.doc().slabDesigns().front();
    EXPECT_TRUE(d.cantilever);
    EXPECT_NEAR(d.gammaN, 1.2, 1e-9);
    const QString report = slabReportHtml(s.doc().model(), d);
    EXPECT_TRUE(report.contains("por malha"));
    EXPECT_TRUE(report.contains("junto a y = 0,00"));
    EXPECT_TRUE(report.contains("γn = 1,20"));
    s.canvas()->setSolids(31);
    s.canvas()->fit();
    shot(&s.w, "laje_em_balanco");
}

TEST(FreeSlabUi, WrongClicksAreExplainedAndEscapeStepsBack) {
    Screen s;
    s.corner();
    QString said;
    QObject::connect(&s.doc(), &Document::message, [&](const QString& text) { said = text; });
    s.click("toolSlab");
    s.at(0, 0), s.at(8, 0);
    s.at(6, 3);
    EXPECT_TRUE(said.contains("alinhe")) << said.toStdString();
    EXPECT_EQ(s.canvas()->slabPath().size(), 2u);
    s.at(8, 4, 0);
    EXPECT_TRUE(said.contains("mesma cota")) << said.toStdString();
    s.key(Qt::Key_Escape);
    EXPECT_EQ(s.canvas()->slabPath().size(), 1u);
    s.key(Qt::Key_Escape);
    EXPECT_TRUE(s.canvas()->slabPath().empty());
    // Sem nó nenhum na cota.
    s.at(0, 0, 7), s.at(2, 2, 7);
    EXPECT_TRUE(s.doc().model().slabs().empty());
    EXPECT_TRUE(said.contains("nenhum nó")) << said.toStdString();
}

TEST(FreeSlabUi, DialogCreatesIrregularBaysAndSwitchesTheMethod) {
    Screen s;
    s.corner();
    SlabDialog dialog(&s.doc());
    dialog.show();
    const auto find = [&](const char* name) { return dialog.findChild<QPushButton*>(name); };
    dialog.findChild<QLineEdit*>("slabThickness")->setText("14");
    find("slabCreate")->click();
    EXPECT_TRUE(s.doc().model().slabs().empty());  // sem a opção, vão em L fica de fora
    dialog.findChild<QCheckBox*>("slabIrregular")->setChecked(true);
    find("slabCreate")->click();
    ASSERT_EQ(s.doc().model().slabs().size(), 1u);
    auto* table = dialog.findChild<QTableWidget*>("slabTable");
    EXPECT_TRUE(table->item(0, 2)->text().contains("48,00 m²")) << table->item(0, 2)->text().toStdString();
    dialog.select(s.doc().model().slabs().begin()->first);
    QApplication::processEvents();
    shot(&dialog, "janela_laje_em_l");
    dialog.findChild<QComboBox*>("slabQuantity")->setCurrentIndex(2);
    QApplication::processEvents();
    shot(&dialog, "janela_laje_em_l_mx");
    // Aplicar dados não mexe no contorno.
    const auto outline = s.doc().model().slabs().begin()->second.outline;
    dialog.findChild<QLineEdit*>("slabEdgeLoad")->setText("1,5");
    find("slabApply")->click();
    EXPECT_EQ(s.doc().model().slabs().begin()->second.outline, outline);
    EXPECT_DOUBLE_EQ(s.doc().model().slabs().begin()->second.edgeLoad, 1500);
    // A escolha do método vale no projeto e no menu.
    dialog.findChild<QCheckBox*>("slabMeshAll")->setChecked(true);
    EXPECT_TRUE(s.doc().analysisOptions().slabMesh);
    EXPECT_TRUE(s.w.findChild<QAction*>("actionSlabMesh")->isChecked());
    s.click("actionSlabMesh");
    EXPECT_FALSE(s.doc().analysisOptions().slabMesh);
}

TEST(FreeSlabUi, TurningALargeModelSkipsTextsUntilReleased) {
    Screen s;
    auto m = s.doc().model();
    for (int i = 0; i < 130; ++i) {
        int a = 0, b = 0, id = 0;
        ASSERT_FALSE(m.addNode3d({i * 1.0, 0, 0}, false, &a));
        ASSERT_FALSE(m.addNode3d({i * 1.0, 2, 3}, false, &b));
        ASSERT_FALSE(m.addElement(a, b, &id));
        ASSERT_FALSE(m.assign({id}, s.concrete, s.beam));
    }
    s.doc().restore(m);
    if (!s.w.spatialView()) s.w.setSpatialView(true);
    auto* c = s.canvas();
    EXPECT_FALSE(c->lightFrame());
    const auto camera = c->grab().toImage();
    QTest::mousePress(c, Qt::RightButton, {}, {300, 300});
    QMouseEvent move(QEvent::MouseMove, QPointF(330, 310), c->mapToGlobal(QPointF(330, 310)), Qt::NoButton, Qt::RightButton, Qt::NoModifier);
    QApplication::sendEvent(c, &move);
    EXPECT_TRUE(c->lightFrame());
    c->grab();
    QTest::mouseRelease(c, Qt::RightButton, {}, {330, 310});
    EXPECT_FALSE(c->lightFrame());
    EXPECT_NE(c->grab().toImage(), camera);
}
