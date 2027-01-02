// Janela "Montar cobertura com tesouras": campos, prévia, montagem num passo só e o que fica dito.
#include "core/actions/ShedWind.h"
#include "core/building/TrussRoof.h"
#include "core/materials/Material.h"
#include "ui/Canvas3D.h"
#include "ui/Document.h"
#include "ui/MainWindow.h"
#include "ui/Pending.h"
#include "ui/MaterialList.h"
#include "ui/RoofDialog.h"
#include "ui/SheetExport.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTabWidget>
#include <QTest>
#include <QTextBrowser>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <string>

using namespace viga::ui;
namespace model = viga::model;

namespace {
void shot(QWidget* widget, const char* name) {
    QApplication::processEvents();
    if (const char* folder = std::getenv("VIGA_SHOTS")) widget->grab().save(QString("%1/%2.png").arg(folder, name));
}
struct Screen {
    MainWindow w{"inexistente"};
    RoofDialog* dialog = nullptr;
    Screen() {
        w.confirmDiscard = [] { return true; };
        w.document()->confirm = [](const QString&) { return true; };
        w.resize(1366, 768);
        w.show();
        EXPECT_TRUE(QTest::qWaitForWindowExposed(&w));
        w.findChild<QAction*>("actionRoof")->trigger();
        QTest::qWait(20);
        dialog = w.findChild<RoofDialog*>();
    }
    void type(const char* name, const QString& text) {
        auto* edit = dialog->findChild<QLineEdit*>(name);
        ASSERT_TRUE(edit) << name;
        edit->setText(text);
        emit edit->textEdited(text);
    }
    QString status() const { return dialog->findChild<QLabel*>("roofStatus")->text(); }
    QPushButton* make() const { return dialog->findChild<QPushButton*>("roofMake"); }
};
}

TEST(RoofUi, FieldsGuideAndTellWhatIsWrong) {
    Screen s;
    ASSERT_TRUE(s.dialog);
    EXPECT_TRUE(s.make()->isEnabled());
    EXPECT_FALSE(s.dialog->findChild<QLineEdit*>("roofColumnB")->isVisible());
    shot(s.dialog, "57_montar_cobertura");
    // As divisões acompanham o vão até o usuário mexer nelas.
    s.type("roofSpan", "20");
    EXPECT_EQ(s.dialog->findChild<QSpinBox*>("roofPanels")->value(), viga::building::usualPanels(20));
    s.dialog->findChild<QSpinBox*>("roofPanels")->setValue(12);
    s.type("roofSpan", "18");
    EXPECT_EQ(s.dialog->findChild<QSpinBox*>("roofPanels")->value(), 12);
    // Medida que não serve: o motivo aparece, e o botão apaga.
    s.type("roofEnd", "0,1");
    EXPECT_FALSE(s.make()->isEnabled());
    EXPECT_TRUE(s.status().contains("altura")) << s.status().toStdString();
    s.type("roofEnd", "abc");
    EXPECT_TRUE(s.status().contains("Altura no apoio")) << s.status().toStdString();
    s.type("roofEnd", "1");
    EXPECT_TRUE(s.make()->isEnabled()) << s.status().toStdString();
    s.dialog->findChild<QComboBox*>("roofShape")->setCurrentIndex(2);
    EXPECT_FALSE(s.dialog->findChild<QLineEdit*>("roofSlope")->isVisible());
    s.dialog->findChild<QCheckBox*>("roofWind")->setChecked(false);
    EXPECT_FALSE(s.dialog->findChild<QLineEdit*>("roofV0")->isVisible());
    const auto r = s.dialog->read();
    ASSERT_TRUE(r);
    EXPECT_EQ(r->plan.shape, viga::building::TrussRoofPlan::Shape::Flat);
    EXPECT_NEAR(r->plan.dead, 150, 1e-9);
    EXPECT_FALSE(r->wind);
}

TEST(RoofUi, FootingsFollowTheSoilGiven) {
    RoofRequest r;
    r.plan.span = 6, r.plan.panels = 4, r.plan.bays = 1, r.plan.under = viga::building::TrussRoofPlan::Under::Concrete;
    r.size = false, r.joints = false, r.wind = false;  // aqui só interessam as sapatas
    std::map<double, double> area;
    for (const double soil : {60e3, 300e3}) {
        r.soil = soil, r.depth = 1.5;
        const auto o = makeRoof({}, r);
        ASSERT_EQ(o.error, "");
        ASSERT_EQ(o.footings, 4);
        ASSERT_EQ(o.project.model.footings().size(), 4u);
        for (const auto& [id, f] : o.project.model.footings()) {
            EXPECT_DOUBLE_EQ(f.soil, soil);
            EXPECT_DOUBLE_EQ(f.depth, 1.5);
            EXPECT_TRUE(o.project.model.supports().count(f.node));
            area[soil] = std::max(area[soil], f.a * f.b);
        }
        const std::string said = std::to_string(static_cast<int>(soil / 1000)) + " kPa";
        EXPECT_TRUE(std::any_of(o.notes.begin(), o.notes.end(), [&](const std::string& n) { return n.find(said) != std::string::npos; }));
    }
    EXPECT_GT(area[60e3], area[300e3]) << "solo pior, sapata maior";
    r.footings = false;
    const auto none = makeRoof({}, r);
    EXPECT_TRUE(none.project.model.footings().empty());
    EXPECT_TRUE(std::any_of(none.notes.begin(), none.notes.end(), [](const std::string& n) { return n.find("Faltam as fundações") != std::string::npos; }));
}

// Uma água com beirais e pilares de oitão: os campos chegam ao plano, tudo passa e nada fica pendente nas pontas livres.
TEST(RoofUi, SingleSlopeWithEavesAndGablePosts) {
    Screen s;
    ASSERT_TRUE(s.dialog);
    s.dialog->findChild<QComboBox*>("roofShape")->setCurrentIndex(3);
    EXPECT_FALSE(s.dialog->findChild<QSpinBox*>("roofGables")->isVisible()) << "só com pilares de concreto";
    s.dialog->findChild<QComboBox*>("roofUnder")->setCurrentIndex(1);
    EXPECT_TRUE(s.dialog->findChild<QSpinBox*>("roofGables")->isVisible());
    EXPECT_EQ(s.dialog->findChild<QSpinBox*>("roofGables")->value(), 1) << "sugestão para 12 m";
    s.type("roofSpan", "20");
    EXPECT_EQ(s.dialog->findChild<QSpinBox*>("roofGables")->value(), 3);
    s.type("roofSpan", "7");
    s.type("roofEave", "0,1");
    EXPECT_TRUE(s.status().contains("beiral")) << s.status().toStdString();
    s.type("roofEave", "0,6");
    s.type("roofVerge", "0,5");
    s.type("roofBay", "4");
    s.type("roofColumnB", "25");
    s.dialog->findChild<QCheckBox*>("roofCladding")->setChecked(false);
    s.dialog->findChild<QSpinBox*>("roofBays")->setValue(1);
    QApplication::processEvents();
    shot(s.dialog, "60_uma_agua");
    const auto r = s.dialog->read();
    ASSERT_TRUE(r) << s.status().toStdString();
    EXPECT_EQ(r->plan.shape, viga::building::TrussRoofPlan::Shape::Single);
    EXPECT_NEAR(r->plan.eave, 0.6, 1e-9);
    EXPECT_NEAR(r->plan.verge, 0.5, 1e-9);
    EXPECT_EQ(r->plan.gablePosts, 1);
    const auto o = makeRoof({}, *r);
    ASSERT_EQ(o.error, "");
    EXPECT_EQ(o.failing, 0);
    EXPECT_EQ(o.footings, 6) << "quatro cantos e dois de oitão";
    EXPECT_TRUE(std::any_of(o.sections.begin(), o.sections.end(), [](const auto& item) { return item.first == "Pilares de oitão"; }));
    auto& doc = *s.w.document();
    ASSERT_TRUE(doc.adoptRoof(o.project));
    ASSERT_TRUE(doc.analyze());
    for (const auto& item : pendingItems(doc)) EXPECT_FALSE(item.problem.contains("ligação das pontas")) << item.piece.toStdString();
    EXPECT_EQ(doc.columnDesigns().size(), 6u);
    s.dialog->close();
    auto* canvas = s.w.findChild<Canvas3D*>();
    canvas->setSolids(Canvas3D::AllSolids);
    canvas->setShowLoads(false), canvas->setShowReactions(false), canvas->setShowDeformed(false);
    shot(&s.w, "60_uma_agua_na_tela");
}

// Fechamento e portão: campos, prévia e a obra pronta, com cada longarina presa no concreto.
TEST(RoofUi, CladdingAndGate) {
    Screen s;
    ASSERT_TRUE(s.dialog);
    auto* clad = s.dialog->findChild<QCheckBox*>("roofCladding");
    EXPECT_FALSE(clad->isVisible()) << "só com pilares de concreto";
    s.dialog->findChild<QComboBox*>("roofUnder")->setCurrentIndex(1);
    EXPECT_TRUE(clad->isVisible() && clad->isChecked());
    EXPECT_FALSE(s.dialog->findChild<QLineEdit*>("roofGateWidth")->isVisible());
    s.dialog->findChild<QComboBox*>("roofGate")->setCurrentIndex(1);
    EXPECT_TRUE(s.dialog->findChild<QLineEdit*>("roofGateWidth")->isVisible());
    s.type("roofGateWidth", "12");
    EXPECT_TRUE(s.status().contains("largo demais")) << s.status().toStdString();
    s.type("roofSpan", "9");
    s.type("roofGateWidth", "2,5");
    s.type("roofGateHeight", "2,8");
    s.type("roofBay", "4");
    s.type("roofColumnB", "30");
    s.dialog->findChild<QSpinBox*>("roofBays")->setValue(1);
    s.dialog->findChild<QComboBox*>("roofOpenings")->setCurrentIndex(4);
    QApplication::processEvents();
    shot(s.dialog, "61_fechamento_e_portao");
    const auto r = s.dialog->read();
    ASSERT_TRUE(r) << s.status().toStdString();
    EXPECT_TRUE(r->plan.cladding && r->plan.gated(0) && !r->plan.gated(1));
    EXPECT_EQ(r->windSettings.shed.openings, viga::actions::ShedSettings::Openings::Dominant);
    EXPECT_EQ(r->windSettings.shed.face, 2) << "o portão fica na face −Y";
    const auto o = makeRoof({}, *r);
    ASSERT_EQ(o.error, "");
    EXPECT_EQ(o.failing, 0);
    ASSERT_EQ(o.project.wind.shed.gates.size(), 1u);
    auto& doc = *s.w.document();
    ASSERT_TRUE(doc.adoptRoof(o.project));
    ASSERT_TRUE(doc.analyze());
    int girts = 0;
    for (const auto& d : doc.jointDesigns()) {
        EXPECT_TRUE(d.ok()) << d.name << " " << (d.failures.empty() ? "" : d.failures.front());
        girts += d.kind == model::JointKind::Girt;
    }
    EXPECT_GT(girts, 20);
    for (const auto& item : pendingItems(doc)) EXPECT_NE(static_cast<int>(item.level), static_cast<int>(Pending::Level::Fails)) << item.piece.toStdString() << ": " << item.problem.toStdString();
    for (const auto& item : pendingItems(doc)) EXPECT_FALSE(item.problem.contains("igaç")) << item.problem.toStdString();
    s.dialog->close();
    auto* canvas = s.w.findChild<Canvas3D*>();
    canvas->setSolids(Canvas3D::AllSolids);
    canvas->setShowLoads(false), canvas->setShowReactions(false), canvas->setShowDeformed(false);
    shot(&s.w, "61_fechamento_na_tela");
}

TEST(RoofUi, WholeShedInSteel) {
    Screen s;
    ASSERT_TRUE(s.dialog);
    auto* under = s.dialog->findChild<QComboBox*>("roofUnder");
    auto* feet = s.dialog->findChild<QComboBox*>("roofFeet");
    EXPECT_FALSE(feet->isVisible());
    under->setCurrentIndex(2);
    EXPECT_TRUE(feet->isVisible());
    EXPECT_FALSE(s.dialog->findChild<QLineEdit*>("roofColumnB")->isVisible()) << "a seção do pilar de aço quem escolhe é o programa";
    EXPECT_TRUE(s.dialog->findChild<QLineEdit*>("roofEave")->isVisible());
    auto* stays = s.dialog->findChild<QCheckBox*>("roofStays");
    EXPECT_TRUE(stays->isVisible());
    EXPECT_FALSE(stays->isChecked()) << "só compensa em pilar alto";
    stays->setChecked(true);
    EXPECT_TRUE(s.dialog->read()->plan.stays);
    under->setCurrentIndex(1);
    EXPECT_FALSE(stays->isVisible());
    EXPECT_FALSE(s.dialog->read()->plan.stays) << "só nos pilares de aço";
    under->setCurrentIndex(2);
    stays->setChecked(false);
    for (const char* name : {"roofGables", "roofGate", "roofCladding", "roofFootings"}) EXPECT_TRUE(s.dialog->findChild<QWidget*>(name)->isVisible()) << name;
    s.type("roofSpan", "8");
    s.type("roofBay", "4,5");
    s.dialog->findChild<QSpinBox*>("roofBays")->setValue(1);
    QApplication::processEvents();
    shot(s.dialog, "62_pilares_de_aco");
    const auto r = s.dialog->read();
    ASSERT_TRUE(r) << s.status().toStdString();
    EXPECT_EQ(r->plan.under, viga::building::TrussRoofPlan::Under::Steel);
    EXPECT_TRUE(r->footings && r->plan.cladding);
    EXPECT_EQ(r->plan.eave, 0);
    const auto o = makeRoof({}, *r);
    ASSERT_EQ(o.error, "");
    EXPECT_EQ(o.failing, 0) << (o.notes.empty() ? "" : o.notes.back());
    EXPECT_EQ(o.footings, static_cast<int>(o.bars.pedestals.size()));
    auto& doc = *s.w.document();
    ASSERT_TRUE(doc.adoptRoof(o.project));
    ASSERT_TRUE(doc.analyze());
    std::map<model::JointKind, int> kinds;
    for (const auto& d : doc.jointDesigns()) {
        EXPECT_TRUE(d.ok()) << d.name << " " << (d.failures.empty() ? "" : d.failures.front());
        ++kinds[d.kind];
    }
    EXPECT_EQ(kinds[model::JointKind::Portal], 8) << "os dois banzos em cada um dos quatro pilares";
    EXPECT_EQ(kinds[model::JointKind::Base], static_cast<int>(o.bars.pedestals.size()));
    EXPECT_EQ(kinds[model::JointKind::Cap], static_cast<int>(o.bars.pedestals.size()) - 4);
    ASSERT_TRUE(doc.combined());
    for (const auto& d : doc.combined()->drift) EXPECT_LE(d.ratio(), 1 + 1e-9);
    // A mesa do pilar cobre o banzo, e não sobra pendência.
    const auto& m = doc.model();
    EXPECT_GE(m.sections().at(m.elements().at(o.bars.columns.front()).section).dimensions[1], viga::joints::flangeFor(m, o.bars.columns) - 1e-9);
    for (const auto& item : pendingItems(doc)) ADD_FAILURE() << item.piece.toStdString() << ": " << item.problem.toStdString();
    s.dialog->close();
    auto* canvas = s.w.findChild<Canvas3D*>();
    canvas->setSolids(Canvas3D::AllSolids);
    canvas->setShowLoads(false), canvas->setShowReactions(false), canvas->setShowDeformed(false);
    shot(&s.w, "62_galpao_de_aco_na_tela");
}

TEST(RoofUi, ShippedSteelShedPasses) {
    Document doc;
    doc.confirm = [](const QString&) { return true; };
    ASSERT_TRUE(doc.open(QString(VIGA_TESTS_DIR "/integration/exemplo_galpao_aco.viga")));
    ASSERT_TRUE(doc.analyze());
    for (const auto& d : doc.steelDesigns()) EXPECT_TRUE(d.ok()) << d.name << " " << (d.failures.empty() ? d.skipped : d.failures.front());
    for (const auto& d : doc.jointDesigns()) EXPECT_TRUE(d.ok()) << d.name;
    for (const auto& [id, d] : doc.footingDesigns()) EXPECT_TRUE(d.failures.empty()) << d.failures.front();
    EXPECT_TRUE(pendingItems(doc).empty()) << pendingItems(doc).front().problem.toStdString();
    // Sem a ligação de um contravento, a lista avisa.
    QSet<int> gussets;
    for (const auto& [id, j] : doc.model().joints())
        if (j.kind == model::JointKind::Gusset && gussets.isEmpty()) gussets.insert(id);
    ASSERT_TRUE(doc.removeJoints(gussets));
    ASSERT_TRUE(doc.analyze());
    bool told = false;
    for (const auto& item : pendingItems(doc)) told = told || item.problem.contains("falta a ligação de uma das pontas");
    EXPECT_TRUE(told);
}

TEST(RoofUi, ShippedClosedShedPasses) {
    Document doc;
    doc.confirm = [](const QString&) { return true; };
    ASSERT_TRUE(doc.open(QString(VIGA_TESTS_DIR "/integration/exemplo_galpao_fechado.viga")));
    ASSERT_TRUE(doc.analyze());
    for (const auto& d : doc.steelDesigns()) EXPECT_TRUE(d.ok()) << d.name << " " << (d.failures.empty() ? d.skipped : d.failures.front());
    for (const auto& d : doc.jointDesigns()) EXPECT_TRUE(d.ok()) << d.name;
    EXPECT_EQ(doc.columnDesigns().size(), 11u);
    EXPECT_TRUE(pendingItems(doc).empty()) << pendingItems(doc).front().problem.toStdString();
}

// Partindo de diagonais tão fracas que a estrutura flamba antes da carga, a escolha de perfis precisa chegar a uma que passa.
TEST(RoofUi, SizingLeavesABucklingStructure) {
    viga::building::TrussRoofPlan p;
    p.span = 10, p.panels = 6, p.bays = 1, p.end = 1.4, p.live = 1500, p.purlin = "Ue 250 x 85 x 25 x 2,00";
    viga::persistence::Project project;
    viga::building::TrussRoofBars bars;
    ASSERT_EQ(viga::building::buildTrussRoof(project.model, p, &bars), "");
    const auto now = project.model.sections().at(project.model.elements().at(bars.braces.front()).section);
    auto weak = now;
    weak.id = 0, weak.dimensions = {now.dimensions[0], 0.025, 0.0015}, weak.name = "U dobrado fraco";
    int id = 0;
    ASSERT_FALSE(project.model.putSection(weak, &id));
    QSet<int> webs;
    for (const auto* list : {&bars.braces, &bars.posts})
        for (int bar : *list) {
            webs << bar;
            ASSERT_FALSE(project.model.assign({bar}, std::nullopt, id));
        }
    project.analysis.combinations.enabled = true;
    Document doc;
    doc.confirm = [](const QString&) { return true; };
    doc.adopt(project);
    ASSERT_TRUE(doc.analyze());
    ASSERT_TRUE(doc.overload()) << "o caso precisa começar flambando";
    const auto sized = doc.sizeSteel(webs, Document::Grouping::Alike);
    EXPECT_EQ(sized.error, "");
    EXPECT_TRUE(sized.settled);
    doc.restore(sized.to);
    ASSERT_TRUE(doc.analyze());
    EXPECT_FALSE(doc.overload());
}

TEST(RoofUi, BuildsEverythingInOneUndoStep) {
    Screen s;
    ASSERT_TRUE(s.dialog);
    s.type("roofSpan", "6");
    s.dialog->findChild<QSpinBox*>("roofBays")->setValue(2);
    s.dialog->findChild<QComboBox*>("roofUnder")->setCurrentIndex(1);
    s.type("roofSoil", "180");
    s.dialog->findChild<QCheckBox*>("roofCladding")->setChecked(false);
    ASSERT_TRUE(s.make()->isEnabled()) << s.status().toStdString();
    bool created = false;
    QObject::connect(s.dialog, &RoofDialog::created, [&] { created = true; });
    s.make()->click();
    ASSERT_TRUE(created) << s.status().toStdString();
    const auto& o = *s.dialog->outcome();
    EXPECT_EQ(o.failing, 0) << s.status().toStdString();
    EXPECT_TRUE(s.status().contains("Pronta"));
    EXPECT_TRUE(s.status().contains("Banzos: U dobrado"));
    // As sapatas nascem com a cobertura, para o solo informado.
    EXPECT_EQ(o.footings, 6);
    EXPECT_TRUE(s.status().contains("6 sapatas")) << s.status().toStdString();
    EXPECT_TRUE(s.status().contains("180 kPa")) << s.status().toStdString();
    auto& doc = *s.w.document();
    EXPECT_TRUE(doc.solved());
    EXPECT_TRUE(doc.windSettings().shed.on);
    EXPECT_EQ(doc.columnDesigns().size(), 6u) << "os seis pilares saem armados";
    for (const auto& d : doc.steelDesigns()) EXPECT_TRUE(d.ok()) << d.name << " " << (d.failures.empty() ? d.skipped : d.failures.front());
    for (const auto& d : doc.jointDesigns()) EXPECT_TRUE(d.ok()) << d.name << " " << d.place;
    for (const auto& item : pendingItems(doc)) EXPECT_NE(static_cast<int>(item.level), static_cast<int>(Pending::Level::Fails)) << item.piece.toStdString() << ": " << item.problem.toStdString();
    ASSERT_EQ(doc.footingDesigns().size(), 6u);
    for (const auto& [id, d] : doc.footingDesigns()) EXPECT_TRUE(d.ok()) << id;
    for (const auto& [id, f] : doc.model().footings()) EXPECT_DOUBLE_EQ(f.soil, 180e3);
    // Pranchas, planilha e a aba Corte do aço trazem as tesouras.
    const auto& shop = doc.shop();
    ASSERT_EQ(shop.trusses.size(), 2u) << "a do meio recebe contravento dos dois lados";
    EXPECT_EQ(shop.trusses[0].count + shop.trusses[1].count, 3);
    QStringList titles;
    for (const auto& sheet : sheetsOf(doc)) titles << QString::fromStdString(sheet.title);
    EXPECT_TRUE(titles.join("|").contains("FABRICAÇÃO DAS TESOURAS"));
    EXPECT_TRUE(titles.join("|").contains("LISTA DE CORTES DOS PERFIS"));
    auto* cuts = s.w.findChild<QTextBrowser*>("cutting");
    s.w.findChild<QTabWidget*>("bottomTabs")->setCurrentWidget(cuts);
    QApplication::processEvents();
    EXPECT_TRUE(cuts->toPlainText().contains("Tesoura TS1")) << cuts->toPlainText().left(300).toStdString();
    EXPECT_NE(materialsXlsx(doc).size(), 0u);
    auto prices = doc.purchase();
    prices.profileStock = 12;
    ASSERT_TRUE(doc.setPurchase(prices));
    EXPECT_NE(doc.shop().cuts.front().stock, 6000);
    shot(s.dialog, "57_cobertura_montada");
    s.dialog->close();
    auto* canvas = s.w.findChild<Canvas3D*>();
    canvas->setSolids(Canvas3D::AllSolids);
    canvas->setShowLoads(false), canvas->setShowReactions(false), canvas->setShowDeformed(false);
    shot(&s.w, "57_cobertura_na_tela");
    s.w.findChild<QAction*>("actionUndo")->trigger();
    EXPECT_TRUE(doc.model().elements().empty()) << "um Ctrl+Z só";
    EXPECT_TRUE(doc.model().joints().empty());
}

TEST(RoofUi, ShippedShedWithStaysAndEavesPasses) {
    Document doc;
    doc.confirm = [](const QString&) { return true; };
    ASSERT_TRUE(doc.open(QString(VIGA_TESTS_DIR "/integration/exemplo_galpao_beiral.viga")));
    ASSERT_TRUE(doc.analyze());
    for (const auto& d : doc.steelDesigns()) EXPECT_TRUE(d.ok()) << d.name << " " << (d.failures.empty() ? d.skipped : d.failures.front());
    for (const auto& d : doc.jointDesigns()) EXPECT_TRUE(d.ok()) << d.name;
    for (const auto& [id, d] : doc.footingDesigns()) EXPECT_TRUE(d.failures.empty()) << d.failures.front();
    EXPECT_TRUE(pendingItems(doc).empty()) << pendingItems(doc).front().problem.toStdString();
    // Chapa dos dois lados do pilar: sem uma delas, a lista avisa.
    QSet<int> one;
    for (const auto& [id, j] : doc.model().joints())
        if (j.kind == model::JointKind::Portal && j.bar && one.isEmpty()) one.insert(id);
    ASSERT_FALSE(one.isEmpty());
    ASSERT_TRUE(doc.removeJoints(one));
    ASSERT_TRUE(doc.analyze());
    bool told = false;
    for (const auto& item : pendingItems(doc)) told = told || item.problem.contains("Nó de tesoura sem a ligação");
    EXPECT_TRUE(told);
    EXPECT_EQ(doc.createJoints({}), 1);
    EXPECT_TRUE(pendingItems(doc).empty());
}

// Galpão montado até a 0.63.0: o apoio no chão e a sapata mais funda. A lista avisa, e um comando conserta; Ctrl+Z volta tudo.
TEST(RoofUi, OldShedsGetTheBuriedStretch) {
    for (const auto under : {viga::building::TrussRoofPlan::Under::Concrete, viga::building::TrussRoofPlan::Under::Steel}) {
        viga::persistence::Project project;
        viga::building::TrussRoofPlan p;
        p.span = 8, p.panels = 6, p.bays = 1, p.under = under, p.feet = viga::building::TrussRoofPlan::Feet::Fixed, p.gablePosts = 1;
        ASSERT_EQ(viga::building::buildTrussRoof(project.model, p), "");
        project.analysis.selfWeight = true, project.analysis.combinations.enabled = true;
        project.wind.shed.on = true;
        viga::actions::applyShedWind(project.model, viga::actions::computeShedWind(project.model, project.wind));
        Document doc;
        doc.confirm = [](const QString&) { return true; };
        doc.adopt(project);
        ASSERT_TRUE(doc.analyze());
        EXPECT_TRUE(doc.buriedGap().footings.empty()) << "sem sapata, nada a dizer";
        viga::model::Footing f;
        for (const auto& [id, item] : doc.model().materials())
            if (viga::model::looksConcrete(item)) f.material = id;
        f.soil = 200e3, f.depth = 1;
        const auto supports = doc.model().supports();
        QSet<int> nodes;
        for (const auto& [node, support] : supports) nodes << node;
        ASSERT_EQ(doc.createFootings(f, nodes), static_cast<int>(supports.size()));
        ASSERT_TRUE(doc.analyze());
        const auto told = [&] {
            for (const auto& item : pendingItems(doc))
                if (item.advice.contains("Descer os apoios")) return true;
            return false;
        };
        EXPECT_TRUE(told());
        const auto before = doc.model();
        const auto wind = doc.windSettings();
        const double gap = doc.buriedGap().height;
        EXPECT_GT(gap, 0.3);
        ASSERT_TRUE(doc.lowerSupports());
        EXPECT_FALSE(told());
        EXPECT_TRUE(doc.buriedGap().footings.empty());
        EXPECT_NEAR(doc.windSettings().shed.below, -gap, 1e-9);
        for (const auto& [node, support] : doc.model().supports()) EXPECT_NEAR(doc.model().point3d(node).z, -gap, 1e-9);
        for (const auto& [id, d] : doc.footingDesigns()) EXPECT_TRUE(d.ok()) << (d.failures.empty() ? d.errors.front() : d.failures.front());
        EXPECT_FALSE(doc.lowerSupports()) << "uma vez só";
        doc.undoStack()->undo();
        EXPECT_TRUE(doc.model() == before);
        EXPECT_TRUE(doc.windSettings() == wind);
        ASSERT_TRUE(doc.analyze());
        EXPECT_TRUE(told());
        doc.undoStack()->redo();
        ASSERT_TRUE(doc.analyze());
        EXPECT_NEAR(doc.windSettings().shed.below, -gap, 1e-9);
        EXPECT_FALSE(told());
    }
}
