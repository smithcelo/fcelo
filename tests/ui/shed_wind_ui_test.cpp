// Vento em galpão na tela: janela, desenho, aplicar, combinações, memorial e gravação.
#include "helpers/Shed.h"
#include "ui/ActionDialogs.h"
#include "ui/Canvas3D.h"
#include "ui/MainWindow.h"
#include "ui/Pending.h"
#include "ui/Report.h"
#include "ui/ResultsText.h"
#include "ui/WindSketch.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTest>
#include <QTextEdit>
#include <gtest/gtest.h>

using namespace viga::ui;
namespace model = viga::model;
using viga::tests::Shed;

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
        // Sem o vento digitado do modelo de teste.
        auto p = Shed{}.build();
        std::vector<int> typed;
        for (const auto& [id, l] : p.model.loads())
            if (model::isWind(l.action)) typed.push_back(id);
        p.model.remove({}, {}, typed);
        doc().adopt(p);
    }
    Document& doc() { return *w.document(); }
};
}

TEST(ShedWindUi, PendingListAsksForTheWindAndSaysWhenItIsOld) {
    Screen s;
    ASSERT_TRUE(s.doc().analyze());
    const auto says = [&](const char* what) {
        const auto all = pendingItems(s.doc());
        return std::any_of(all.begin(), all.end(), [&](const Pending& p) { return p.problem.contains(what); });
    };
    EXPECT_TRUE(says("Não há vento no telhado"));
    viga::actions::WindSettings w;
    w.shed.on = true;
    ASSERT_TRUE(s.doc().applyWind(w));
    ASSERT_TRUE(s.doc().analyze());
    EXPECT_FALSE(says("Não há vento no telhado"));
    EXPECT_FALSE(says("mudou depois"));
    // Uma terça a menos: as vizinhas teriam de levar mais.
    int purlin = 0;
    for (const auto& [id, l] : s.doc().model().loads())
        if (l.origin == model::LoadOrigin::Wind && l.direction == model::LoadDirection::Y && l.segments.size() > 1) purlin = l.segments[1].element;
    ASSERT_GT(purlin, 0);
    s.doc().select({}, {purlin});
    s.doc().deleteSelection();
    ASSERT_TRUE(s.doc().analyze());
    EXPECT_TRUE(says("mudou depois"));
}

TEST(ShedWindUi, WindowAppliesAndEverythingFollows) {
    Screen s;
    WindDialog d(&s.doc());
    d.show();
    auto* building = d.findChild<QComboBox*>("windBuilding");
    ASSERT_TRUE(building);
    EXPECT_EQ(building->currentIndex(), 1) << "telhado inclinado e sem lajes: já abre como galpão";
    auto* report = d.findChild<QTextEdit*>("windReport");
    auto* status = d.findChild<QLabel*>("windStatus");
    EXPECT_TRUE(report->toPlainText().contains("terças")) << status->text().toStdString();
    EXPECT_FALSE(d.findChild<QLineEdit*>("windDragX")->isVisible());
    EXPECT_FALSE(d.findChild<QComboBox*>("windFace")->isVisible());
    // Portão grande: aparecem a face e a relação.
    auto* openings = d.findChild<QComboBox*>("windOpenings");
    openings->setCurrentIndex(3);
    EXPECT_TRUE(d.findChild<QComboBox*>("windFace")->isVisible());
    auto* ratio = d.findChild<QLineEdit*>("windRatio");
    ratio->setText("6"), emit ratio->textEdited("6");
    EXPECT_TRUE(report->toPlainText().contains("+0,80")) << report->toPlainText().toStdString();
    shot(&d, "vento_galpao");
    ratio->setText("abc"), emit ratio->textEdited("abc");
    EXPECT_TRUE(status->text().contains("inválido"));
    ratio->setText("6"), emit ratio->textEdited("6");
    d.findChild<QPushButton*>("windApply")->click();
    EXPECT_TRUE(status->text().contains("telhado")) << status->text().toStdString();
    EXPECT_TRUE(s.doc().windSettings().shed.on);
    ASSERT_TRUE(s.doc().analyze());
    const auto text = combinationsHtml(s.doc().model(), *s.doc().combined(), s.doc().shownCombination());
    EXPECT_TRUE(text.contains("H/300") && text.contains("NBR 8800"));
    // Cada combinação mostra só as cargas dela.
    s.w.findChild<QAction*>("actionView3d")->setChecked(true);
    QTest::qWait(30);
    for (std::size_t i = 0; i < s.doc().combined()->list.size(); ++i)
        if (s.doc().combined()->list[i].factors[static_cast<std::size_t>(model::Action::WindXPlus)] > 1.3 && s.doc().combined()->list[i].factors[1] == 0) {
            s.doc().showCombination(static_cast<int>(i));
            break;
        }
    int shown = 0, wind = 0;
    for (const auto& [id, l] : s.doc().model().loads()) {
        if (!model::isWind(l.action)) continue;
        ++wind, shown += s.doc().loadShown(l);
    }
    EXPECT_GT(wind, 100);
    EXPECT_LT(shown, wind / 3);
    s.w.findChild<Canvas3D*>()->setStressColors(false);
    shot(&s.w, "vento_galpao_3d");
    // Memorial com o resumo, sem despejar as cargas uma a uma.
    const auto html = reportHtml(s.doc(), {}, 900);
    EXPECT_TRUE(html.contains("cargas do vento no galpão"));
    EXPECT_TRUE(html.contains("Para cima"));
    // Refazer troca; tirar tira tudo; e volta com desfazer.
    const auto count = s.doc().model().loads().size();
    d.findChild<QPushButton*>("windApply")->click();
    EXPECT_EQ(s.doc().model().loads().size(), count);
    d.findChild<QPushButton*>("windRemove")->click();
    EXPECT_EQ(s.doc().model().loads().size(), count - static_cast<std::size_t>(wind));
    s.doc().undoStack()->undo();
    EXPECT_EQ(s.doc().model().loads().size(), count);
}

TEST(ShedWindUi, SketchCoversEveryCase) {
    for (const bool wide : {false, true}) {
        Shed shed;
        shed.bays = wide ? 8 : 2;
        const auto m = shed.build().model;
        viga::actions::WindSettings w;
        w.shed.on = true;
        const auto wind = viga::actions::computeShedWind(m, w);
        ASSERT_TRUE(wind.errors.empty());
        const auto image = shedWindImage(wind, 700);
        EXPECT_EQ(image.width(), 1400);
        if (const char* folder = std::getenv("VIGA_SHOTS")) image.save(QString("%1/vento_desenho_%2.png").arg(folder).arg(wide));
        EXPECT_FALSE(shedWindHtml(wind, w).isEmpty());
        w.directions = {true, false, false, false};
        EXPECT_LT(shedWindImage(viga::actions::computeShedWind(m, w), 700).height(), image.height());
    }
    EXPECT_TRUE(shedWindImage({}, 700).isNull());
}
