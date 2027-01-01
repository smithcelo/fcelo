// 0.54.0 na tela: chapa dobrada nas terças, linha com o resumo do cálculo e pilares na planta com a vista em movimento.
#include "core/actions/ShedWind.h"
#include "core/joints/JointDesign.h"
#include "core/sections/Folded.h"
#include "helpers/Building.h"
#include "helpers/Shed.h"
#include "ui/CalcSummary.h"
#include "ui/Canvas3D.h"
#include "ui/JointDialog.h"
#include "ui/MainWindow.h"
#include "ui/Pending.h"
#include "ui/ResultsText.h"
#include "ui/SectionPreview.h"
#include "ui/SteelDialog.h"
#include "visualization/Solids.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QMouseEvent>
#include <QPushButton>
#include <QTabWidget>
#include <QTableWidget>
#include <QTest>
#include <QTextEdit>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

using namespace viga::ui;
namespace model = viga::model;
namespace metal = viga::metal;

namespace {
void shot(QWidget* widget, const char* name) {
    QApplication::processEvents();
    if (const char* folder = std::getenv("VIGA_SHOTS")) widget->grab().save(QString("%1/%2.png").arg(folder, name));
}
struct Screen {
    MainWindow w{"inexistente"};
    Screen() {
        w.confirmDiscard = [] { return true; };
        doc().confirm = [](const QString&) { return true; };
        w.resize(1366, 768);
        w.show();
        EXPECT_TRUE(QTest::qWaitForWindowExposed(&w));
    }
    Document& doc() { return *w.document(); }
    bool open(const char* file) { return doc().open(QString(VIGA_TESTS_DIR "/integration/") + file); }
};
QString roofPurlin(const Document& d, int id) { return QString::fromStdString(d.model().sections().at(d.model().elements().at(id).section).name); }
void drag(QWidget& view, QEvent::Type type, QPointF at, Qt::MouseButton button, Qt::MouseButtons held) {
    QMouseEvent e(type, at, view.mapToGlobal(at), button, held, Qt::NoModifier);
    QApplication::sendEvent(&view, &e);
}
}

TEST(ColdFormedUi, ShippedShedWithFoldedPurlins) {
    Screen s;
    ASSERT_TRUE(s.open("exemplo_tercas_dobradas.viga"));
    ASSERT_TRUE(s.doc().analyze());
    EXPECT_FALSE(s.doc().overload());
    const auto purlins = viga::actions::purlinsOf(s.doc().model());
    ASSERT_EQ(purlins.size(), 15u);
    double folded = 0;
    for (int id : purlins) {
        const auto* d = s.doc().steelAt(id);
        ASSERT_TRUE(d);
        EXPECT_TRUE(d->ok()) << d->name << " " << (d->failures.empty() ? d->skipped : d->failures.front());
        EXPECT_TRUE(d->section.starts_with("Ue ")) << d->section;
        folded += d->mass;
    }
    EXPECT_NEAR(folded, 15 * 5 * 7850 * 9.737e-4, 1) << "15 terças de 5 m com 7,6 kg/m";
    const auto ink = s.w.findChild<CalcSummary*>("calcSummary")->ink();
    EXPECT_GT(ink.green(), ink.red());
    // Um suporte por nó de terça: 5 linhas em 4 pórticos. Nada fica pendente.
    int cleats = 0;
    for (const auto& d : s.doc().jointDesigns()) {
        EXPECT_TRUE(d.ok()) << d.name << " " << (d.failures.empty() ? "" : d.failures.front());
        cleats += d.kind == model::JointKind::Purlin;
    }
    EXPECT_EQ(cleats, 20);
    EXPECT_TRUE(pendingItems(s.doc()).empty()) << pendingItems(s.doc()).front().problem.toStdString();
    // Sem os suportes, um item só diz o que fazer; e criar resolve.
    {
        auto m = s.doc().model();
        for (const auto& [id, j] : s.doc().model().joints())
            if (j.kind == model::JointKind::Purlin) m.removeJoint(id);
        s.doc().restore(m);
        ASSERT_TRUE(s.doc().analyze());
        const auto todo = pendingItems(s.doc());
        ASSERT_EQ(todo.size(), 1u);
        EXPECT_EQ(todo.front().level, Pending::Level::Todo);
        EXPECT_TRUE(todo.front().problem.contains("sem o suporte calculado"));
        EXPECT_EQ(s.doc().createJoints({}), 20);
        EXPECT_TRUE(pendingItems(s.doc()).empty());
    }
    const auto html = steelReportHtml(*s.doc().steelAt(*purlins.begin()));
    EXPECT_TRUE(html.contains("NBR 14762"));
    EXPECT_TRUE(html.contains("Esforços combinados"));
    s.w.setSpatialView(true);
    auto* canvas = s.w.findChild<Canvas3D*>();
    canvas->setSolids(Canvas3D::AllSolids);
    canvas->reset();
    shot(&s.w, "54_galpao_tercas_dobradas");
    canvas->setDiagrams(0), canvas->setShowLoads(false), canvas->setShowReactions(false), canvas->setShowDeformed(false);
    canvas->focusOn({s.doc().model().point3d(4), s.doc().model().point3d(5), s.doc().model().point3d(13)});
    shot(canvas, "54_terca_de_perto");
}

TEST(ColdFormedUi, SteelWindowSizesAndRemembersTheSheeting) {
    Screen s;
    ASSERT_TRUE(s.open("exemplo_tercas_dobradas.viga"));
    // Um perfil fraco: a sugestão fica entre os de mesma forma.
    auto m = s.doc().model();
    int weak = 0;
    for (const auto& item : metal::catalog())
        if (item.name == "Ue 100 x 40 x 17 x 1,50") ASSERT_FALSE(m.putSection(item, &weak));
    QSet<int> purlins;
    for (int id : viga::actions::purlinsOf(m)) purlins << id;
    for (int id : purlins) {
        ASSERT_FALSE(m.assign({id}, std::nullopt, weak));
        m.setSteelRules(id, {});
    }
    s.doc().restore(m);
    ASSERT_TRUE(s.doc().analyze());
    EXPECT_FALSE(s.doc().steelAt(*purlins.begin())->ok());
    s.doc().select({}, {*purlins.begin()});
    s.w.findChild<QAction*>("actionSteel")->trigger();
    QTest::qWait(10);
    auto* dialog = s.w.findChild<SteelDialog*>();
    ASSERT_TRUE(dialog);
    auto* table = dialog->findChild<QTableWidget*>("steelTable");
    table->selectRow(0);
    auto* sheeted = dialog->findChild<QCheckBox*>("steelSheeted");
    ASSERT_TRUE(sheeted);
    EXPECT_FALSE(sheeted->isChecked());
    sheeted->setChecked(true);
    dialog->findChild<QPushButton*>("steelApplyRules")->click();
    QTest::qWait(20);
    EXPECT_TRUE(s.doc().model().elements().at(*purlins.begin()).steel.sheeted);
    ASSERT_TRUE(s.doc().analyze());
    QTest::qWait(20);
    table->selectRow(0);
    EXPECT_TRUE(sheeted->isChecked()) << "a janela mostra o que ficou gravado";
    shot(dialog, "54_barras_de_aco_chapa_dobrada");
    const auto sized = s.doc().sizeSteel(purlins, Document::Grouping::One);
    ASSERT_TRUE(sized.error.empty()) << sized.error;
    EXPECT_TRUE(sized.settled);
    for (const auto& c : sized.changes) EXPECT_TRUE(c.after.starts_with("Ue ")) << c.after;
}

// Do nó do beiral saem diagonais da parede e do telhado, e na cumeeira as das duas águas: um gusset em cada plano.
TEST(ColdFormedUi, GussetsInTwoPlanesAtTheSameNode) {
    Screen s;
    ASSERT_TRUE(s.open("exemplo_galpao.viga"));
    ASSERT_TRUE(s.doc().analyze());
    std::map<int, std::vector<const viga::joints::JointDesign*>> at;
    for (const auto& d : s.doc().jointDesigns())
        if (const auto& j = s.doc().model().joints().at(d.id); j.kind == model::JointKind::Gusset && j.bar) at[j.node].push_back(&d);
    ASSERT_EQ(at.size(), 6u);
    for (const auto& [node, pair] : at) {
        ASSERT_EQ(pair.size(), 2u) << node;
        std::set<int> braces;
        for (const auto* d : pair) {
            EXPECT_TRUE(d->ok()) << d->name << " " << (d->errors.empty() ? "" : d->errors.front());
            braces.insert(s.doc().model().joints().at(d->id).bar);
            // A do telhado vai na viga do pórtico, e a da lateral no pilar.
            const auto& m = s.doc().model();
            const auto &e = m.elements().at(s.doc().model().joints().at(d->id).bar), &main = m.elements().at(d->bars.back());
            const bool wall = std::abs(m.point3d(e.start).x - m.point3d(e.end).x) < 1e-6;
            EXPECT_EQ(m.vertical(d->bars.back()), wall) << d->name << " " << main.id;
        }
        EXPECT_EQ(braces.size(), 2u);
    }
    // Pedir todas as diagonais juntas continua recusado, com o que fazer.
    model::Joint all;
    all.kind = model::JointKind::Gusset, all.node = at.begin()->first, all.plate = 0.0063;
    const auto refused = s.doc().tryJoint(all);
    ASSERT_FALSE(refused.errors.empty());
    EXPECT_NE(refused.errors.front().find("uma ligação em cada plano"), std::string::npos);
    EXPECT_TRUE(viga::joints::proposeJoints(s.doc().model()).empty()) << "nada a mais para criar";
}

TEST(ColdFormedUi, OutlineAndPreviewFollowTheSheet) {
    for (const auto& [shape, d] : {std::pair{std::string("ue"), std::vector<double>{0.2, 0.075, 0.02, 0.003}}, std::pair{std::string("ud"), std::vector<double>{0.2, 0.075, 0.003}}}) {
        const auto outline = viga::view::outlineOf(shape, d);
        ASSERT_FALSE(outline.empty());
        double area = 0, low = 1, high = -1, left = 1, right = -1;
        for (const auto& loop : outline.loops)
            for (std::size_t i = 0; i < loop.size(); ++i) {
                const auto &p = loop[i], &q = loop[(i + 1) % loop.size()];
                area += (p.first * q.second - q.first * p.second) / 2;
                left = std::min(left, p.first), right = std::max(right, p.first), low = std::min(low, p.second), high = std::max(high, p.second);
            }
        const auto f = viga::sections::foldedOf(shape, d);
        const auto q = viga::sections::propertiesOf(f);
        EXPECT_NEAR(std::abs(area), q.area, 0.01 * q.area) << shape;
        double parts = 0;
        for (const auto& part : outline.parts) {
            double own = 0;
            for (std::size_t i = 0; i < part.size(); ++i) own += (part[i].first * part[(i + 1) % part.size()].second - part[(i + 1) % part.size()].first * part[i].second) / 2;
            parts += std::abs(own);
        }
        EXPECT_NEAR(parts, q.area, 0.01 * q.area) << shape;
        EXPECT_NEAR(high - low, 0.2, 1e-9);
        EXPECT_NEAR(right - left, 0.075, 1e-9);
        EXPECT_NEAR(-left, q.centre, 0.0005) << "a origem é o centro de gravidade";
        SectionPreview preview;
        preview.resize(220, 220);
        preview.setShape(shape, d);
        EXPECT_FALSE(preview.grab().isNull());
        shot(&preview, shape == "ue" ? "54_secao_ue" : "54_secao_u");
        preview.setShape(shape, shape == "ue" ? std::vector<double>{0.02, 0.075, 0.03, 0.01} : std::vector<double>{0.01, 0.075, 0.01});
        EXPECT_FALSE(preview.grab().isNull());  // medida impossível não derruba
    }
}

TEST(CalcSummaryUi, WordsCountEverythingAndSayWhatWasLeftOut) {
    CalcCounts c;
    c.bars = 813, c.combinations = 24, c.beams = 125, c.columns = 131, c.slabs = 192, c.fails = 3;
    EXPECT_EQ(calcSummary(c, 1.94), QString::fromUtf8("Calculado em 1,9 s: 813 barras, 24 combinações. Peças verificadas: 125 vigas, 131 pilares e 192 lajes. 3 itens não passam."));
    c = {};
    c.bars = 1;
    c.unchecked = 1, c.todo = 1;
    EXPECT_EQ(calcSummary(c, 0.01), QString::fromUtf8("Calculado em 0,1 s: 1 barra, sem combinações. Nenhuma peça verificada. Ficou de fora ou pede atenção: 1 barra sem verificação de resistência e 1 item por fazer."));
    c.beams = 1, c.combinations = 1, c.unchecked = c.todo = 0;
    EXPECT_EQ(calcSummary(c, 12.3), QString::fromUtf8("Calculado em 12,3 s: 1 barra, 1 combinação. Peças verificadas: 1 viga. Tudo o que foi verificado passa."));
}

TEST(CalcSummaryUi, LineMatchesTheProjectAndOpensTheList) {
    Screen s;
    auto* line = s.w.findChild<CalcSummary*>("calcSummary");
    ASSERT_TRUE(line);
    EXPECT_FALSE(line->isVisible()) << "sem cálculo não há o que resumir";
    viga::tests::Building b;
    auto p = s.doc().project();
    p.model = b.build();
    s.doc().adopt(p);
    ASSERT_TRUE(s.doc().analyze());
    QApplication::processEvents();
    EXPECT_TRUE(line->isVisible());
    // Prédio sem detalhamento: a linha diz quantas barras ficaram sem verificação.
    const int bars = static_cast<int>(s.doc().model().elements().size());
    EXPECT_TRUE(line->line().contains(QString("%1 barras").arg(bars))) << line->line().toStdString();
    EXPECT_TRUE(line->line().contains(QString("%1 barras sem verificação de resistência").arg(bars))) << line->line().toStdString();
    EXPECT_GT(line->ink().red(), line->ink().green()) << "sem verificação, a linha não fica verde";
    auto* tabs = s.w.findChild<QTabWidget*>("bottomTabs");
    tabs->setCurrentIndex(0);
    QTest::mouseClick(line, Qt::LeftButton);
    EXPECT_TRUE(tabs->tabText(tabs->currentIndex()).startsWith("O que falta"));
    shot(&s.w, "54_resumo_do_calculo");
    // O tempo é o daquele cálculo: esperar e mexer na lista não o muda.
    const auto before = line->line();
    QTest::qWait(150);
    emit s.doc().resultsChanged();
    EXPECT_EQ(line->line(), before);
    // Mudar a estrutura apaga os resultados e a linha.
    auto m = s.doc().model();
    ASSERT_FALSE(m.addNode3d({50, 50, 0}, false, nullptr));
    int far = 0;
    ASSERT_FALSE(m.addNode3d({52, 50, 0}, false, &far));
    ASSERT_FALSE(m.addElement(far - 1, far, nullptr));
    s.doc().restore(m);
    QApplication::processEvents();
    EXPECT_EQ(line->isVisible(), s.doc().solved());
}

// Na planta de um prédio grande, arrastar não apaga os quadrados nem os nomes dos pilares.
TEST(FastView, ColumnsStayOnThePlanWhilePanning) {
    Document doc;
    viga::tests::Building b;
    b.x = {0, 6, 12, 18, 24}, b.y = {0, 5, 10, 15}, b.floors = 4;
    auto p = doc.project();
    p.model = b.build();
    doc.adopt(p);
    double level = 0;
    for (const auto& [id, n] : doc.model().nodes()) level = std::max(level, doc.model().point3d(id).z);
    Canvas3D view(&doc);
    view.resize(1100, 800);
    view.show();
    view.setShow(Canvas3D::Show::Plan, level / 2);
    view.setPreset(viga::view::Preset::Top);
    QApplication::processEvents();
    const auto marks = view.columnMarks();
    ASSERT_GE(marks.size(), 20);
    const auto filled = [&](const QImage& image) {
        int found = 0;
        const double scale = image.devicePixelRatio();
        for (const auto& [id, at] : view.columnMarks()) {
            const QPointF c = view.camera().toScreen(at) + QPointF(-5, -5);
            const QColor ink = image.pixelColor((c * scale).toPoint());
            found += std::abs(ink.red() - 170) < 12 && std::abs(ink.green() - 176) < 12 && std::abs(ink.blue() - 186) < 12;
        }
        return found;
    };
    const int still = filled(view.grab().toImage());
    ASSERT_GE(still, 20);
    drag(view, QEvent::MouseButtonPress, {500, 400}, Qt::MiddleButton, Qt::MiddleButton);
    drag(view, QEvent::MouseMove, {520, 410}, Qt::NoButton, Qt::MiddleButton);
    EXPECT_TRUE(view.lightFrame());
    const auto moving = view.grab().toImage();
    EXPECT_EQ(filled(moving), still);
    shot(&view, "54_planta_arrastando");
    drag(view, QEvent::MouseButtonRelease, {520, 410}, Qt::MiddleButton, Qt::NoButton);
}

TEST(PurlinJointUi, WindowShowsTheCleatAndTheChoiceOfSeat) {
    Screen s;
    ASSERT_TRUE(s.open("exemplo_tercas_dobradas.viga"));
    ASSERT_TRUE(s.doc().analyze());
    int id = 0;
    for (const auto& [key, j] : s.doc().model().joints())
        if (j.kind == model::JointKind::Purlin && s.doc().model().elementsOf(j.node).size() >= 4) id = key;
    ASSERT_GT(id, 0);
    s.doc().select({s.doc().model().joints().at(id).node}, {});
    s.w.findChild<QAction*>("actionJointsSteel")->trigger();
    QTest::qWait(20);
    auto* dialog = s.w.findChild<JointDialog*>();
    ASSERT_TRUE(dialog);
    shot(dialog, "55_suporte_de_terca");
    auto* seat = dialog->findChild<QCheckBox*>("joint_seat");
    ASSERT_TRUE(seat);
    EXPECT_FALSE(seat->isChecked());
    // Terça Z no mesmo galpão: os suportes continuam valendo.
    auto m = s.doc().model();
    int zed = 0;
    for (const auto& item : metal::catalog())
        if (item.name == "Ze 250 x 85 x 25 x 2,25") ASSERT_FALSE(m.putSection(item, &zed));
    for (int bar : viga::actions::purlinsOf(m)) ASSERT_FALSE(m.assign({bar}, std::nullopt, zed));
    s.doc().restore(m);
    ASSERT_TRUE(s.doc().analyze());
    for (const auto& d : s.doc().jointDesigns())
        if (d.kind == model::JointKind::Purlin) EXPECT_TRUE(d.errors.empty()) << d.name;
    for (int bar : viga::actions::purlinsOf(s.doc().model())) EXPECT_TRUE(s.doc().steelAt(bar)->ok()) << (s.doc().steelAt(bar)->failures.empty() ? "" : s.doc().steelAt(bar)->failures.front());
    s.w.setSpatialView(true);
    auto* canvas = s.w.findChild<Canvas3D*>();
    canvas->setSolids(Canvas3D::AllSolids);
    canvas->setDiagrams(0), canvas->setShowLoads(false), canvas->setShowReactions(false), canvas->setShowDeformed(false);
    const auto at = s.doc().model().point3d(s.doc().model().joints().at(id).node);
    canvas->focusOn({{at.x - 0.4, at.y - 0.4, at.z - 0.2}, {at.x + 0.4, at.y + 0.4, at.z + 0.5}});
    shot(canvas, "55_terca_z_no_suporte");
}

// 0.56.0: a cobertura com tesouras que vai junto do programa.
TEST(TrussRoofUi, ShippedRoofPassesAndShowsTheNode) {
    Screen s;
    ASSERT_TRUE(s.open("exemplo_tesouras_dobradas.viga"));
    ASSERT_TRUE(s.doc().analyze());
    EXPECT_FALSE(s.doc().overload());
    std::map<model::JointKind, int> kinds;
    int node = 0;
    for (const auto& d : s.doc().jointDesigns()) {
        EXPECT_TRUE(d.ok()) << d.name << " " << (d.failures.empty() ? "" : d.failures.front());
        if (++kinds[d.kind] == 11 && d.kind == model::JointKind::Truss) node = s.doc().model().joints().at(d.id).node;
    }
    EXPECT_EQ(kinds[model::JointKind::Truss], 72);
    EXPECT_EQ(kinds[model::JointKind::Purlin], 36);
    EXPECT_EQ(kinds[model::JointKind::Gusset], 64) << "mãos-francesas e, desde a 0.62.0, os contraventos";
    for (const auto& d : s.doc().steelDesigns()) EXPECT_TRUE(d.ok()) << d.name << " " << (d.failures.empty() ? d.skipped : d.failures.front());
    EXPECT_EQ(kinds[model::JointKind::Seat], 8);
    EXPECT_TRUE(pendingItems(s.doc()).empty()) << pendingItems(s.doc()).front().problem.toStdString();
    s.w.setSpatialView(true);
    auto* canvas = s.w.findChild<Canvas3D*>();
    canvas->setSolids(Canvas3D::AllSolids);
    canvas->reset();
    shot(&s.w, "56_cobertura_com_tesouras");
    ASSERT_GT(node, 0);
    s.doc().select({node}, {});
    s.w.findChild<QAction*>("actionJointsSteel")->trigger();
    QTest::qWait(20);
    auto* dialog = s.w.findChild<JointDialog*>();
    ASSERT_TRUE(dialog);
    shot(dialog, "56_no_de_trelica");
}

TEST(TrussRoofUi, SizingKeepsWhatFitsInsideTheChord) {
    Screen s;
    ASSERT_TRUE(s.open("exemplo_tesouras_dobradas.viga"));
    ASSERT_TRUE(s.doc().analyze());
    QSet<int> webs, chords;
    for (const auto& d : s.doc().steelDesigns())
        for (int id : d.elements)
            if (const int role = viga::joints::trussRole(s.doc().model(), {id}); role == 2) webs << id;
            else if (role == 1) chords << id;
    ASSERT_EQ(webs.size(), 68);
    ASSERT_EQ(chords.size(), 64);
    const auto& chord = s.doc().model().sections().at(s.doc().model().elements().at(*chords.begin()).section).dimensions;
    const double inside = chord[0] - 2 * chord[2];
    const auto sized = s.doc().sizeSteel(webs, Document::Grouping::Alike);
    ASSERT_TRUE(sized.error.empty()) << sized.error;
    s.doc().restore(sized.to);
    for (int id : webs) {
        const auto& section = s.doc().model().sections().at(s.doc().model().elements().at(id).section);
        EXPECT_EQ(section.shape, "ud");
        EXPECT_TRUE(section.dimensions[0] < inside + 0.0012 && section.dimensions[0] > inside - 0.0071) << section.name;
    }
    ASSERT_TRUE(s.doc().analyze());
    for (int id : webs) EXPECT_TRUE(s.doc().steelAt(id)->ok());
}

TEST(ColdFormedUi, HatAndTubeInTheLibraryAndTheDrawing) {
    int hats = 0, tubes = 0;
    for (const auto& item : metal::catalog()) hats += item.shape == "cr", tubes += item.shape == "tf";
    EXPECT_GE(hats, 8);
    EXPECT_GE(tubes, 8);
    for (const char* name : {"Cr 100 x 50 x 20 x 2,00", "Tubo dobrado 100 x 50 x 3,00"}) {
        const auto all = metal::catalog();
        const auto item = std::find_if(all.begin(), all.end(), [&](const auto& q) { return q.name == name; });
        ASSERT_NE(item, all.end()) << name;
        SectionPreview preview;
        preview.resize(320, 320);
        preview.setShape(item->shape, item->dimensions);
        preview.show();
        const auto image = preview.grab().toImage();
        shot(&preview, item->shape == "cr" ? "56_cartola" : "56_tubo");
        // O meio do tubo é oco e a parede aparece.
        std::set<QRgb> colours;
        for (int x = 0; x < image.width(); ++x) colours.insert(image.pixel(x, image.height() / 2));
        EXPECT_GE(colours.size(), 2u) << name;
    }
    // Numa barra: verificação completa e contorno fechado no 3D.
    Screen s;
    ASSERT_TRUE(s.open("exemplo_tercas_dobradas.viga"));
    auto m = s.doc().model();
    int tube = 0;
    for (const auto& item : metal::catalog())
        if (item.name == "Tubo dobrado 100 x 50 x 3,00") ASSERT_FALSE(m.putSection(item, &tube));
    const int id = *viga::actions::purlinsOf(m).begin();
    ASSERT_FALSE(m.assign({id}, std::nullopt, tube));
    s.doc().restore(m);
    ASSERT_TRUE(s.doc().analyze());
    const auto* d = s.doc().steelAt(id);
    ASSERT_TRUE(d);
    EXPECT_TRUE(d->skipped.empty()) << d->skipped;
    EXPECT_GT(d->ratio, 0);
    EXPECT_GE(viga::view::barSolid(m, id).faces.size(), 16u) << "por fora e por dentro";
}
