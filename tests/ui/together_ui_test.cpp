// As três considerações novas na janela: prédio e fundação juntos, temperatura e retração, laje lisa
// contra o vento.
#include "helpers/Building.h"
#include "helpers/Flat.h"
#include "ui/Document.h"
#include "ui/MainWindow.h"
#include "ui/Report.h"

#include <QCheckBox>
#include <QLabel>
#include <QLineEdit>
#include <QTableWidget>
#include <QTest>
#include <gtest/gtest.h>

#include <cmath>
#include <cstdlib>
#include <memory>

using namespace viga;
using namespace viga::ui;

namespace {
struct Window {
    std::unique_ptr<MainWindow> w = std::make_unique<MainWindow>("inexistente");
    Window() {
        w->confirmDiscard = [] { return true; };
        doc().confirm = [](const QString&) { return true; };
        w->resize(1500, 1000);
        w->show();
        EXPECT_TRUE(QTest::qWaitForWindowExposed(w.get()));
    }
    Document& doc() { return *w->document(); }
    template <class T> T* find(const char* name) { return w->findChild<T*>(name); }
    double reaction(int node) {
        for (const auto& q : doc().spatialResults()->reactions)
            if (q.node == node) return q.value[2];
        return 0;
    }
    void shot(const char* name) {
        QCoreApplication::processEvents();
        if (const char* folder = std::getenv("VIGA_SHOTS")) w->grab().save(QString("%1/%2.png").arg(folder, name));
    }
};
}

TEST(TogetherUi, RaftSettlementReachesTheBuilding) {
    Window s;
    tests::Building b;
    b.build();
    model::Footing f;
    f.node = b.node.at({0, 0, 0}), f.material = b.concrete, f.kind = model::FootingKind::Raft;
    for (const auto& [key, id] : b.node)
        if (std::get<2>(key) == 0 && id != f.node) f.others.push_back(id);
    f.a = 16, f.b = 9, f.shift = 7.5, f.shiftY = 4, f.h = 0.4, f.subgrade = 15e6, f.gap = 0.1;
    ASSERT_FALSE(b.m.putFooting(f));
    s.doc().restore(b.m);
    auto* box = s.find<QCheckBox>("considerShared");
    ASSERT_TRUE(box);
    EXPECT_FALSE(box->isChecked()) << "nada muda sozinho";
    ASSERT_TRUE(s.doc().analyze());
    const int corner = b.node.at({0, 0, 0}), middle = b.node.at({1, 1, 0});
    const double before = s.reaction(middle), edge = s.reaction(corner);
    box->click();
    EXPECT_TRUE(s.doc().analysisOptions().soilShared);
    ASSERT_TRUE(s.doc().solved()) << "já calculado: calcula de novo";
    EXPECT_GT(std::abs(s.reaction(middle) - before) + std::abs(s.reaction(corner) - edge), 2e3);
    EXPECT_TRUE(s.find<QLabel>("considerSharedHint")->text().contains("Neste projeto: 1"));
    ASSERT_TRUE(s.doc().vibrate({}));
    const double soft = s.doc().vibration()->modes.front().frequency;
    // Mexer no radier muda o prédio: os resultados saem da tela.
    auto next = s.doc().model();
    auto thicker = next.footings().begin()->second;
    thicker.h = 0.6;
    ASSERT_FALSE(next.putFooting(thicker));
    s.doc().restore(next);
    EXPECT_FALSE(s.doc().solved());
    box->click();
    ASSERT_TRUE(s.doc().analyze());
    EXPECT_NEAR(s.reaction(middle), before, 1);
    ASSERT_TRUE(s.doc().vibrate({}));
    EXPECT_GT(s.doc().vibration()->modes.front().frequency, soft);
    thicker.h = 0.5;
    ASSERT_FALSE(next.putFooting(thicker));
    s.doc().restore(next);
    EXPECT_TRUE(s.doc().solved()) << "desligado, o radier é à parte";
}

TEST(TogetherUi, FlatSlabTakesTheWindAndItsSteelFollows) {
    Window s;
    tests::FlatBuilding b(3, 3, 6, 6, 0.20, 0.4, 0.4, 4);
    b.wind(20e3);
    s.doc().restore(b.m);
    ASSERT_TRUE(s.doc().analyze());
    const auto steel = [&] {
        double mass = 0;
        for (const auto& d : s.doc().slabDesigns()) mass += d.steelMass;
        return mass;
    };
    const double before = steel();
    EXPECT_FALSE(s.doc().slabDesigns().front().swayed);
    auto* box = s.find<QCheckBox>("considerSlabFrames");
    ASSERT_TRUE(box);
    box->click();
    ASSERT_TRUE(s.doc().solved());
    EXPECT_TRUE(s.doc().slabDesigns().front().swayed);
    EXPECT_GT(steel(), before);
    EXPECT_FALSE(s.doc().slabSwings().empty());
    s.w->findChild<QAction*>("actionConsiderations")->trigger();
    s.shot("juntos_laje");
    // Sem calcular, a laje avisa que faltam os momentos do vento.
    s.doc().setAnalysisOptions([&] { auto o = s.doc().analysisOptions(); o.deflectionRatio = 300; return o; }());
    ASSERT_FALSE(s.doc().solved());
    const auto& notes = s.doc().slabDesigns().front().notes;
    EXPECT_TRUE(std::any_of(notes.begin(), notes.end(), [](const auto& n) { return n.find("depois de calcular") != std::string::npos; }));
    ASSERT_TRUE(s.doc().analyze());
    EXPECT_TRUE(s.doc().slabDesigns().front().swayed);
    box->click();
    EXPECT_NEAR(steel(), before, 1e-6) << "desligar volta ao de antes";
}

TEST(TogetherUi, TemperatureIsTurnedOnFromThePanel) {
    Window s;
    tests::Building b;
    b.x = {0, 6, 12, 18, 24, 30, 36}, b.floors = 2;
    b.build();
    s.doc().restore(b.m);
    auto *box = s.find<QCheckBox>("considerStrain");
    auto *heat = s.find<QLineEdit>("considerHeat"), *shrinkage = s.find<QLineEdit>("considerShrinkage");
    ASSERT_TRUE(box && heat && shrinkage);
    EXPECT_TRUE(s.find<QLabel>("considerStrainHint")->text().contains("36 m sem junta"));
    EXPECT_FALSE(heat->isEnabled());
    ASSERT_TRUE(s.doc().analyze());
    const auto count = s.doc().combined()->list.size();
    box->click();
    ASSERT_TRUE(s.doc().solved());
    EXPECT_GT(s.doc().combined()->list.size(), 2 * count);
    EXPECT_TRUE(heat->isEnabled());
    heat->setText("15"), heat->setModified(true);
    emit heat->editingFinished();
    EXPECT_DOUBLE_EQ(s.doc().analysisOptions().strain.fall, 15);
    EXPECT_DOUBLE_EQ(s.doc().analysisOptions().strain.rise, 15);
    shrinkage->setText("20"), shrinkage->setModified(true);
    emit shrinkage->editingFinished();
    EXPECT_NEAR(s.doc().analysisOptions().strain.shrinkage, 20e-5, 1e-12);
    heat->setText("abc"), heat->setModified(true);
    emit heat->editingFinished();
    EXPECT_EQ(heat->text(), "15") << "valor que não serve volta ao anterior";
    const auto& notes = s.doc().spatialResults()->notes;
    EXPECT_TRUE(std::any_of(notes.begin(), notes.end(), [](const auto& n) { return n.find("aço corrido") != std::string::npos; }));
    s.w->findChild<QAction*>("actionConsiderations")->trigger();
    s.shot("juntos_temperatura");
    // Sem as combinações, não há onde entrar.
    s.find<QCheckBox>("considerCombinations")->click();
    EXPECT_FALSE(box->isEnabled());
    EXPECT_TRUE(s.find<QLabel>("considerStrainHint")->text().contains("combinações"));
}

TEST(TogetherUi, TheHeldFloorGetsItsSteel) {
    Window s;
    tests::Building b;
    b.x = {0, 6, 12, 18, 24, 30, 36}, b.columnB = 0.4, b.columnH = 0.6, b.floors = 2;
    b.build();
    s.doc().restore(b.m);
    ASSERT_TRUE(s.doc().analyze());
    const auto extra = [&] {
        double out = 0;
        for (const auto& d : s.doc().slabDesigns())
            for (const auto& bar : d.steel)
                if (bar.face == slabs::SlabFace::Tension) out += bar.mass;
        return out;
    };
    EXPECT_EQ(extra(), 0) << "desligada, nada muda";
    const double before = s.doc().takeoff().slabSteelMass;
    s.find<QCheckBox>("considerStrain")->click();
    ASSERT_TRUE(s.doc().solved());
    ASSERT_GT(extra(), 0);
    EXPECT_NEAR(s.doc().takeoff().slabSteelMass - before, extra(), 0.01 * extra());
    // No primeiro piso, preso pelos pilares curtos, as barras resistem à tração inteira.
    const auto& pull = s.doc().spatialResults()->pulls.front();
    EXPECT_EQ(pull.axis, 0);
    EXPECT_NEAR(pull.box[1] - pull.box[0], 36, 1e-6);
    double carried = 0;
    for (const auto& d : s.doc().slabDesigns())
        for (const auto& bar : d.steel)
            if (bar.face == slabs::SlabFace::Tension && bar.alongX && std::abs(d.rect.z - pull.z) < 1e-6 && d.rect.x0 < 1e-6)
                carried += bar.provided * d.rect.ly() * 500e6 / 1.15;
    EXPECT_GE(carried, pull.force * (1 - 1e-6));
    EXPECT_TRUE(reportHtml(s.doc(), {}, 600).contains("Corridas contra a retração, direção x"));
    s.find<QCheckBox>("considerStrain")->click();
    EXPECT_EQ(extra(), 0);
    EXPECT_NEAR(s.doc().takeoff().slabSteelMass, before, 1e-6);
}
