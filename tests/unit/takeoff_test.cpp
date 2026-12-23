// Quantitativo de materiais, conferido à mão.
#include "core/concrete/Formulas.h"
#include "core/concrete/Takeoff.h"
#include "core/solver/Solver.h"
#include "ui/MainWindow.h"

#include <QTabWidget>
#include <QTest>
#include <QTextEdit>
#include <gtest/gtest.h>

#include <cstdlib>

using namespace viga::model;
namespace rc = viga::concrete;

namespace {
// Viga de 6 m (20x50) no concreto do exemplo e um pilar de 3 m (20x20) em um
// segundo concreto.
StructuralModel frame(double load = 20e3) {
    StructuralModel m;
    m.addExampleLibrary();
    int beamSection = 0, columnSection = 0, c40 = 0;
    EXPECT_FALSE(m.putSection({0, "V", 0, 0, "cm2", "cm4", "rectangle", {0.2, 0.5}, "cm"}, &beamSection));
    EXPECT_FALSE(m.putSection({0, "P", 0, 0, "cm2", "cm4", "rectangle", {0.2, 0.2}, "cm"}, &columnSection));
    Material other{0, "Concreto C40", 35e9, "GPa", 3.5e6, 40e6, 25e3};
    EXPECT_FALSE(m.putMaterial(other, &c40));
    EXPECT_FALSE(m.addNodeAt(0, 0, false));
    EXPECT_FALSE(m.addNodeAt(6, 0, false));
    EXPECT_FALSE(m.addNodeAt(6, -3, false));
    ElementId beam = 0, column = 0;
    EXPECT_FALSE(m.addElement(1, 2, &beam));
    EXPECT_FALSE(m.addElement(3, 2, &column));
    m.assign({beam}, 2, beamSection);
    m.assign({column}, c40, columnSection);
    EXPECT_FALSE(m.setSupport(1, kPinned));
    EXPECT_FALSE(m.setSupport(3, kFixed));
    EXPECT_FALSE(m.addLoad(LoadType::Distributed, 0, 6, -load));
    return m;
}
std::map<int, rc::Design> designsOf(const StructuralModel& m) {
    const auto a = viga::solver::analyze(m);
    EXPECT_TRUE(a.results);
    std::map<int, rc::Design> out;
    for (const auto& [id, detail] : m.details()) out[id] = rc::design(m, *a.results, detail);
    return out;
}
}

TEST(Takeoff, VolumesPerMaterialMatchHandCalculation) {
    const auto m = frame();
    const auto t = rc::takeoff(m, {});
    ASSERT_EQ(t.materials.size(), 2u);
    EXPECT_NEAR(t.materials[0].volume, 0.2 * 0.5 * 6, 1e-12);
    EXPECT_NEAR(t.materials[1].volume, 0.2 * 0.2 * 3, 1e-12);
    EXPECT_NEAR(t.volume, 0.72, 1e-12);
    EXPECT_NEAR(t.materials[0].mass, 0.6 * 25e3 / 9.81, 1e-9);
    EXPECT_EQ(t.undetailedBeams, 1);
    EXPECT_EQ(t.columns, 1);
    EXPECT_TRUE(t.steel.empty());
}

TEST(Takeoff, SteelByDiameterAddsUpToTheDetail) {
    auto m = frame();
    ASSERT_FALSE(m.setDetail({0, {1}, {}}));
    const auto designs = designsOf(m);
    const auto& d = designs.begin()->second;
    ASSERT_TRUE(d.ok());
    const auto t = rc::takeoff(m, designs);
    ASSERT_EQ(t.counted.size(), 1u);
    ASSERT_FALSE(t.steel.empty());
    double length = 0, mass = 0, bars = 0;
    for (const auto& item : t.steel) {
        length += item.length;
        mass += item.mass;
        EXPECT_NEAR(item.mass, item.length * rc::barMass(item.diameter), 1e-9);
    }
    for (const auto& bar : d.bars) bars += bar.length();
    EXPECT_NEAR(mass, d.steelMass + d.stirrupMass, 1e-6);
    EXPECT_NEAR(t.steelMass, mass, 1e-9);
    EXPECT_NEAR(length, bars + d.stirrupMass / rc::barMass(d.phiStirrup), 1e-6);
}

TEST(Takeoff, LeavesOutWhatIsNotReliableAndSaysSo) {
    auto m = frame(90e3);  // a viga não passa
    ASSERT_FALSE(m.setDetail({0, {1}, {}}));
    const auto pending = rc::takeoff(m, {});
    EXPECT_EQ(pending.pending.size(), 1u);
    const auto t = rc::takeoff(m, designsOf(m));
    EXPECT_EQ(t.failing.size(), 1u);
    EXPECT_TRUE(t.counted.empty());
    EXPECT_EQ(t.steelMass, 0);
}

TEST(Takeoff, TabShowsVolumesAndSteelAndStaysOpen) {
    viga::ui::MainWindow w{"inexistente"};
    w.confirmDiscard = [] { return true; };
    w.document()->confirm = [](const QString&) { return true; };
    w.resize(1300, 850);
    w.show();
    ASSERT_TRUE(QTest::qWaitForWindowExposed(&w));
    ASSERT_TRUE(w.openProject(QString(VIGA_TESTS_DIR) + "/integration/exemplo_viga_concreto.viga"));
    auto* tabs = w.findChild<QTabWidget*>("bottomTabs");
    auto* tab = w.findChild<QTextEdit*>("takeoff");
    ASSERT_NE(tab, nullptr);
    tabs->setCurrentWidget(tab);
    EXPECT_TRUE(tab->toPlainText().contains("Concreto (exemplo)"));
    EXPECT_TRUE(tab->toPlainText().contains("1,000"));  // 0,2 x 0,5 x 10 m
    EXPECT_TRUE(tab->toPlainText().contains("Calcule (F5)"));
    ASSERT_TRUE(w.document()->analyze());
    EXPECT_EQ(tabs->currentWidget(), tab);  // calcular não tira o usuário da aba
    const QString text = tab->toPlainText();
    EXPECT_TRUE(text.contains(QString::fromUtf8("φ12,5")));
    EXPECT_TRUE(text.contains("Total de aço"));
    EXPECT_TRUE(text.contains("80,9 kg"));
    if (const char* folder = std::getenv("VIGA_SHOTS"))
        w.grab().save(QString("%1/quantitativo.png").arg(folder));
}
