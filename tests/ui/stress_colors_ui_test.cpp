// Escala de cores antes do detalhamento e avisos de flecha e tensão em 3D.
#include "ui/MainWindow.h"

#include "persistence/ProjectSerializer.h"
#include "ui/DetailDialog.h"

#include <QAction>
#include <QApplication>
#include <QPushButton>
#include <QTemporaryDir>
#include <QCheckBox>
#include <QLabel>
#include <QTest>
#include <gtest/gtest.h>

#include <cstdlib>

using namespace viga::ui;

namespace {
void shot(QWidget* widget, const char* name) {
    if (const char* folder = std::getenv("VIGA_SHOTS")) {
        QTest::qWait(30);
        widget->grab().save(QString("%1/%2.png").arg(folder, name));
    }
}

struct Screen {
    MainWindow w{"inexistente"};
    explicit Screen(const char* file) {
        w.confirmDiscard = [] { return true; };
        w.resize(1400, 850);
        w.show();
        EXPECT_TRUE(QTest::qWaitForWindowExposed(&w));
        EXPECT_TRUE(w.openProject(QString(VIGA_TESTS_DIR) + "/integration/" + file));
        QApplication::processEvents();
        EXPECT_TRUE(w.document()->analyze());
        QApplication::processEvents();
    }
};
}

TEST(StressColorsUi, UndetailedBarsAreColouredByMomentShearAndAxialShare) {
    Screen s("exemplo_portico.viga");
    Canvas& canvas = *s.w.canvas();
    s.w.showPlot(Plot::Moment);
    canvas.fitToModel();
    const auto shares = canvas.stressShares();
    ASSERT_EQ(shares.size(), s.w.document()->model().elements().size());
    double largest = 0;
    for (const auto& [element, share] : shares) largest = std::max(largest, share);
    EXPECT_NEAR(largest, 1.0, 1e-9);
    shot(&canvas, "cores-dmf");
    s.w.showPlot(Plot::Shear);
    EXPECT_FALSE(canvas.stressShares().empty());
    s.w.showPlot(Plot::Axial);
    EXPECT_FALSE(canvas.stressShares().empty());
    s.w.showPlot(Plot::Structure);
    EXPECT_TRUE(canvas.stressShares().empty());
}

TEST(StressColorsUi, SpatialViewColoursBarsAndDiagrams) {
    Screen s("exemplo_3d.viga");
    ASSERT_TRUE(s.w.document()->spatialResults());
    ASSERT_TRUE(s.w.spatialView());
    Canvas3D& view = *s.w.view3d()->canvas();
    auto* box = s.w.findChild<QCheckBox*>("view3dStressColors");
    ASSERT_TRUE(box && box->isChecked());
    view.setDiagrams(Canvas3D::BendingMoment);
    view.fit();
    view.repaint();
    shot(&view, "cores-3d");
    // Sem diagramas, os avisos aparecem junto às barras.
    view.setDiagrams(0);
    view.repaint();
    shot(&view, "avisos-3d");
    shot(&s.w, "avisos-3d-janela");
    const auto& stresses = s.w.document()->stressWarnings();
    const auto& sags = s.w.document()->deflectionWarnings();
    EXPECT_FALSE(stresses.empty() && sags.empty());
    // Barra com aviso: cor de tensão por dentro e contorno roxo em volta. Sem
    // cargas nem deformada, que passam por cima; a vizinhança de cada ponto é
    // varrida porque a suavização das bordas muda de um sistema para outro.
    view.setShowLoads(false);
    view.setShowDeformed(false);
    view.fit();
    const QImage image = view.grab().toImage();
    const double ratio = image.devicePixelRatio();
    const auto& m = s.w.document()->model();
    int scaled = 0, outline = 0;
    for (const auto& w : stresses) {
        const auto& e = m.elements().at(w.element);
        const QPointF a = view.screenOf(m.point3d(e.start)), b = view.screenOf(m.point3d(e.end));
        const QPointF along = (b - a) / std::hypot(b.x() - a.x(), b.y() - a.y()), across(-along.y(), along.x());
        bool inside = false, around = false;
        for (double t : {0.2, 0.3, 0.4, 0.6, 0.7, 0.8})
            for (double side = -7; side <= 7; side += 0.5) {
                const QColor colour = image.pixelColor(((a + (b - a) * t + across * side) * ratio).toPoint());
                for (double share : {0.1, 0.3, 0.5, 0.7, 0.9})
                    inside = inside || colour == Canvas::stressColor(share);
                around = around || colour == Canvas::alertColor(Canvas::Alert::Stress);
            }
        scaled += inside;
        outline += around;
    }
    const int alerted = static_cast<int>(stresses.size());
    EXPECT_GE(scaled * 4, alerted * 3) << scaled << " de " << alerted;
    EXPECT_GE(outline * 4, alerted * 3) << outline << " de " << alerted;
    view.setShowLoads(true);
    box->setChecked(false);
    EXPECT_FALSE(view.stressColors());
}

// A viga de borda do exemplo 3D, detalhada: cores de aproveitamento na vista,
// janela de detalhamento e resumo na aba Resultados.
TEST(Detailing3dUi, BeamIsDetailedFromTheSpatialView) {
    Screen s("exemplo_3d.viga");
    Document& document = *s.w.document();
    int beam = 0;
    for (const auto& [id, e] : document.model().elements())
        if (document.model().level(id)) {
            beam = id;
            break;
        }
    ASSERT_NE(beam, 0);
    document.select({}, {beam}, {});
    QApplication::processEvents();
    s.w.findChild<QAction*>("actionDetail")->trigger();
    QApplication::processEvents();
    auto* dialog = s.w.findChild<DetailDialog*>("detailDialog");
    ASSERT_TRUE(dialog);
    EXPECT_FALSE(dialog->design().stations.empty());
    shot(dialog, "detalhe-3d");
    dialog->findChild<QPushButton*>("detailSave")->click();
    QApplication::processEvents();
    dialog->close();
    ASSERT_EQ(document.model().details().size(), 1u);
    ASSERT_TRUE(document.solved() || document.analyze());
    QApplication::processEvents();
    ASSERT_EQ(document.designs().size(), 1u);
    Canvas3D& view = *s.w.view3d()->canvas();
    view.setDiagrams(Canvas3D::BendingMoment);
    view.fit();
    view.repaint();
    shot(&view, "detalhado-3d");
}

// Viga T em balanço com um braço na ponta: torção, mesa e laterais na janela.
TEST(Detailing3dUi, TeeBeamWithTorsionShowsFlangeAndSideBars) {
    using namespace viga::model;
    viga::persistence::Project project;
    StructuralModel& m = project.model;
    m.addExampleLibrary();
    int section = 0;
    ASSERT_FALSE(m.putSection({0, "T 60x60", 0, 0, "cm2", "cm4", "t", {0.6, 0.6, 0.25, 0.12}, "cm"}, &section));
    for (const Point3 p : {Point3{0, 0, 0}, Point3{3, 0, 0}, Point3{3, 1, 0}}) ASSERT_FALSE(m.addNode3d(p, false));
    ASSERT_FALSE(m.addElement(1, 2));
    ASSERT_FALSE(m.addElement(2, 3));
    ASSERT_FALSE(m.assign({1, 2}, 2, section));
    ASSERT_FALSE(m.setSupport(1, kFixed3d));
    Load load{1, LoadType::PointForce, -20e3};
    load.node = 3;
    ASSERT_TRUE(m.insertLoad(load));
    QTemporaryDir folder;
    const std::string file = folder.filePath("sacada.viga").toStdString();
    viga::persistence::save(file, project);

    MainWindow w{"inexistente"};
    w.confirmDiscard = [] { return true; };
    w.resize(1400, 850);
    w.show();
    ASSERT_TRUE(QTest::qWaitForWindowExposed(&w));
    ASSERT_TRUE(w.openProject(QString::fromStdString(file)));
    Document& document = *w.document();
    ASSERT_TRUE(document.analyze());
    document.select({}, {1}, {});
    w.findChild<QAction*>("actionDetail")->trigger();
    QApplication::processEvents();
    auto* dialog = w.findChild<DetailDialog*>("detailDialog");
    ASSERT_TRUE(dialog);
    const auto& design = dialog->design();
    EXPECT_TRUE(design.ok()) << (design.failures.empty() ? std::string() : design.failures.front());
    EXPECT_GT(design.torsionRatio, 0);
    EXPECT_GT(design.flange.count, 0);
    EXPECT_TRUE(dialog->findChild<QCheckBox*>("detailFlangeBars"));
    shot(dialog, "detalhe-t-torcao");
    dialog->close();
}
