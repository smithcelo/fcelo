// Esqueleto, grupos de barras e resolução do memorial.
#include "persistence/ProjectSerializer.h"
#include "ui/DetailViews.h"
#include "ui/GroupPanel.h"
#include "ui/MainWindow.h"
#include "ui/Report.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QLabel>
#include <QTreeWidget>
#include <QMenu>
#include <QToolButton>
#include <QPainter>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTest>
#include <gtest/gtest.h>

#include <cstdlib>

using namespace viga::ui;
namespace model = viga::model;

namespace {
void shot(QWidget* widget, const char* name) {
    QApplication::processEvents();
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
    Canvas3D& view() { return *w.view3d()->canvas(); }
    void act(const char* name) {
        auto* a = w.findChild<QAction*>(name);
        ASSERT_TRUE(a) << name;
        a->trigger();
        QApplication::processEvents();
    }
    void press(const char* name) {
        auto* b = w.findChild<QPushButton*>(name);
        ASSERT_TRUE(b) << name;
        ASSERT_TRUE(b->isEnabled()) << name;
        b->click();
        QApplication::processEvents();
    }
    QTreeWidgetItem* row(const QString& key) {
        QApplication::processEvents();
        auto* item = w.findChild<GroupPanel*>("groupPanel")->itemOf(key);
        EXPECT_NE(item, nullptr) << key.toStdString();
        return item;
    }
    // Uma linha, ou várias para cruzar.
    void choose(const QStringList& keys) {
        QApplication::processEvents();
        w.findChild<QTreeWidget*>("groupList")->clearSelection();
        for (const auto& key : keys) row(key)->setSelected(true);
    }
    void bar(model::Point3 a, model::Point3 b, int section) {
        EXPECT_TRUE(doc().addBar(a, b));
        const int id = doc().model().elements().rbegin()->first;
        doc().select({}, {id});
        EXPECT_TRUE(doc().assignToSelection(2, section));
        doc().clearSelection();
    }
    // Pilares 1 a 4, vigas de contorno 5 a 8, viga interna 9 (entre as de fora) e laje dos dois lados.
    void floor() {
        EXPECT_TRUE(doc().putSection({0, "P", 0, 0, "cm2", "cm4", "rectangle", {0.2, 0.4}, "cm"}));
        const int column = doc().model().sections().rbegin()->first;
        EXPECT_TRUE(doc().putSection({0, "V", 0, 0, "cm2", "cm4", "rectangle", {0.15, 0.4}, "cm"}));
        const int beam = doc().model().sections().rbegin()->first;
        for (double x : {0.0, 6.0})
            for (double y : {0.0, 4.0}) bar({x, y, 0}, {x, y, 3}, column);
        for (double y : {0.0, 4.0}) bar({0, y, 3}, {6, y, 3}, beam);
        for (double x : {0.0, 6.0}) bar({x, 0, 3}, {x, 4, 3}, beam);
        QSet<int> base;
        for (const auto& [id, n] : doc().model().nodes())
            if (std::abs(n.y) < 1e-9) base.insert(id);
        EXPECT_TRUE(doc().setSupport(base, model::kFixed3d));
        bar({3, 0, 3}, {3, 4, 3}, beam);
        EXPECT_TRUE(doc().createSlabs({0, {}, 2}));
    }
    // Sempre do mesmo tamanho: as faixas de aviso da janela mudam a área do desenho.
    QImage scene() {
        view().resize(900, 600);
        view().fit();
        QImage out(view().size(), QImage::Format_RGB32);
        QPainter p(&out);
        view().paintScene(p);
        return out;
    }
};
}

// O defeito relatado: depois do F5, "Estrutura" ainda mostrava a deformada.
TEST(Skeleton, StructureViewNeverBringsTheDeformedShapeBack) {
    Screen s;
    s.floor();
    s.act("actionAnalyze");
    ASSERT_TRUE(s.doc().spatialResults());
    EXPECT_FALSE(s.view().showDeformed());
    auto* box = s.w.findChild<QCheckBox*>("view3dDeformed");
    EXPECT_FALSE(box->isChecked());
    s.w.showPlot(Plot::Moment);
    s.w.showPlot(Plot::Structure);
    EXPECT_FALSE(s.view().showDeformed());
    // Só aparece a pedido, pela vista Elástica ou pela caixa...
    s.w.showPlot(Plot::Deformed);
    EXPECT_TRUE(s.view().showDeformed());
    EXPECT_TRUE(box->isChecked());
    s.w.showPlot(Plot::Structure);
    EXPECT_FALSE(s.view().showDeformed());
    box->click();
    EXPECT_TRUE(s.view().showDeformed());
    // ...e um novo cálculo respeita a escolha.
    box->click();
    s.act("actionAnalyze");
    EXPECT_FALSE(s.view().showDeformed());
}

TEST(Skeleton, SpatialSkeletonIsTheSameDrawingBeforeAndAfterCalculating) {
    Screen s;
    s.floor();
    s.act("actionSkeleton");
    ASSERT_TRUE(s.view().skeleton());
    const QImage before = s.scene();
    s.act("actionAnalyze");
    ASSERT_TRUE(s.doc().spatialResults());
    ASSERT_TRUE(s.view().skeleton()) << "calcular não desfaz a escolha";
    EXPECT_TRUE(s.scene() == before) << "nenhum resultado, carga ou aviso no desenho";
    shot(&s.w, "esqueleto-3d");
    s.act("actionSkeleton");
    EXPECT_FALSE(s.scene() == before);
    // Com diagramas ligados, alternar esconde e devolve.
    s.view().setDiagrams(Canvas3D::BendingMoment);
    s.act("actionSkeleton");
    EXPECT_TRUE(s.scene() == before);
    s.act("actionSkeleton");
    EXPECT_EQ(s.view().diagrams(), unsigned(Canvas3D::BendingMoment));
    // Pedir uma vista de resultados sai do esqueleto.
    s.act("actionSkeleton");
    s.w.showPlot(Plot::Shear);
    EXPECT_FALSE(s.view().skeleton());
    EXPECT_FALSE(s.w.findChild<QAction*>("actionSkeleton")->isChecked());
}

TEST(Skeleton, PlaneDrawingHidesEverythingAndGoesBackToTheDiagram) {
    Screen s;
    ASSERT_TRUE(s.w.openProject(QString(VIGA_TESTS_DIR) + "/integration/exemplo_portico.viga"));
    ASSERT_TRUE(s.doc().analyze());
    s.w.showPlot(Plot::Moment);
    s.act("actionSkeleton");
    EXPECT_EQ(s.w.canvas()->plot(), Plot::Structure);
    EXPECT_TRUE(s.w.canvas()->skeleton());
    EXPECT_TRUE(s.w.canvas()->alertBoxes().isEmpty());
    const auto picture = [&] {
        QImage out(s.w.canvas()->size(), QImage::Format_RGB32);
        QPainter p(&out);
        s.w.canvas()->paintScene(p);
        return out;
    };
    const QImage calculated = picture();
    s.act("actionSkeleton");
    EXPECT_EQ(s.w.canvas()->plot(), Plot::Moment);
    EXPECT_FALSE(s.w.canvas()->skeleton());
    // O mesmo desenho sem nenhum resultado.
    s.act("actionSkeleton");
    s.doc().setAnalysisOptions([&] { auto o = s.doc().analysisOptions(); o.deflectionRatio = 123; return o; }());
    EXPECT_TRUE(picture() == calculated);
    s.w.showPlot(Plot::Shear);
    EXPECT_FALSE(s.w.canvas()->skeleton());
    EXPECT_EQ(s.w.canvas()->plot(), Plot::Shear);
}

TEST(Groups, PanelCreatesHidesAndIsolatesWithoutChangingTheResults) {
    Screen s;
    s.floor();
    ASSERT_TRUE(s.doc().analyze());
    const auto results = s.doc().spatialResults()->reactions;
    const std::size_t bars = s.doc().model().elements().size();
    s.doc().select({}, {5, 6, 7, 8});
    s.press("groupNew");
    ASSERT_EQ(s.doc().model().groups().size(), 1u);
    const int outer = s.doc().model().groups().begin()->first;
    for (int id : {5, 6, 7, 8}) EXPECT_EQ(s.doc().model().elements().at(id).group, outer);
    ASSERT_TRUE(s.doc().putGroup(outer, "Vigas externas"));
    ASSERT_TRUE(s.doc().spatialResults()) << "mudar de grupo não descarta o cálculo";
    QApplication::processEvents();
    const QString mine = QString("g:%1").arg(outer);
    EXPECT_EQ(s.row(mine)->text(0), "Vigas externas");
    EXPECT_EQ(s.row(mine)->text(1), "4");

    s.choose({mine});
    s.press("groupOnly");
    EXPECT_EQ(s.row("k:pilares")->checkState(0), Qt::Unchecked);
    EXPECT_EQ(s.row(mine)->checkState(0), Qt::Checked);
    EXPECT_FALSE(s.doc().elementShown(1));
    auto* notice = s.w.findChild<QLabel*>("hiddenGroupsBanner");
    EXPECT_TRUE(notice->isVisible());
    EXPECT_FALSE(s.view().visibleElement(1));
    EXPECT_FALSE(s.view().visibleNode(1)) << "o nó da base só tem o pilar oculto";
    EXPECT_TRUE(s.view().visibleElement(5));
    shot(&s.w, "grupo-isolado");
    // Tudo continua calculado, com os mesmos valores.
    ASSERT_TRUE(s.doc().analyze());
    ASSERT_EQ(s.doc().spatialResults()->reactions.size(), results.size());
    for (std::size_t i = 0; i < results.size(); ++i)
        for (std::size_t k = 0; k < 6; ++k)
            EXPECT_DOUBLE_EQ(s.doc().spatialResults()->reactions[i].value[k], results[i].value[k]);
    EXPECT_EQ(s.doc().spatialResults()->members.size(), bars);

    // O que está oculto não é selecionado, nem por Ctrl+A.
    s.act("actionSelectAll");
    for (int id : s.doc().selectedElements()) EXPECT_EQ(s.doc().model().elements().at(id).group, outer);
    EXPECT_TRUE(s.doc().selectedSupports().isEmpty());
    s.doc().clearSelection();

    // Desmarcar a caixa esconde; mostrar tudo devolve.
    s.press("groupAll");
    EXPECT_TRUE(s.doc().elementShown(1));
    EXPECT_FALSE(notice->isVisible());
    s.row(mine)->setCheckState(0, Qt::Unchecked);
    QApplication::processEvents();
    EXPECT_FALSE(s.doc().elementShown(5));
    EXPECT_TRUE(s.view().visibleElement(1));
    // As lajes têm o grupo delas: não dependem das vigas do contorno.
    for (const auto& [id, slab] : s.doc().model().slabs()) EXPECT_TRUE(s.doc().slabShown(slab));
    emit notice->linkActivated("tudo");
    EXPECT_TRUE(s.doc().hiddenGroups().isEmpty());

    s.choose({mine});
    s.press("groupSelect");
    EXPECT_EQ(s.doc().selectedElements(), (QSet<int>{5, 6, 7, 8}));
    shot(&s.w, "grupo-selecionado");
    s.press("groupRemove");
    EXPECT_TRUE(s.doc().model().groups().empty());
    EXPECT_EQ(s.doc().model().elements().size(), bars);
    s.doc().undoStack()->undo();
    EXPECT_EQ(s.doc().model().groupName(outer), "Vigas externas");
    EXPECT_EQ(s.doc().model().elements().at(5).group, outer);
}

TEST(Groups, PropertiesPanelMovesBarsAndNewBarsAreShown) {
    Screen s;
    s.floor();
    s.doc().select({}, {9});
    auto* box = s.w.findChild<QToolButton*>("elementGroup");
    ASSERT_TRUE(box);
    EXPECT_EQ(box->text(), "Nenhum");
    box->menu()->findChild<QAction*>("groupFresh")->trigger();
    ASSERT_TRUE(QTest::qWaitFor([&] { return s.doc().model().groups().size() == 1; }));
    const int inner = s.doc().model().groups().begin()->first;
    EXPECT_EQ(s.doc().model().elements().at(9).group, inner);
    shot(&s.w, "painel-grupos");
    s.doc().select({}, {5});
    box = s.w.findChild<QToolButton*>("elementGroup");
    box->menu()->findChild<QAction*>(QString("group%1").arg(inner))->trigger();
    EXPECT_TRUE(QTest::qWaitFor([&] { return s.doc().model().elements().at(5).group == inner; }));
    // Mudar de grupo com o destino oculto tira a barra do desenho e da seleção.
    s.doc().setHiddenGroups({inner});
    s.doc().select({}, {6});
    ASSERT_TRUE(s.doc().setGroup({6}, inner));
    EXPECT_FALSE(s.doc().elementShown(6));
    EXPECT_TRUE(s.doc().selectedElements().isEmpty());
    // Barra nova aparece, mesmo se o Padrão estava oculto.
    s.doc().setHiddenGroups({Document::kColumns});
    ASSERT_TRUE(s.doc().addBar({0, 0, 3}, {0, 0, 6}));
    EXPECT_TRUE(s.doc().elementShown(s.doc().model().elements().rbegin()->first));
    // Nome repetido ou vazio é recusado.
    EXPECT_FALSE(s.doc().putGroup(0, QString::fromStdString(s.doc().model().groupName(inner))));
    EXPECT_FALSE(s.doc().putGroup(inner, "  "));
}

TEST(Groups, ABarCanBeInSeveralGroupsAndHidingOneHidesIt) {
    Screen s;
    s.floor();
    const int outer = s.doc().groupWith("Externas", {5, 6, 7, 8}), check = s.doc().groupWith("Revisar", {5, 9});
    ASSERT_TRUE(outer && check);
    EXPECT_EQ(groupsOf(s.doc().model().elements().at(5)), (std::vector<int>{outer, check}));
    s.doc().select({}, {5});
    EXPECT_EQ(s.w.findChild<QToolButton*>("elementGroup")->text(), "Externas, Revisar");
    s.doc().select({}, {5, 6});
    EXPECT_EQ(s.w.findChild<QToolButton*>("elementGroup")->text(), "Externas, Revisar (parte)");
    s.row(QString("g:%1").arg(check))->setCheckState(0, Qt::Unchecked);
    QApplication::processEvents();
    EXPECT_FALSE(s.doc().elementShown(5));
    EXPECT_TRUE(s.doc().elementShown(6));
    EXPECT_FALSE(s.doc().elementShown(9));
    s.press("groupAll");
    // Tirar de um não mexe no outro.
    s.doc().select({}, {5});
    s.choose({QString("g:%1").arg(outer)});
    s.press("groupDrop");
    EXPECT_EQ(groupsOf(s.doc().model().elements().at(5)), std::vector<int>{check});
    s.doc().undoStack()->undo();
    EXPECT_EQ(groupsOf(s.doc().model().elements().at(5)), (std::vector<int>{outer, check}));
}

TEST(Groups, AutomaticSetsFollowTheSectionsAndCrossWithTheFloors) {
    Screen s;
    s.floor();
    // Um segundo piso igual, 3 m acima.
    s.act("actionSelectAll");
    s.doc().copySelection();
    ASSERT_TRUE(s.doc().startPaste());
    s.doc().editPaste([](auto& paste) { paste.axis = Pasting::Axis::Z, paste.distance = 3; });
    ASSERT_TRUE(s.doc().confirmPaste());
    s.doc().clearSelection();
    const auto names = [&](Document::Family family) {
        QStringList out;
        for (const auto& v : s.doc().groupViews())
            if (v.family == family) out << QString("%1:%2").arg(v.name).arg(v.pieces.count());
        return out;
    };
    EXPECT_EQ(names(Document::Family::Section), (QStringList{"Laje h 10:4", "P20x40:8", "V15x40:14"}));
    EXPECT_EQ(names(Document::Family::Floor), (QStringList{"Cota 3,00 m:13", "Cota 6,00 m:13"}));
    // Cruzar: as vigas 15x40 do piso de cima.
    s.choose({"s:V15x40", "z:6000"});
    shot(&s.w, "grupos-automaticos");
    s.press("groupSelect");
    const auto upper = s.doc().selectedElements();
    EXPECT_EQ(upper.size(), 7);  // a viga interna divide as duas em que se apoia
    for (int id : upper) {
        EXPECT_TRUE(s.doc().model().level(id));
        EXPECT_DOUBLE_EQ(s.doc().model().point3d(s.doc().model().elements().at(id).start).z, 6);
    }
    // Trocar a seção delas de uma vez cria o conjunto novo sozinho.
    ASSERT_TRUE(s.doc().putSection({0, "Viga nova", 0, 0, "cm2", "cm4", "rectangle", {0.2, 0.5}, "cm"}));
    const int section = s.doc().model().sections().rbegin()->first;
    ASSERT_TRUE(s.doc().assignToSelection(std::nullopt, section));
    EXPECT_EQ(names(Document::Family::Section), (QStringList{"Laje h 10:4", "P20x40:8", "V15x40:7", "V20x50:7"}))
        << "o nome sai das medidas, não do nome da seção";
    // Duas seções somam; com o piso, cruzam.
    EXPECT_EQ(s.doc().cross({"s:V15x40", "s:V20x50"}).bars.size(), 14);
    EXPECT_EQ(s.doc().cross({"s:V15x40", "s:V20x50", "z:3000"}).bars.size(), 7);
    // Ver só um piso; o que se cria depois aparece.
    s.choose({"z:3000"});
    s.press("groupOnly");
    for (int id : upper) EXPECT_FALSE(s.doc().elementShown(id));
    EXPECT_TRUE(s.doc().elementShown(1));
    ASSERT_TRUE(s.doc().addBar({0, 0, 6}, {0, 0, 9}));
    EXPECT_TRUE(s.doc().elementShown(s.doc().model().elements().rbegin()->first));
    // Um conjunto oculto que deixa de existir não esconde mais nada.
    s.doc().showEverything();
    s.row("s:V20x50")->setCheckState(0, Qt::Unchecked);
    QApplication::processEvents();
    EXPECT_FALSE(s.doc().elementShown(*upper.begin()));
    s.doc().undoStack()->undo();
    s.doc().undoStack()->undo();
    EXPECT_TRUE(s.doc().elementShown(*upper.begin()));
    EXPECT_FALSE(s.doc().hidingAny());
}

TEST(Groups, PlaneDrawingHidesBarsLoadsSupportsAndDiagrams) {
    Screen s;
    ASSERT_TRUE(s.w.openProject(QString(VIGA_TESTS_DIR) + "/integration/exemplo_portico.viga"));
    ASSERT_TRUE(s.doc().analyze());
    QSet<int> columns;
    for (const auto& [id, e] : s.doc().model().elements())
        if (s.doc().model().vertical(id)) columns.insert(id);
    ASSERT_FALSE(columns.isEmpty());
    const int group = s.doc().groupWith("Pilares", columns);
    ASSERT_TRUE(group);
    s.w.showPlot(Plot::Moment);
    const auto whole = s.w.canvas()->diagram();
    s.doc().setHiddenGroups({group});
    const auto part = s.w.canvas()->diagram();
    EXPECT_LT(part.area.elementCount(), whole.area.elementCount());
    EXPECT_FALSE(part.area.isEmpty());
    EXPECT_DOUBLE_EQ(part.pixels, whole.pixels) << "mesma escala, para poder comparar";
    shot(&s.w, "grupo-2d");
    const int names = s.w.canvas()->labels().size();
    s.doc().setHiddenGroups({});
    EXPECT_GT(s.w.canvas()->labels().size(), names);
    // O clique não pega o que não aparece.
    s.w.showPlot(Plot::Structure);
    s.doc().setHiddenGroups({group});
    s.w.canvas()->selectWindow({0, 0}, QPointF(s.w.canvas()->width(), s.w.canvas()->height()), false);
    EXPECT_FALSE(s.doc().selectedElements().isEmpty());
    EXPECT_FALSE(s.doc().selectedElements().intersects(columns));
    // Tudo oculto também não derruba nada.
    s.doc().setHiddenGroups({Document::kBeams, Document::kColumns, group});
    for (Plot plot : {Plot::Moment, Plot::Shear, Plot::Axial, Plot::Deformed, Plot::Detailing, Plot::Structure}) {
        s.w.showPlot(plot);
        EXPECT_FALSE(s.w.canvas()->grab().isNull());
    }
}

TEST(ColumnColours, DetailedColumnsUseTheUtilizationScale) {
    Screen s;
    s.floor();
    ASSERT_TRUE(s.doc().analyze());
    viga::concrete::BeamDetail post{0, {1}, {}};
    post.column = true;
    ASSERT_TRUE(s.doc().setDetail(post));
    const auto& design = s.doc().columnDesigns().begin()->second;
    ASSERT_TRUE(design.lanceOf(1));
    EXPECT_GT(design.lanceOf(1)->worst, 0);
    const QImage image = s.scene();
    // A cor do meio da barra do pilar detalhado é a do aproveitamento.
    const QColor expected = utilizationColor(design.lanceOf(1)->bars() ? design.lanceOf(1)->worst : 2);
    bool found = false;
    for (double z = 0.2; z < 2.9; z += 0.1)  // os rótulos cobrem parte da barra
        found = found || image.pixelColor(s.view().camera().toScreen({0, 0, z}).toPoint()) == expected;
    EXPECT_TRUE(found) << expected.name().toStdString();
    shot(&s.w, "pilar-detalhado-cor");
}

TEST(Report, FiguresAreDrawnAtPrintResolutionAndShowTheWholeStructure) {
    Screen s;
    s.floor();
    ASSERT_TRUE(s.doc().analyze());
    const auto whole = reportFigures(s.doc());
    ASSERT_FALSE(whole.empty());
    for (const auto& f : whole) EXPECT_GE(f.image.width(), 2600) << "180 mm de papel: mais de 360 pontos por polegada";
    // Grupos ocultos e esqueleto são da tela, não do memorial.
    const int group = s.doc().groupWith("Pilares", {1, 2, 3, 4});
    s.doc().setHiddenGroups({group});
    s.act("actionSkeleton");
    const auto again = reportFigures(s.doc());
    ASSERT_EQ(again.size(), whole.size());
    for (std::size_t i = 0; i < whole.size(); ++i) EXPECT_TRUE(again[i].image == whole[i].image) << i;
    EXPECT_EQ(s.doc().hiddenGroups(), QSet<int>{group});
    QTemporaryDir folder;
    const QString path = folder.filePath("m.pdf");
    ASSERT_TRUE(writeReport(s.doc(), path).isEmpty());
    QFile file(path);
    ASSERT_TRUE(file.open(QIODevice::ReadOnly));
    const QByteArray bytes = file.readAll();
    EXPECT_TRUE(bytes.contains("/Width " + QByteArray::number(whole[0].image.width())));
    EXPECT_FALSE(bytes.contains("/DCTDecode")) << "figuras sem compressão com perda";
    EXPECT_LT(bytes.size(), 20'000'000);
    if (const char* shots = std::getenv("VIGA_SHOTS")) QFile::copy(path, QString("%1/memorial23.pdf").arg(shots));
}
