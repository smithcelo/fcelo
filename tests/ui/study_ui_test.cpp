// Otimização de custo do prédio inteiro (0.35.0).
#include "core/materials/Presets.h"
#include "core/slabs/Ribs.h"
#include "core/slabs/SlabDesign.h"
#include "ui/CostStudy.h"
#include "ui/MainWindow.h"
#include "ui/StudyDialog.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTest>
#include <gtest/gtest.h>

#include <cmath>
#include <cstdlib>
#include <iostream>

using namespace viga::ui;
namespace model = viga::model;
namespace sizing = viga::sizing;

namespace {
void shot(QWidget* widget, const char* name) {
    QApplication::processEvents();
    if (const char* folder = std::getenv("VIGA_SHOTS")) widget->grab().save(QString("%1/%2.png").arg(folder, name));
}
int concrete(model::StructuralModel& m, const char* name) {
    const auto all = model::presetMaterials();
    for (std::size_t i = 0; i < all.size(); ++i)
        if (all[i].name.find(name) != std::string::npos) return Document::adoptMaterial(m, -static_cast<int>(i) - 1);
    return 0;
}

// Prédio de dois vãos por um, dois pisos, com lajes maciças de 12 cm: seções folgadas.
void building(Document& d, bool footings = false, double slabThickness = 0.12, int floors = 2, bool joist = false) {
    auto next = d.model();
    const int c25 = concrete(next, "C25");
    const int beam = sizing::sectionFor(next, {0.15, 0.60}), column = sizing::sectionFor(next, {0.30, 0.60});
    const auto node = [&](int i, int j, int k) {
        const model::Point3 p{5.0 * i, 4.0 * j, 3.0 * k};
        if (const auto found = next.nodeAtPoint(p)) return *found;
        int id = 0;
        EXPECT_FALSE(next.addNode3d(p, false, &id));
        return id;
    };
    const auto bar = [&](int a, int b, int section) {
        int id = 0;
        EXPECT_FALSE(next.addElement(a, b, &id));
        EXPECT_FALSE(next.assign({id}, c25, section));
    };
    for (int k = 0; k < floors; ++k)
        for (int j = 0; j < 2; ++j)
            for (int i = 0; i < 3; ++i) {
                const int low = node(i, j, k), high = node(i, j, k + 1);
                bar(low, high, column);
                if (k == 0) {
                    EXPECT_FALSE(next.setSupport(low, model::kFixed3d));
                }
            }
    for (int k = 1; k <= floors; ++k) {
        for (int j = 0; j < 2; ++j)
            for (int i = 0; i < 2; ++i) {
                const int a = node(i, j, k), b = node(i + 1, j, k);
                bar(a, b, beam);
            }
        for (int i = 0; i < 3; ++i) {
            const int a = node(i, 0, k), b = node(i, 1, k);
            bar(a, b, beam);
        }
    }
    d.confirm = [](const QString&) { return true; };
    d.restore(next);
    model::Slab slab;
    slab.material = c25, slab.thickness = slabThickness, slab.live = 2e3;
    if (joist) slab.kind = model::SlabKind::Joist, slab.ribs.spacing = 0.49, slab.ribs.width = 0.10;
    ASSERT_TRUE(d.createSlabs(slab));
    if (footings) {
        model::Footing f;
        f.material = c25, f.soil = 200e3;
        ASSERT_EQ(d.createFootings(f), 6);
    }
}
// Os mesmos apoios, sem travar os giros: o prédio balança mais.
std::map<int, model::Support> looseFeet(const model::StructuralModel& m) {
    std::map<int, model::Support> out;
    for (const auto& [node, support] : m.supports()) {
        out[node] = support;
        out[node].rx = out[node].rz = false;
    }
    return out;
}
StudySettings quick() {
    StudySettings s;
    s.refineSeconds = 0;
    s.maxBeam = 0.6;
    return s;
}

// Pórtico plano de um vão, engastado, com a carga na viga.
struct Portal {
    Document d;
    std::vector<viga::concrete::BeamDetail> details;
    Portal(double span, double height, double load) {
        auto m = d.model();
        const int c30 = concrete(m, "C30"), section = sizing::sectionFor(m, {0.2, 0.6});
        int foot[2], top[2], bar = 0;
        for (int i = 0; i < 2; ++i) {
            m.addNodeAt(i * span, 0, false, &foot[i]);
            m.addNodeAt(i * span, height, false, &top[i]);
            m.setSupport(foot[i], model::kFixed);
            m.addElement(foot[i], top[i], &bar);
            m.assign({bar}, c30, section);
        }
        m.addElement(top[0], top[1], &bar);
        m.assign({bar}, c30, section);
        d.restore(m);
        model::Load w;
        w.type = model::LoadType::Distributed;
        w.value = -load;
        EXPECT_TRUE(d.addLoadOnBars(w, {bar}));
    }
    // A conta à parte: todas as combinações de altura, cada uma recalculada, sem usar o estudo.
    double exhaustive(const StudyResult& r) {
        Document t;
        t.adopt(d.project());
        std::vector<viga::concrete::BeamDetail> own;
        for (const auto& [id, detail] : r.model.details()) own.push_back(detail);
        std::vector<double> beams, columns;
        for (int h = 25; h <= 80; h += 5) beams.push_back(h / 100.0);
        for (int h = 20; h <= 100; h += h < 60 ? 5 : 10) columns.push_back(h / 100.0);
        double best = 1e30;
        std::vector<std::size_t> at(own.size(), 0);
        for (;;) {
            double cost = 0;
            auto m = r.model;
            for (std::size_t i = 0; i < own.size(); ++i) {
                const double h = own[i].column ? columns[at[i]] : beams[at[i]];
                double length = 0;
                for (int bar : own[i].elements) length += m.length(bar);
                cost += length * (0.2 * h * 620 + 90 * (own[i].column ? 2 * (0.2 + h) : 0.2 + 2 * h));
                m.assign(own[i].elements, std::nullopt, sizing::sectionFor(m, {0.2, h}));
            }
            if (cost < best) {
                t.restore(m);
                bool ok = t.analyze();
                for (const auto& [id, x] : t.designs()) ok = ok && x.ok(), cost += 12 * (x.steelMass + x.stirrupMass);
                for (const auto& [id, x] : t.columnDesigns()) ok = ok && x.ok(), cost += 12 * (x.steelMass + x.stirrupMass);
                if (ok) best = std::min(best, cost);
            }
            std::size_t i = 0;
            for (; i < at.size(); ++i) {
                if (++at[i] < (own[i].column ? columns : beams).size()) break;
                at[i] = 0;
            }
            if (i == at.size()) return best;
        }
    }
};
}

TEST(CostStudy, FindsTheExhaustiveMinimumOnSmallFrames) {
    struct Case { double span, height, load; };
    double sum = 0;
    int count = 0;
    for (const Case& c : {Case{3.9, 3.5, 11e3}, Case{4.8, 2.8, 28e3}, Case{4.1, 2.9, 37e3}, Case{4.5, 4.4, 34e3}, Case{3.4, 3.9, 28e3}}) {
        Portal p(c.span, c.height, c.load);
        StudySettings s;
        s.keepColumnWidth = true, s.maxBeam = 0.8, s.refineSeconds = 60;
        const auto r = studyCost(p.d.project(), s);
        ASSERT_TRUE(r.error.empty()) << r.error;
        ASSERT_TRUE(r.after.ok());
        EXPECT_TRUE(r.local);
        const double gap = r.after.bill.total() / p.exhaustive(r) - 1;
        EXPECT_GT(gap, -1e-6) << c.span;  // nada é mais barato que o mínimo de todas
        EXPECT_LT(gap, 0.02) << c.span;
        sum += gap, ++count;
    }
    EXPECT_LT(sum / count, 0.005);
}

TEST(CostStudy, BuildingGetsCheaperAndStillPasses) {
    Document d;
    building(d, true);
    const auto before = d.model();
    const auto r = studyCost(d.project(), quick());
    ASSERT_TRUE(r.error.empty()) << r.error;
    EXPECT_TRUE(d.model() == before);  // o estudo não toca no projeto
    EXPECT_TRUE(r.original == before);
    ASSERT_TRUE(r.after.ok()) << r.after.failing.front().text;
    EXPECT_TRUE(r.improved());
    EXPECT_LT(r.after.bill.total(), 0.95 * r.before.bill.total());
    EXPECT_LT(r.after.bill.of(StudyBill::Columns), r.before.bill.of(StudyBill::Columns));
    // Conferência independente: abre a solução num projeto novo, recalcula e soma.
    Document other;
    other.adopt(d.project());
    other.restore(r.model);
    ASSERT_TRUE(other.analyze());
    double steel = 0;
    for (const auto& [id, x] : other.designs()) {
        EXPECT_TRUE(x.ok()) << id;
        steel += x.steelMass + x.stirrupMass;
    }
    for (const auto& [id, x] : other.columnDesigns()) {
        EXPECT_TRUE(x.ok()) << id;
        steel += x.steelMass + x.stirrupMass;
    }
    for (const auto& [id, x] : other.footingDesigns()) {
        EXPECT_TRUE(x.ok()) << id;
        steel += x.steelMass + x.starterMass;
    }
    for (const auto& x : other.slabDesigns()) {
        EXPECT_TRUE(x.ok()) << x.id;
        steel += x.steelMass;
    }
    EXPECT_NEAR(steel, r.after.bill.sum().steel, 0.01);
    const auto t = other.takeoff();
    EXPECT_NEAR(t.volume, r.after.bill.sum().concrete, 1e-6);
    // A soma das partes é o total.
    double parts = 0;
    for (int part = 0; part < StudyBill::kParts; ++part) parts += r.after.bill.of(part);
    EXPECT_NEAR(parts, r.after.bill.total(), 1e-6);
    // O melhor custo nunca sobe ao longo da busca.
    for (std::size_t i = 1; i < r.history.size(); ++i) EXPECT_LE(r.history[i], r.history[i - 1] + 1e-6);
    // Sem vento, o estudo avisa.
    EXPECT_TRUE(std::any_of(r.notes.begin(), r.notes.end(), [](const auto& n) { return n.find("sem vento") != std::string::npos; }));
}

// Pilares menores nos andares de cima: só ficam se o prédio inteiro, recalculado com as emendas e
// os arranques, sair mais barato e passar.
TEST(CostStudy, ThinnerColumnsUpstairsPayOff) {
    Document d;
    building(d, false, 0.12, 6);
    auto heavy = d.model();
    for (const auto& [id, slab] : d.model().slabs()) {
        auto own = slab;
        own.live = 6e3;
        heavy.putSlab(own);
    }
    d.restore(heavy);
    auto set = quick();
    set.slabs = set.beams = false;
    set.stepColumns = false;
    const auto same = studyCost(d.project(), set);
    ASSERT_TRUE(same.error.empty()) << same.error;
    for (const auto& c : same.changes) EXPECT_EQ(c.upper.b, 0);
    set.stepColumns = true;
    const auto r = studyCost(d.project(), set);
    ASSERT_TRUE(r.after.ok()) << r.after.failing.front().text;
    EXPECT_LT(r.after.bill.total(), same.after.bill.total());
    int stepped = 0;
    Document other;
    other.adopt(d.project());
    other.restore(r.model);
    ASSERT_TRUE(other.analyze());
    for (const auto& c : r.changes) {
        if (!(c.upper.b > 0)) continue;
        ++stepped;
        EXPECT_LE(c.upper.b, c.after.b + 1e-9);
        EXPECT_LE(c.upper.h, c.after.h + 1e-9);
        EXPECT_LT(c.upper.b * c.upper.h, c.after.b * c.after.h);
        EXPECT_NEAR(c.above / 3.0, std::round(c.above / 3.0), 1e-9);  // muda num piso
    }
    EXPECT_GT(stepped, 0);
    double steel = 0;
    for (const auto& [id, x] : other.columnDesigns()) {
        EXPECT_TRUE(x.ok()) << id;
        steel += x.steelMass + x.stirrupMass;
    }
    EXPECT_NEAR(steel, r.after.bill.use[StudyBill::Columns].steel, 0.01);
    std::cout << "[ estudo ] uma seção R$ " << same.after.bill.total() << ", afinando R$ " << r.after.bill.total() << ", " << stepped
              << " pilares, " << same.seconds << " s e " << r.seconds << " s\n";
}

// Altura das treliçadas: só alturas de catálogo, e a escolhida custa o mesmo ou menos que todas as outras.
TEST(CostStudy, TrussedSlabHeightIsTheCheapestOfTheCatalogue) {
    Document d;
    building(d, false, 0.24, 2, true);
    auto set = quick();
    set.beams = set.columns = false;
    const auto r = studyCost(d.project(), set);
    ASSERT_TRUE(r.error.empty()) << r.error;
    ASSERT_EQ(r.slabs.size(), 1u);
    EXPECT_TRUE(r.slabs[0].joist);
    ASSERT_TRUE(r.after.ok()) << r.after.failing.front().text;
    EXPECT_LT(r.slabs[0].after, 0.24);
    double best = 1e30, chosen = 0;
    for (double h : {0.12, 0.16, 0.20, 0.24, 0.29, 0.34}) {
        Document other;
        building(other, false, h, 2, true);
        ASSERT_TRUE(other.analyze());
        double steel = 0;
        bool ok = true;
        for (const auto& x : other.slabDesigns()) ok = ok && x.ok(), steel += x.steelMass + x.ribs.trussMass;
        for (const auto& [id, x] : other.designs()) ok = ok && x.ok(), steel += x.steelMass + x.stirrupMass;
        for (const auto& [id, x] : other.columnDesigns()) ok = ok && x.ok(), steel += x.steelMass + x.stirrupMass;
        double filler = 0, area = 0;
        for (const auto& [id, slab] : other.model().slabs()) {
            const auto shape = viga::slabs::region(other.model(), slab);
            const auto v = viga::slabs::slabVolumes(slab, *shape);
            filler += v.filler, area += v.concrete;
        }
        double fixed = 0;  // vigas e pilares não mudam de concreto nem de fôrma
        const double cost = fixed + area * 600 + steel * 12 + filler * set.filler;
        if (ok) best = std::min(best, cost);
        if (std::abs(h - r.slabs[0].after) < 1e-6) {
            chosen = cost;
            EXPECT_TRUE(ok);
        }
    }
    EXPECT_LT(chosen, best * 1.005);
}

TEST(CostStudy, RespectsTheLimitsGiven) {
    Document d;
    building(d);
    auto s = quick();
    s.maxBeam = 0.45, s.minSlab = 0.11, s.beamTypes = 1, s.columnTypes = 2;
    const auto r = studyCost(d.project(), s);
    ASSERT_TRUE(r.after.ok());
    std::set<std::pair<int, int>> beams, columns;
    for (const auto& c : r.changes) {
        (c.column ? columns : beams).insert({static_cast<int>(std::lround(c.after.b * 100)), static_cast<int>(std::lround(c.after.h * 100))});
        if (!c.column) {
            EXPECT_NEAR(c.after.b, 0.15, 1e-9);
            EXPECT_LE(c.after.h, 0.45 + 1e-9);
        }
    }
    EXPECT_EQ(beams.size(), 1u);
    EXPECT_LE(columns.size(), 2u);
    for (const auto& slab : r.slabs) EXPECT_GE(slab.after, 0.11 - 1e-9);
    // Só vigas: pilares e lajes não mudam.
    s = quick();
    s.columns = s.slabs = false;
    const auto only = studyCost(d.project(), s);
    for (const auto& c : only.changes)
        if (c.column) {
            EXPECT_EQ(c.before, c.after);
        }
    for (const auto& [id, slab] : only.model.slabs()) EXPECT_DOUBLE_EQ(slab.thickness, 0.12);
}

TEST(CostStudy, KeepsTheBuildingStable) {
    // Com o vento, γz passa a contar: sem P-Delta não pode passar de 1,10, nem o deslocamento do limite.
    Document d;
    building(d);
    auto wind = d.windSettings();
    wind.v0 = 45;
    ASSERT_TRUE(d.applyWind(wind));
    const auto r = studyCost(d.project(), quick());
    ASSERT_TRUE(r.after.ok());
    EXPECT_GT(r.after.gammaZ, 1.0);
    EXPECT_LE(r.after.gammaZ, 1.1 + 1e-9);
    EXPECT_GT(r.after.drift, 0);
    EXPECT_LE(r.after.drift, 1);
    EXPECT_FALSE(std::any_of(r.notes.begin(), r.notes.end(), [](const auto& n) { return n.find("sem vento") != std::string::npos; }));
}

TEST(CostStudy, DoesNotWorsenWhatAlreadyExceeds) {
    // Pés sem engaste e pisos pesados: γz já passa de 1,10 hoje. O estudo não pode aumentá-lo.
    Document d;
    building(d);
    auto m = d.model();
    std::vector<int> columns;
    for (const auto& [id, e] : m.elements())
        if (m.vertical(id)) columns.push_back(id);
    ASSERT_FALSE(m.assign(columns, std::nullopt, sizing::sectionFor(m, {0.25, 0.35})));
    for (const auto& [node, support] : looseFeet(m)) ASSERT_FALSE(m.setSupport(node, support));
    for (const auto& [id, slab] : m.slabs()) {
        auto heavy = slab;
        heavy.finishes = 10e3;
        ASSERT_FALSE(m.putSlab(heavy));
    }
    d.restore(m);
    ASSERT_TRUE(d.applyWind(d.windSettings()));
    auto s = quick();
    s.columns = false;  // só vigas: sem aumentar pilares, γz não volta ao limite
    const auto r = studyCost(d.project(), s);
    ASSERT_GT(r.before.gammaZ, 1.1);
    EXPECT_LE(r.after.gammaZ, r.before.gammaZ + 1e-6);
}

TEST(CostStudy, ConcreteClassFollowsItsPrice) {
    Document d;
    building(d);
    auto s = quick();
    s.classes = {25, 30, 40};  // 25 já é o do projeto
    s.classStep = 3000;
    const auto dear = studyCost(d.project(), s);
    EXPECT_EQ(dear.classBefore, 25);
    EXPECT_EQ(dear.classAfter, 25);
    ASSERT_EQ(dear.classes.size(), 3u);
    s.classStep = 0;  // concreto melhor pelo mesmo preço
    const auto free = studyCost(d.project(), s);
    EXPECT_GT(free.classAfter, 25);
    EXPECT_LT(free.after.bill.total(), dear.after.bill.total());
    for (const auto& [id, detail] : free.model.details()) EXPECT_NEAR(detail.params.fck, free.classAfter * 1e6, 1);
    for (const auto& [id, e] : free.model.elements())
        EXPECT_NEAR(free.model.materials().at(e.material).strengthCompression, free.classAfter * 1e6, 1);
    ASSERT_TRUE(free.after.ok());
}

TEST(CostStudy, FixesWhatFailsBeforeSaving) {
    // Vigas de 15 x 25 e pilares de 15 x 30 não atendem: atender vem antes do custo.
    Document d;
    building(d);
    auto m = d.model();
    std::vector<int> beams;
    for (const auto& [id, e] : m.elements())
        if (m.level(id)) beams.push_back(id);
    ASSERT_FALSE(m.assign(beams, std::nullopt, sizing::sectionFor(m, {0.15, 0.25})));
    d.restore(m);
    const auto r = studyCost(d.project(), quick());
    EXPECT_FALSE(r.before.ok());
    EXPECT_TRUE(r.after.ok());
    EXPECT_TRUE(r.improved());
}

TEST(CostStudy, StopsWithTheBestSoFar) {
    Document d;
    building(d);
    int calls = 0;
    const auto r = studyCost(d.project(), quick(), [&](const std::string& stage, const StudyPoint*) {
        return stage.empty() || ++calls < 5;
    });
    EXPECT_TRUE(r.stopped);
    EXPECT_TRUE(r.error.empty());
    EXPECT_LE(r.after.bill.total(), r.before.bill.total() + 1e-6);
    EXPECT_TRUE(r.after.ok());
    // Sem nada de concreto não há o que estudar.
    Document empty;
    EXPECT_FALSE(studyCost(empty.project(), quick()).error.empty());
}

TEST(CostStudy, DialogRunsAppliesAndUndoes) {
    MainWindow w{"inexistente"};
    w.confirmDiscard = [] { return true; };
    w.resize(1600, 900);
    w.show();
    building(*w.document(), true);
    const auto before = w.document()->model();
    auto* open = w.findChild<QAction*>("actionStudy");
    ASSERT_NE(open, nullptr);
    open->trigger();
    QApplication::processEvents();
    auto* dialog = w.findChild<StudyDialog*>();
    ASSERT_NE(dialog, nullptr);
    EXPECT_EQ(dialog->findChild<QLineEdit*>("studyMaxBeam")->text(), "60");
    EXPECT_FALSE(dialog->findChild<QPushButton*>("studyApply")->isEnabled());
    // Valor inválido: explica e não roda.
    dialog->findChild<QLineEdit*>("studySteel")->setText("abc");
    dialog->findChild<QPushButton*>("studyRun")->click();
    EXPECT_FALSE(dialog->running());
    EXPECT_TRUE(dialog->findChild<QLabel*>("studyStatus")->text().contains("abc"));
    dialog->findChild<QLineEdit*>("studySteel")->setText("12");
    dialog->findChild<QLineEdit*>("studyMinutes")->setText("0,05");
    dialog->findChild<QCheckBox*>("studyC30")->setChecked(true);
    dialog->findChild<QPushButton*>("studyRun")->click();
    EXPECT_TRUE(dialog->running());
    ASSERT_TRUE(QTest::qWaitFor([&] { return !dialog->running(); }, 240000));
    ASSERT_NE(dialog->result(), nullptr);
    ASSERT_TRUE(dialog->result()->improved());
    EXPECT_TRUE(w.document()->model() == before);
    EXPECT_TRUE(dialog->findChild<QLabel*>("studyHeadline")->text().contains("R$"));
    auto* tabs = dialog->findChild<QTabWidget*>("studyTabs");
    for (int i = 0; i < tabs->count(); ++i) {
        tabs->setCurrentIndex(i);
        shot(dialog, qPrintable(QString("estudo_%1").arg(i)));
    }
    EXPECT_EQ(dialog->findChild<QTableWidget*>("studyPieces")->rowCount(), static_cast<int>(dialog->result()->changes.size()));
    QTemporaryDir folder;
    const QString file = folder.filePath("estudo.pdf");
    EXPECT_TRUE(dialog->savePdf(file));
    EXPECT_GT(QFileInfo(file).size(), 10000);
    // Aplicar é um passo só de desfazer.
    const int steps = w.document()->undoStack()->index();
    const auto solution = dialog->result()->model;
    dialog->findChild<QPushButton*>("studyApply")->click();
    EXPECT_TRUE(w.document()->model() == solution);
    EXPECT_TRUE(w.document()->solved());
    EXPECT_EQ(w.document()->undoStack()->index(), steps + 1);
    w.document()->undoStack()->undo();
    EXPECT_TRUE(w.document()->model() == before);
    // Projeto diferente do estudado: recusa.
    auto other = before;
    other.addNode3d({30, 30, 0}, false);
    w.document()->restore(other);
    EXPECT_FALSE(w.document()->applyStudy(before, solution));
    EXPECT_TRUE(w.document()->model() == other);
    dialog->close();
}
