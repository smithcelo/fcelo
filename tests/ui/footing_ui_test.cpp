// Sapatas, itens prontos, edição da carga das lajes e exibição por tipo.
#include "core/concrete/Takeoff.h"
#include "ui/DetailViews.h"
#include "ui/FootingDialog.h"
#include "ui/GroupPanel.h"
#include <QTreeWidget>
#include "ui/MainWindow.h"
#include "ui/PresetItems.h"
#include "ui/Report.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QTableWidget>
#include <QTest>
#include <QTextEdit>
#include <gtest/gtest.h>

#include <cmath>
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
    template <class T> T* find(const char* name) {
        auto* out = w.findChild<T*>(name);
        EXPECT_TRUE(out) << name;
        return out;
    }
    int preset(const char* piece, bool concrete) {
        int i = 0;
        if (concrete) {
            for (const auto& item : model::presetMaterials()) {
                ++i;
                if (item.name.find(piece) != std::string::npos) return -i;
            }
        } else {
            for (const auto& item : model::presetSections()) {
                ++i;
                if (item.name.find(piece) != std::string::npos) return -i;
            }
        }
        ADD_FAILURE() << piece;
        return 0;
    }
    void bar(model::Point3 a, model::Point3 b, int section) {
        EXPECT_TRUE(doc().addBar(a, b));
        const int id = doc().model().elements().rbegin()->first;
        doc().select({}, {id});
        EXPECT_TRUE(doc().assignToSelection(preset("C30", true), section));
        doc().clearSelection();
    }
    // Dois pavimentos, 2 x 1 vãos: só com materiais e seções prontos.
    void building() {
        const int column = preset("20x40", false), beam = preset("15x50", false);
        for (int k = 0; k < 2; ++k) {
            const double z = 3.0 * k;
            for (double x : {0.0, 4.0, 8.0})
                for (double y : {0.0, 5.0}) bar({x, y, z}, {x, y, z + 3}, column);
            for (double y : {0.0, 5.0})
                for (double x : {0.0, 4.0}) bar({x, y, z + 3}, {x + 4, y, z + 3}, beam);
            for (double x : {0.0, 4.0, 8.0}) bar({x, 0, z + 3}, {x, 5, z + 3}, beam);
        }
        QSet<int> base;
        for (const auto& [id, n] : doc().model().nodes())
            if (std::abs(n.y) < 1e-9) base.insert(id);
        EXPECT_TRUE(doc().setSupport(base, model::kFixed3d));
        model::Slab slab;
        slab.material = preset("C25", true);
        EXPECT_TRUE(doc().createSlabs(slab));
        view().fit();
        QApplication::processEvents();
    }
    model::Footing data() {
        model::Footing f;
        f.material = preset("C25", true);
        f.friction = 0;
        return f;
    }
    void click(QPointF at, Qt::KeyboardModifiers keys = Qt::NoModifier) {
        view().repaint();
        QTest::mouseClick(&view(), Qt::LeftButton, keys, at.toPoint());
        QApplication::processEvents();
    }
    QPointF slabCentre(int id) {
        QPointF c;
        for (int node : doc().model().slabs().at(id).corners)
            c += view().camera().toScreen(doc().model().point3d(node)) / 4;
        return c;
    }
};
}

TEST(PresetsUi, ConcretesAndSectionsAreInTheListsWithoutSavingAnything) {
    Screen s;
    ASSERT_TRUE(s.doc().addBar({0, 0, 0}, {5, 0, 0}));
    s.doc().select({}, {1});
    const auto count = s.doc().model().materials().size();
    auto* box = s.find<QComboBox>("elementMaterial");
    const int at = box->findText("Concreto C30", Qt::MatchStartsWith);
    ASSERT_GE(at, 0);
    EXPECT_EQ(box->currentText(), QString::fromUtf8("Não definido")) << "nada é escolhido sozinho";
    EXPECT_EQ(s.doc().model().materials().size(), count) << "os prontos não enchem o projeto";
    emit box->activated(at);
    const auto& e = s.doc().model().elements().at(1);
    ASSERT_TRUE(e.material);
    EXPECT_NEAR(s.doc().model().materials().at(e.material).strengthCompression, 30e6, 1);
    // Escolher de novo não duplica.
    s.doc().selectElements();
    ASSERT_TRUE(s.doc().assignToSelection(s.preset("C30", true), std::nullopt));
    EXPECT_EQ(s.doc().model().materials().size(), count + 1);
    box = s.find<QComboBox>("elementSection");
    for (const char* name : {"Retangular 15x40 cm", "Retangular 20x50 cm", "Quadrada 30x30 cm"})
        EXPECT_GE(box->findText(name), 0) << name;
    emit box->activated(box->findText("Quadrada 30x30 cm"));
    const auto& section = s.doc().model().sections().at(s.doc().model().elements().at(1).section);
    EXPECT_NEAR(section.area, 0.09, 1e-12);
    // Um passo só para desfazer: some do elemento e do projeto.
    s.doc().undoStack()->undo();
    EXPECT_EQ(s.doc().model().elements().at(1).section, 0);
    shot(&s.w, "prontos");
}

TEST(SlabPanelUi, ClickSelectsTheSlabAndTheLoadIsEditedInThePanel) {
    Screen s;
    s.building();
    ASSERT_TRUE(s.doc().analyze());
    const double before = s.doc().spatialResults()->reactions[0].value[2];
    ASSERT_EQ(s.doc().model().slabs().size(), 4u);
    // A laje de cima fica na frente das de baixo.
    const int top = [&] {
        for (const auto& [id, slab] : s.doc().model().slabs())
            if (s.doc().model().point3d(slab.corners[0]).z > 5) return id;
        return 0;
    }();
    s.click(s.slabCentre(top) + QPointF(14, 14));
    ASSERT_EQ(s.doc().selectedSlabs(), QSet<int>{top});
    EXPECT_TRUE(s.doc().selectedElements().isEmpty());
    auto* live = s.find<QLineEdit>("slabPanelLive");
    EXPECT_EQ(live->text(), "1,5");
    shot(&s.w, "laje-selecionada");
    live->setText("4");
    emit live->editingFinished();
    EXPECT_NEAR(s.doc().model().slabs().at(top).live, 4000, 1e-9);
    EXPECT_FALSE(s.doc().solved()) << "a carga mudou: precisa calcular de novo";
    ASSERT_TRUE(s.doc().analyze());
    double sum = 0;
    for (const auto& r : s.doc().spatialResults()->reactions) sum += r.value[2];
    EXPECT_GT(s.doc().spatialResults()->reactions[0].value[2] + 1, before);
    // Shift junta outra; o campo com valores diferentes fica vazio e altera as duas.
    const int other = [&] {
        for (const auto& [id, slab] : s.doc().model().slabs())
            if (id != top && s.doc().model().point3d(slab.corners[0]).z > 5) return id;
        return 0;
    }();
    s.click(s.slabCentre(other) + QPointF(14, 14), Qt::ShiftModifier);
    // Solta o Shift: senão o Qt o considera apertado nos testes seguintes.
    QTest::keyRelease(&s.w, Qt::Key_Shift);
    ASSERT_EQ(s.doc().selectedSlabs(), (QSet<int>{top, other}));
    live = s.find<QLineEdit>("slabPanelLive");
    EXPECT_TRUE(live->text().isEmpty());
    auto* finishes = s.find<QLineEdit>("slabPanelFinishes");
    finishes->setText("1,2");
    emit finishes->editingFinished();
    EXPECT_NEAR(s.doc().model().slabs().at(top).finishes, 1200, 1e-9);
    EXPECT_NEAR(s.doc().model().slabs().at(other).finishes, 1200, 1e-9);
    EXPECT_NEAR(s.doc().model().slabs().at(top).live, 4000, 1e-9) << "o resto não muda";
    // Concreto pronto direto no painel; valor impossível é recusado.
    auto* concrete = s.find<QComboBox>("slabPanelMaterial");
    emit concrete->activated(concrete->findText("Concreto C35", Qt::MatchStartsWith));
    EXPECT_NEAR(s.doc().model().materials().at(s.doc().model().slabs().at(top).material).strengthCompression, 35e6, 1);
    auto* h = s.find<QLineEdit>("slabPanelThickness");
    h->setText("200");
    emit h->editingFinished();
    EXPECT_NEAR(s.doc().model().slabs().at(top).thickness, 0.10, 1e-12);
    // Delete exclui só as lajes; desfazer devolve.
    ASSERT_TRUE(s.doc().deleteSelection());
    EXPECT_EQ(s.doc().model().slabs().size(), 2u);
    EXPECT_FALSE(s.doc().model().elements().empty());
    s.doc().undoStack()->undo();
    EXPECT_EQ(s.doc().model().slabs().size(), 4u);
}

TEST(VisibilityUi, BeamsColumnsAndSlabsHaveTheirOwnSwitches) {
    Screen s;
    s.building();
    ASSERT_TRUE(s.doc().analyze());
    s.view().setDiagrams(0);
    const auto shownBars = [&](bool vertical) {
        int n = 0;
        for (const auto& [id, e] : s.doc().model().elements())
            n += s.view().visibleElement(id) && s.doc().model().vertical(id) == vertical;
        return n;
    };
    // Mesmo com um grupo próprio, o botão de vigas vale para todas.
    ASSERT_TRUE(s.doc().groupWith("Vigas externas", {13, 14}));
    s.find<QCheckBox>("showBeams")->click();
    EXPECT_EQ(shownBars(false), 0);
    EXPECT_EQ(shownBars(true), 12);
    EXPECT_TRUE(s.find<QLabel>("hiddenGroupsBanner")->isVisible());
    EXPECT_FALSE(s.find<QAction>("actionShowBeams")->isChecked()) << "menu e caixa andam juntos";
    s.find<QCheckBox>("showColumns")->click();
    EXPECT_EQ(shownBars(true), 0);
    // Só as lajes.
    const auto& slabs = s.doc().model().slabs();
    for (const auto& [id, slab] : slabs) EXPECT_TRUE(s.doc().slabShown(slab));
    shot(&s.w, "so-lajes");
    s.click(s.slabCentre(slabs.rbegin()->first));
    EXPECT_EQ(s.doc().selectedSlabs().size(), 1);
    s.find<QAction>("actionShowSlabs")->trigger();
    EXPECT_TRUE(s.doc().selectedSlabs().isEmpty()) << "o que saiu do desenho não fica selecionado";
    EXPECT_TRUE(s.doc().solved()) << "nada disso mexe no cálculo";
    EXPECT_FALSE(s.find<QCheckBox>("showSlabs")->isChecked());
    s.doc().showEverything();
    for (const char* name : {"showBeams", "showColumns", "showSlabs", "showFootings"})
        EXPECT_TRUE(s.find<QCheckBox>(name)->isChecked()) << name;
    EXPECT_EQ(shownBars(true), 12);

    // Na aba Grupos há um conjunto para cada tipo, e lajes entram em grupos.
    QApplication::processEvents();
    auto* panel = s.find<GroupPanel>("groupPanel");
    for (const auto& [key, name] : {std::pair{"k:vigas", "Vigas"}, {"k:pilares", "Pilares"}, {"k:lajes", "Lajes"}}) {
        ASSERT_NE(panel->itemOf(key), nullptr);
        EXPECT_EQ(panel->itemOf(key)->text(0), name);
    }
    panel->itemOf("k:lajes")->setSelected(true);
    s.find<QPushButton>("groupOnly")->click();
    EXPECT_EQ(shownBars(true) + shownBars(false), 0);
    EXPECT_TRUE(s.doc().slabShown(slabs.begin()->second));
    s.doc().showEverything();
    s.doc().selectSlabs({slabs.begin()->first});
    ASSERT_TRUE(s.doc().groupWith("Tipo", {}));
    EXPECT_EQ(s.doc().model().groupName(slabs.begin()->second.group), "Tipo");
    ASSERT_TRUE(s.doc().solved());
}

TEST(FootingsUi, DialogSizesEveryFootingAndTheRestOfTheProgramFollows) {
    Screen s;
    s.building();
    s.find<QAction>("actionFootings")->trigger();
    auto* dialog = s.find<QDialog>("footingDialog");
    ASSERT_TRUE(dialog);
    auto* concrete = dialog->findChild<QComboBox*>("footingMaterial");
    concrete->setCurrentIndex(concrete->findText("Concreto C25", Qt::MatchStartsWith));
    dialog->findChild<QLineEdit*>("footingSoil")->setText("250");
    dialog->findChild<QLineEdit*>("footingFriction")->setText("0");
    dialog->findChild<QPushButton*>("footingCreate")->click();  // calcula sozinho
    ASSERT_TRUE(s.doc().solved());
    ASSERT_EQ(s.doc().model().footings().size(), 6u);
    for (const auto& [id, d] : s.doc().footingDesigns()) {
        EXPECT_TRUE(d.ok()) << id << " " << (d.failures.empty() ? "" : d.failures.front());
        EXPECT_LE(d.peak, 250e3 * (1 + 1e-6));
        EXPECT_GT(d.steelMass, 0);
    }
    // Simetria: sapatas de canto iguais, as do meio maiores ou iguais.
    const auto& all = s.doc().model().footings();
    EXPECT_NEAR(all.at(1).a, all.at(5).a, 1e-9);
    EXPECT_GE(all.at(3).a, all.at(1).a);
    auto* table = dialog->findChild<QTableWidget*>("footingTable");
    EXPECT_EQ(table->rowCount(), 6);
    static_cast<FootingDialog*>(dialog)->select(3);
    shot(dialog, "sapatas-janela");
    const QString report = dialog->findChild<QTextEdit*>("footingReport")->toPlainText();
    for (const char* piece : {"Solo", "Diagonal comprimida", "τRd2", "Paralelas a X", "Área comprimida"})
        EXPECT_TRUE(report.contains(QString::fromUtf8(piece))) << piece;

    // Medidas digitadas: o programa verifica, não corrige.
    dialog->findChild<QLineEdit*>("footingA")->setText("80");
    dialog->findChild<QLineEdit*>("footingB")->setText("70");
    dialog->findChild<QPushButton*>("footingApply")->click();
    EXPECT_NEAR(all.at(3).a, 0.80, 1e-12);
    EXPECT_FALSE(s.doc().footingDesigns().at(3).ok());
    EXPECT_TRUE(s.doc().solved()) << "mudar a sapata não descarta o cálculo da estrutura";
    dialog->findChild<QPushButton*>("footingResize")->click();
    EXPECT_TRUE(s.doc().footingDesigns().at(3).ok());
    s.doc().undoStack()->undo();
    EXPECT_NEAR(all.at(3).a, 0.80, 1e-12) << "redimensionar é um passo só de desfazer";
    s.doc().undoStack()->redo();
    dialog->reject();
    QApplication::processEvents();

    // Desenho, seleção e painel.
    s.view().fit();
    s.view().repaint();
    shot(&s.w, "sapatas-3d");
    const auto base = s.doc().model().point3d(all.at(1).node);
    s.click(s.view().camera().toScreen({base.x + all.at(1).a * 0.42, base.y - all.at(1).b / 2, base.z - all.at(1).h * 0.8}));
    ASSERT_EQ(s.doc().selectedFootings(), QSet<int>{1});
    auto* soil = s.find<QLineEdit>("footingPanelSoil");
    EXPECT_EQ(soil->text(), "250");
    shot(&s.w, "sapata-selecionada");
    s.find<QCheckBox>("showFootings")->click();
    EXPECT_FALSE(s.doc().footingShown(all.at(1)));
    EXPECT_TRUE(s.doc().selectedFootings().isEmpty());
    s.doc().showEverything();

    // Quantitativo, memorial e planilha.
    const auto t = viga::concrete::takeoff(s.doc().model(), s.doc().designs(), s.doc().columnDesigns(),
                                           s.doc().slabDesigns(), s.doc().footingDesigns());
    double volume = 0, steel = 0;
    for (const auto& [id, f] : all) volume += f.a * f.b * f.h, steel += s.doc().footingDesigns().at(id).steelMass;
    EXPECT_NEAR(t.footingVolume, volume, 1e-9);
    EXPECT_NEAR(t.footingSteelMass, steel, 1e-6);
    const QString html = reportHtml(s.doc(), {}, 600);
    EXPECT_TRUE(html.contains("9. Fundações"));
    EXPECT_TRUE(html.contains("10. Quantitativo de materiais"));
    EXPECT_TRUE(resultsCsv(s.doc()).contains("SAPATAS"));
    if (const char* folder = std::getenv("VIGA_SHOTS"))
        EXPECT_TRUE(writeReport(s.doc(), QString("%1/memorial24.pdf").arg(folder)).isEmpty());

    // Sem o apoio, a sapata sai junto.
    ASSERT_TRUE(s.doc().setSupport({all.at(1).node}, {}));
    EXPECT_EQ(all.count(1), 0u);
}

TEST(FootingsUi, EveryCombinationReachesTheSoilAndTheConcrete) {
    Screen s;
    s.building();
    ASSERT_TRUE(s.doc().applyWind({}));
    ASSERT_EQ(s.doc().createFootings(s.data()), 6);
    const auto& d = s.doc().footingDesigns().at(1);
    EXPECT_TRUE(d.ok()) << (d.failures.empty() ? "" : d.failures.front());
    EXPECT_NE(d.soilCase.find("W"), std::string::npos) << d.soilCase << ": com vento, ele manda no canto";
    EXPECT_FALSE(d.steel[0].worst.empty());
    // A armadura do pilar, detalhado depois, passa a valer para a ancoragem.
    viga::concrete::BeamDetail post{0, {d.column}, {}};
    post.column = true;
    post.params.phiBottom = 0.020;
    ASSERT_TRUE(s.doc().setDetail(post));
    EXPECT_NEAR(s.doc().footingDesigns().at(1).starter, 0.020, 1e-9);
    // Estrutura mudou: as medidas ficam e a sapata espera o novo cálculo.
    const auto sizes = s.doc().model().footings();
    s.doc().selectElements(false);
    ASSERT_TRUE(s.doc().assignToSelection(std::nullopt, s.preset("20x60", false)));
    EXPECT_TRUE(s.doc().model().footings() == sizes);
    EXPECT_FALSE(s.doc().footingDesigns().at(1).errors.empty());
    ASSERT_TRUE(s.doc().analyze());
    EXPECT_TRUE(s.doc().footingDesigns().at(1).errors.empty());
}

TEST(FootingsUi, PlaneFrameGetsFootingsToo) {
    Screen s;
    const int column = s.preset("20x40", false), beam = s.preset("15x50", false);
    s.bar({0, 0, 0}, {0, 0, 3}, column);
    s.bar({5, 0, 0}, {5, 0, 3}, column);
    s.bar({0, 0, 3}, {5, 0, 3}, beam);
    ASSERT_TRUE(s.doc().setSupport({1, 3}, model::kFixed));
    model::Load load{0, model::LoadType::Distributed, -20e3};
    load.valueEnd = -20e3;
    ASSERT_TRUE(s.doc().addLoad(load, {0, 3}, {5, 3}));
    ASSERT_FALSE(s.doc().model().spatial());
    s.w.setSpatialView(false);
    ASSERT_EQ(s.doc().createFootings(s.data()), 2);
    ASSERT_TRUE(s.doc().results());
    const auto& d = s.doc().footingDesigns();
    EXPECT_TRUE(d.at(1).ok());
    // Pórtico simétrico: as duas são iguais, com excentricidades opostas.
    EXPECT_NEAR(d.at(1).peak, d.at(2).peak, 1);
    EXPECT_NEAR(d.at(1).ex, -d.at(2).ex, 1e-6);
    s.w.canvas()->fitToModel();
    shot(&s.w, "sapatas-2d");
    // Sem lugar para sapata, a recusa explica.
    QStringList said;
    QObject::connect(&s.doc(), &Document::message, [&](const QString& text) { said << text; });
    EXPECT_EQ(s.doc().createFootings(s.data()), 0);
    EXPECT_TRUE(said.join(' ').contains(QString::fromUtf8("Não há apoio livre")));
}
