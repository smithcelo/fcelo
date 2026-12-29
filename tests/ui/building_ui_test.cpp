// Janelas dos pilares e do pavimento-tipo, e a armadura igual nos pisos que se repetem.
#include "helpers/Building.h"
#include "persistence/ProjectSerializer.h"
#include "ui/ColumnLinesDialog.h"
#include "ui/CostStudy.h"
#include "ui/FloorTypeDialog.h"
#include "ui/MainWindow.h"

#include <QCheckBox>
#include <QComboBox>
#include <QElapsedTimer>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QTableWidget>
#include <QTest>
#include <QToolButton>
#include <gtest/gtest.h>

#include <cmath>

using namespace viga::ui;
namespace model = viga::model;
namespace building = viga::building;
using viga::tests::Building;

namespace {
struct Screen {
    MainWindow w{"inexistente"};
    Building b;
    QStringList told, asked;
    explicit Screen(const std::function<void(Building&)>& shape = {}) {
        w.confirmDiscard = [] { return true; };
        doc().confirm = [this](const QString& text) { asked << text; return true; };
        QObject::connect(&doc(), &Document::message, &w, [this](const QString& t) { told << t; });
        w.resize(1366, 768);
        w.show();
        EXPECT_TRUE(QTest::qWaitForWindowExposed(&w));
        if (shape) shape(b);
        auto p = doc().project();
        p.model = b.build();
        doc().adopt(p);
    }
    Document& doc() { return *w.document(); }
    const model::StructuralModel& m() { return w.document()->model(); }
    std::string section(int i, int j, int k) { return m().sections().at(m().elements().at(b.column.at({i, j, k})).section).name; }
    int row(QTableWidget* t, const QString& text) {
        for (int r = 0; r < t->rowCount(); ++r)
            if (t->item(r, 0)->text() == text) return r;
        ADD_FAILURE() << "sem a linha " << text.toStdString();
        return 0;
    }
    void choose(ColumnLinesDialog* d, std::vector<std::pair<int, int>> columns) {
        auto* list = d->findChild<QListWidget*>("lineList");
        list->clearSelection();
        for (const auto& [i, j] : columns)
            for (int r = 0; r < list->count(); ++r)
                if (list->item(r)->data(Qt::UserRole).toInt() == b.column.at({i, j, 1})) list->item(r)->setSelected(true);
    }
    void pick(ColumnLinesDialog* d, const QString& stretch, const QString& name) {
        auto* t = d->findChild<QTableWidget*>("lineTable");
        auto* box = qobject_cast<QComboBox*>(t->cellWidget(row(t, stretch), 1));
        const int index = name.isEmpty() ? 0 : box->findText(name);
        ASSERT_GE(index, 0) << name.toStdString();
        box->setCurrentIndex(index);
        emit box->activated(index);
        QTest::qWait(20);
    }
};
void shot(QWidget* widget, const char* name) {
    if (const char* folder = std::getenv("VIGA_SHOTS")) widget->grab().save(QString("%1/%2.png").arg(folder, name));
}
}

TEST(ColumnLinesUi, SectionsGoUpFromWhereTheyAreSetInSeveralColumnsAtOnce) {
    Screen s([](Building& b) { b.floors = 6, b.columnB = 0.4, b.columnH = 0.6, b.x = {0, 5, 10}, b.y = {0, 4};
                 for (auto [w, h] : {std::pair{0.3, 0.6}, {0.3, 0.4}, {0.4, 0.5}, {0.5, 0.7}}) b.section(w, h); });
    auto* d = s.w.showColumnLines();
    EXPECT_EQ(d->findChild<QListWidget*>("lineList")->count(), 6);
    s.choose(d, {{0, 0}, {1, 0}});
    EXPECT_EQ(d->chosen().size(), 2);
    EXPECT_EQ(s.doc().selectedElements().size(), 12) << "os pilares escolhidos aparecem no desenho";
    const int steps = s.doc().undoStack()->count();
    s.pick(d, "6,00 a 9,00", "30x60");
    if (s.section(0, 0, 3) != "30x60") GTEST_FAIL() << s.told.join(" | ").toStdString();
    for (int i : {0, 1})
        for (int k = 1; k <= 6; ++k) EXPECT_EQ(s.section(i, 0, k), k < 3 ? "40x60" : "30x60") << i << k;
    EXPECT_EQ(s.section(2, 0, 6), "40x60") << "os outros não mudam";
    EXPECT_EQ(s.doc().undoStack()->count(), steps + 1);
    s.pick(d, "12,00 a 15,00", "30x40");
    EXPECT_EQ(s.section(0, 0, 4), "30x60");
    EXPECT_EQ(s.section(0, 0, 6), "30x40");
    // O 3º muda e arrasta até o que tem seção própria.
    s.pick(d, "6,00 a 9,00", "40x50");
    EXPECT_EQ(s.section(0, 0, 4), "40x50");
    EXPECT_EQ(s.section(0, 0, 5), "30x40");
    // Só este trecho.
    d->findChild<QCheckBox*>("lineCarry")->setChecked(false);
    s.pick(d, "6,00 a 9,00", "40x60");
    EXPECT_EQ(s.section(0, 0, 3), "40x60");
    EXPECT_EQ(s.section(0, 0, 4), "40x50");
    // De volta a seguir o de baixo.
    d->findChild<QCheckBox*>("lineCarry")->setChecked(true);
    s.pick(d, "9,00 a 12,00", "");
    EXPECT_EQ(s.section(0, 0, 4), "40x60");
    // Maior que o de baixo: avisa.
    s.pick(d, "12,00 a 15,00", "50x70");
    auto* t = d->findChild<QTableWidget*>("lineTable");
    EXPECT_TRUE(t->item(s.row(t, "12,00 a 15,00"), 2)->text().contains("maior que o de baixo"));
    // No painel comum também: o vínculo vale para qualquer troca de seção.
    s.doc().select({}, {s.b.column.at({0, 0, 1})});
    int other = 0;
    for (const auto& [id, item] : s.m().sections())
        if (item.name == "30x60") other = id;
    ASSERT_TRUE(s.doc().assignToSelection(std::nullopt, other));
    EXPECT_EQ(s.section(0, 0, 1), "30x60");
    s.doc().undoStack()->undo();
    EXPECT_EQ(s.section(0, 0, 1), "40x60");
}

TEST(ColumnLinesUi, SuggestionAlignsEachColumnByItsPlace) {
    Screen s([](Building& b) { b.columnB = 0.3, b.columnH = 0.6, b.section(0.2, 0.6), b.section(0.2, 0.4); });
    auto* d = s.w.showColumnLines();
    auto* place = d->findChild<QComboBox*>("linePlace");
    const auto filter = [&](building::Place p) {
        place->setCurrentIndex(place->findData(static_cast<int>(p)));
        emit place->activated(place->currentIndex());
    };
    filter(building::Place::Corner);
    EXPECT_EQ(d->chosen().size(), 4);
    filter(building::Place::Edge);
    EXPECT_EQ(d->chosen().size(), 6);
    place->setCurrentIndex(0);
    emit place->activated(0);
    d->findChild<QListWidget*>("lineList")->selectAll();
    s.pick(d, "3,00 a 6,00", "20x60");
    s.pick(d, "6,00 a 9,00", "20x40");
    EXPECT_TRUE(d->findChild<QLabel*>("lineAdvice")->text().contains("posições diferentes"));
    d->findChild<QPushButton*>("lineUse")->click();
    const auto aligned = [&](int i, int j) {
        const auto* line = s.doc().columnLine(s.b.column.at({i, j, 2}));
        return building::planFromFaces(s.m(), *line, building::alignment(s.m(), *line));
    };
    EXPECT_EQ(aligned(0, 0), (std::array{-1, -1}));
    EXPECT_EQ(aligned(3, 2), (std::array{1, 1}));
    EXPECT_EQ(aligned(1, 0), (std::array{0, -1}));
    EXPECT_EQ(aligned(3, 1), (std::array{1, 0}));
    EXPECT_EQ(aligned(1, 1), (std::array{0, 0}));
    ASSERT_EQ(s.w.view3d()->canvas()->faceMarks().size(), 12u);
    s.w.view3d()->canvas()->setShow(Canvas3D::Show::Plan, 3);
    s.w.view3d()->canvas()->fit();
    // O usuário corrige um deles pela grade: o botão do meio é o centro.
    s.choose(d, {{1, 0}});
    EXPECT_TRUE(d->findChild<QToolButton*>("lineAlign7")->isChecked());
    EXPECT_TRUE(d->findChild<QLabel*>("lineAdvice")->text().contains("fachada"));
    d->findChild<QToolButton*>("lineAlign4")->click();
    EXPECT_EQ(aligned(1, 0), (std::array{0, 0}));
    s.doc().undoStack()->undo();
    EXPECT_EQ(aligned(1, 0), (std::array{0, -1}));
    // Calculado, a tabela diz o desvio e o momento; e o peso no pé não muda com o alinhamento.
    ASSERT_TRUE(s.doc().analyze());
    auto* t = d->findChild<QTableWidget*>("lineTable");
    // 20 sobre 30 com a face de fora no mesmo plano: 5 cm. M = N·e com o N de cálculo do pilar.
    const QString note = t->item(s.row(t, "3,00 a 6,00"), 2)->text();
    EXPECT_TRUE(note.contains("o eixo anda 5 cm")) << note.toStdString();
    const int bar = s.b.column.at({1, 0, 2});
    const double n = s.doc().columnDesigns().at(s.m().detailOf(bar)).lanceOf(bar)->nMax;
    EXPECT_GT(n, 0);
    EXPECT_TRUE(note.contains(QString::number(n * 0.05 / 1000, 'f', 1).replace('.', ','))) << note.toStdString();
    QTest::qWait(20);
    shot(&s.w, "pilares-desenho");
    shot(d, "pilares-janela");
    d->close();
    EXPECT_TRUE(s.w.view3d()->canvas()->faceMarks().empty());
}

TEST(FloorTypeUi, RepeatsTheModelFloorAndKeepsTheReinforcementEqual) {
    Screen s([](Building& b) { b.floors = 4, b.x = {0, 5, 10}, b.y = {0, 4}; });
    // Vento só com carga nos nós de cima: as vigas dos pisos de baixo sofrem mais.
    auto p = s.doc().project();
    for (int k = 1; k <= 4; ++k) {
        model::Load wind{0, model::LoadType::PointForce, 60e3};
        wind.direction = model::LoadDirection::X, wind.action = model::Action::WindXPlus;
        ASSERT_FALSE(p.model.addLoadOnNode(wind, s.b.node.at({0, 0, k})));
    }
    // O piso 6 tem uma viga diferente: o programa pergunta antes de trocar.
    ASSERT_FALSE(p.model.assign({s.b.alongX.at({0, 0, 2})}, std::nullopt, s.b.section(0.2, 0.4)));
    s.doc().adopt(p);
    auto* d = s.w.showFloorTypes();
    auto* source = d->findChild<QComboBox*>("floorSource");
    source->setCurrentIndex(source->findText("Piso 9,00"));
    emit source->activated(source->currentIndex());
    auto* t = d->findChild<QTableWidget*>("floorTable");
    ASSERT_EQ(t->rowCount(), 4);
    EXPECT_TRUE(t->item(s.row(t, "6,00"), 3)->text().contains("mudam 1 viga"));
    EXPECT_EQ(t->item(s.row(t, "3,00"), 3)->text(), QString::fromUtf8("já é igual"));
    for (const char* z : {"3,00", "6,00"}) t->item(s.row(t, z), 0)->setCheckState(Qt::Checked);
    d->findChild<QPushButton*>("floorMake")->click();
    ASSERT_EQ(s.asked.size(), 1);
    EXPECT_TRUE(s.asked[0].contains("Piso 6,00")) << s.asked[0].toStdString();
    ASSERT_EQ(s.m().floorTypes().size(), 1u);
    EXPECT_EQ(s.m().elements().at(s.b.alongX.at({0, 0, 2})).section, s.m().elements().at(s.b.alongX.at({0, 0, 3})).section);

    // A mesma armadura nos três, e nenhuma menor que a que cada piso pediria sozinho.
    ASSERT_TRUE(s.doc().detailAll());
    const auto designOf = [&](int i, int j, int k) -> const viga::concrete::Design& { return s.doc().designs().at(s.m().detailOf(s.b.alongX.at({i, j, k}))); };
    const auto bars = [](const viga::concrete::Design& x) {
        std::vector<std::array<double, 4>> out;
        for (const auto& bar : x.bars) out.push_back({bar.x0, bar.x1, bar.diameter, bar.layer + (bar.face == viga::concrete::Face::Top ? 10.0 : 0.0)});
        for (const auto& zone : x.zones) out.push_back({zone.x0, zone.x1, zone.spacing, -1});
        std::sort(out.begin(), out.end());
        return out;
    };
    std::map<int, viga::concrete::Design> together;
    for (int k : {1, 2, 3}) together[k] = designOf(0, 0, k);
    for (int k : {2, 3}) EXPECT_EQ(bars(together[k]), bars(together[1])) << k;
    EXPECT_NE(bars(designOf(0, 0, 4)), bars(together[1])) << "a cobertura não é do tipo";
    // Separada por piso: o pior continua igual, e os outros pedem menos.
    auto* steel = d->findChild<QCheckBox*>("floorSteel");
    ASSERT_TRUE(steel->isChecked());
    steel->click();
    ASSERT_TRUE(s.doc().solved());
    double most = 0, least = 1e9;
    for (int k : {1, 2, 3}) {
        const auto& own = designOf(0, 0, k);
        ASSERT_EQ(own.stations.size(), together[k].stations.size());
        for (std::size_t i = 0; i < own.stations.size(); ++i) {
            const auto &all = together[k].stations[i], &one = own.stations[i];
            EXPECT_GE(all.mdMax, one.mdMax - 1e-6);
            EXPECT_LE(all.mdMin, one.mdMin + 1e-6);
            EXPECT_GE(all.vdMax, one.vdMax - 1e-6);
            EXPECT_LE(all.vdMin, one.vdMin + 1e-6);
        }
        most = std::max(most, own.steelMass + own.stirrupMass), least = std::min(least, own.steelMass + own.stirrupMass);
    }
    EXPECT_LT(least, most) << "o exemplo precisa ter pisos com esforços diferentes";
    steel->click();
    for (int k : {1, 2, 3}) EXPECT_EQ(bars(designOf(0, 0, k)), bars(together[1]));
    shot(d, "pavimento-tipo");

    // Uma viga trocada no painel comum muda nos três; solto, o piso fica como está.
    s.doc().select({}, {s.b.alongX.at({1, 0, 1})});
    int s60 = 0;
    for (const auto& [id, item] : s.m().sections())
        if (item.name == "20x40") s60 = id;
    ASSERT_TRUE(s.doc().assignToSelection(std::nullopt, s60));
    for (int k : {1, 2, 3}) EXPECT_EQ(s.m().elements().at(s.b.alongX.at({1, 0, k})).section, s60);
    EXPECT_NE(s.m().elements().at(s.b.alongX.at({1, 0, 4})).section, s60);
    ASSERT_TRUE(s.doc().detachFloor(9));
    s.doc().select({}, {s.b.alongX.at({0, 1, 2})});
    ASSERT_TRUE(s.doc().assignToSelection(std::nullopt, s60));
    EXPECT_EQ(s.m().elements().at(s.b.alongX.at({0, 1, 1})).section, s60);
    EXPECT_NE(s.m().elements().at(s.b.alongX.at({0, 1, 3})).section, s60);
    s.doc().undoStack()->undo();
    EXPECT_NE(s.m().elements().at(s.b.alongX.at({0, 1, 1})).section, s60) << "um passo só de desfazer";
}

TEST(FloorTypeUi, TheCostStudyKeepsTheRepeatedFloorsEqual) {
    Screen s([](Building& b) { b.floors = 3, b.x = {0, 6}, b.y = {0, 5}, b.beamH = 0.7; });
    auto p = s.doc().project();
    for (int k = 1; k <= 3; ++k) {
        model::Load wind{0, model::LoadType::PointForce, 25e3};
        wind.direction = model::LoadDirection::X, wind.action = model::Action::WindXPlus;
        ASSERT_FALSE(p.model.addLoadOnNode(wind, s.b.node.at({0, 0, k})));
    }
    s.doc().adopt(p);
    ASSERT_TRUE(s.doc().detailAll());
    ASSERT_GT(s.doc().makeFloorType(3, {6}), 0);
    StudySettings settings;
    settings.refineSeconds = 1;
    const auto r = studyCost(s.doc().project(), settings);
    ASSERT_TRUE(r.error.empty()) << r.error;
    EXPECT_LT(r.after.bill.total(), r.before.bill.total());
    EXPECT_FALSE(building::difference(r.model, 3, 6).any());
    // Aplicada, a solução é a mesma: nada é repetido por cima dela.
    ASSERT_TRUE(s.doc().applyStudy(r.original, r.model));
    EXPECT_EQ(s.m(), r.model);
}

TEST(FloorTypeUi, ATallBuildingIsStillDesignedQuickly) {
    // Dez pavimentos, sete iguais: cada viga recebe os esforços dos sete.
    Building b;
    b.floors = 10;
    Document d;
    d.confirm = [](const QString&) { return true; };
    auto p = d.project();
    p.model = b.build();
    d.adopt(p);
    ASSERT_TRUE(d.detailAll());
    QElapsedTimer t;
    t.start();
    ASSERT_TRUE(d.analyze());
    const auto apart = t.restart();
    ASSERT_GT(d.makeFloorType(6, {9, 12, 15, 18, 21, 24}), 0);
    t.restart();
    ASSERT_TRUE(d.analyze());
    const auto together = t.elapsed();
    std::printf("dez pavimentos: %lld ms separados, %lld ms com pavimento-tipo\n", static_cast<long long>(apart), static_cast<long long>(together));
    EXPECT_LT(together, 10 * apart + 5000);
    int same = 0;
    for (const auto& [id, design] : d.designs())
        for (const auto& twin : building::twins(d.model(), d.model().details().at(id).elements)) {
            const auto& other = d.designs().at(d.model().detailOf(twin.bars.front()));
            EXPECT_NEAR(other.steelMass, design.steelMass, 1e-6 * design.steelMass) << d.model().elementNames(design.elements);
            ++same;
        }
    EXPECT_GT(same, 0);
}
