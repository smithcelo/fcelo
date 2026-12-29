// Vista 3D com a seção real por tipo de peça, e a lista do que falta para aprovar.
#include "core/materials/Presets.h"
#include "persistence/ProjectSerializer.h"
#include "ui/DetailDialog.h"
#include "ui/MainWindow.h"
#include "ui/Pending.h"
#include "ui/Report.h"
#include "ui/SlabDialog.h"
#include "ui/View3D.h"

#include <QAction>
#include <QCheckBox>
#include <QLabel>
#include <QPushButton>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTreeWidget>
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>

using namespace viga::ui;
namespace model = viga::model;
namespace view = viga::view;

namespace {
void shot(QWidget* widget, const char* name) {
    if (const char* folder = std::getenv("VIGA_SHOTS")) widget->grab().save(QString("%1/%2.png").arg(folder, name));
}
// Um pavimento 6 × 5 m: pilares 1 a 4 (30x30), vigas 5 a 8 (20x50) e uma laje.
model::StructuralModel storey(double thickness = 0.12, double load = 10e3) {
    model::StructuralModel m;
    int c25 = 0, beam = 0, column = 0, slab = 0;
    for (const auto& item : model::presetMaterials())
        if (item.name.find("C25") != std::string::npos) EXPECT_FALSE(m.putMaterial(item, &c25));
    EXPECT_FALSE(m.putSection({0, "V", 0, 0, "cm2", "cm4", "rectangle", {0.2, 0.5}, "cm"}, &beam));
    EXPECT_FALSE(m.putSection({0, "P", 0, 0, "cm2", "cm4", "rectangle", {0.3, 0.3}, "cm"}, &column));
    const double x[] = {0, 6, 6, 0}, y[] = {0, 0, 5, 5};
    for (int k = 0; k < 4; ++k) EXPECT_FALSE(m.addNode3d({x[k], y[k], 0}, false));
    for (int k = 0; k < 4; ++k) EXPECT_FALSE(m.addNode3d({x[k], y[k], 3}, false));
    const auto bar = [&](int a, int b, int section) {
        int id = 0;
        EXPECT_FALSE(m.addElement(a, b, &id));
        EXPECT_FALSE(m.assign({id}, c25, section));
        return id;
    };
    for (int k = 1; k <= 4; ++k) {
        bar(k, k + 4, column);
        EXPECT_FALSE(m.setSupport(k, model::kFixed3d));
    }
    for (int k = 0; k < 4; ++k) {
        const int id = bar(5 + k, 5 + (k + 1) % 4, beam);
        model::Load q{k + 1, model::LoadType::Distributed, -load};
        q.segments = {{id, 0, m.length(id)}};
        EXPECT_TRUE(m.insertLoad(q));
    }
    model::Slab panel;
    panel.corners = {5, 6, 7, 8}, panel.material = c25, panel.thickness = thickness;
    EXPECT_FALSE(m.putSlab(panel, &slab));
    return m;
}
struct Screen {
    MainWindow w{"inexistente"};
    explicit Screen(const model::StructuralModel& m) {
        w.confirmDiscard = [] { return true; };
        doc().confirm = [](const QString&) { return true; };
        w.resize(1500, 950);
        w.show();
        QTemporaryDir folder;
        viga::persistence::Project project;
        project.model = m;
        project.analysis.combinations.enabled = true;
        const std::string file = folder.filePath("piso.viga").toStdString();
        viga::persistence::save(file, project);
        EXPECT_TRUE(w.openProject(QString::fromStdString(file)));
        QApplication::processEvents();
    }
    ~Screen() { w.close(); }
    Document& doc() { return *w.document(); }
    Canvas3D& canvas() { return *w.view3d()->canvas(); }
    void action(const char* name) {
        auto* a = w.findChild<QAction*>(name);
        ASSERT_NE(a, nullptr) << name;
        a->trigger();
        QApplication::processEvents();
    }
    void check(const char* name) {
        auto* box = w.findChild<QCheckBox*>(name);
        ASSERT_NE(box, nullptr) << name;
        box->click();
        QApplication::processEvents();
    }
    // Peça visível num ponto do espaço.
    std::optional<view::SolidKind> at(model::Point3 p) {
        canvas().grab();
        const auto* item = canvas().solidImage().empty() ? nullptr : canvas().solidImage().at(canvas().screenOf(p));
        return item ? std::optional(item->kind) : std::nullopt;
    }
    QTreeWidget* list() { return w.findChild<QTreeWidget*>("pendingList"); }
    PendingPanel* pending() { return w.findChild<PendingPanel*>(); }
};
bool any(const std::vector<Pending>& items, const char* piece, const char* problem) {
    return std::any_of(items.begin(), items.end(), [&](const Pending& i) {
        return i.piece.contains(QString::fromUtf8(piece)) && i.problem.contains(QString::fromUtf8(problem), Qt::CaseInsensitive);
    });
}
}

TEST(SolidsUi, EachKindOfPieceTurnsOnAndOff) {
    Screen s(storey());
    s.canvas().setShowLoads(false);
    s.canvas().fit();
    const model::Point3 slab{3, 2.5, 3}, column{0, 0, 1.5}, beam{3, -0.1, 2.75};
    EXPECT_FALSE(s.at(slab));
    s.action("actionSolids");
    EXPECT_EQ(s.canvas().solids(), unsigned(Canvas3D::AllSolids));
    EXPECT_TRUE(s.w.findChild<QCheckBox*>("solidBeams")->isChecked());
    EXPECT_EQ(s.at(slab), view::SolidKind::Slab);
    EXPECT_EQ(s.at(column), view::SolidKind::Column);
    EXPECT_EQ(s.at(beam), view::SolidKind::Beam);
    shot(&s.w, "secao-real");
    s.check("solidSlabs");
    EXPECT_NE(s.at(slab), view::SolidKind::Slab);
    EXPECT_EQ(s.at(column), view::SolidKind::Column);
    EXPECT_EQ(s.w.findChild<QCheckBox*>("solidAll")->checkState(), Qt::PartiallyChecked);
    s.check("solidColumns");
    EXPECT_NE(s.at(column), view::SolidKind::Column);
    EXPECT_EQ(s.at(beam), view::SolidKind::Beam);
    shot(&s.w, "secao-so-vigas");
    s.check("solidBeams");
    s.check("solidFootings");
    s.check("solidStairs");
    s.check("solidWorks");
    EXPECT_EQ(s.canvas().solids(), 0u);
    EXPECT_FALSE(s.w.findChild<QAction*>("actionSolids")->isChecked());
    // Tirar o tipo do desenho também tira o volume.
    s.action("actionSolids");
    s.doc().setKindShown(Document::kSlabs, false);
    EXPECT_NE(s.at(slab), view::SolidKind::Slab);
    // O esqueleto continua só com os eixos.
    s.action("actionSkeleton");
    EXPECT_FALSE(s.at(column));
}

TEST(SolidsUi, ClickingAFaceSelectsThatPiece) {
    Screen s(storey());
    s.canvas().setShowLoads(false);
    s.action("actionSolids");
    s.canvas().fit();
    s.canvas().zoom(1.3);
    const auto click = [&](model::Point3 p) {
        QTest::mouseClick(&s.canvas(), Qt::LeftButton, {}, s.canvas().screenOf(p).toPoint());
        QApplication::processEvents();
    };
    // Perto da quina do pilar, longe do eixo.
    s.canvas().grab();
    click({-0.14, -0.15, 1.2});
    EXPECT_EQ(s.doc().selectedElements(), QSet<int>{1});
    click({3, 2.5, 3});
    EXPECT_EQ(s.doc().selectedSlabs().size(), 1);
    EXPECT_TRUE(s.doc().selectedElements().isEmpty());
    click({3, -0.1, 2.6});
    EXPECT_EQ(s.doc().selectedElements(), QSet<int>{5});
}

TEST(SolidsUi, DrawingDoesNotTouchTheModelAndGoesToTheReport) {
    Screen s(storey());
    ASSERT_TRUE(s.doc().analyze());
    const auto before = s.doc().model();
    const double moved = s.doc().spatialResults()->maxDisplacement;
    s.action("actionSolids");
    EXPECT_TRUE(s.doc().solved());
    EXPECT_EQ(s.doc().spatialResults()->maxDisplacement, moved);
    EXPECT_EQ(before.elements().size(), s.doc().model().elements().size());
    const auto figures = reportFigures(s.doc());
    EXPECT_TRUE(std::any_of(figures.begin(), figures.end(), [](const ReportFigure& f) { return f.title.contains(QString::fromUtf8("seções reais")); }));
}

TEST(PendingUi, AdviceIsSplitFromTheProblem) {
    const auto [problem, advice] = splitAdvice(QString::fromUtf8("A armadura passa de 4% da seção: aumente a seção."));
    EXPECT_EQ(problem, QString::fromUtf8("A armadura passa de 4% da seção."));
    EXPECT_EQ(advice, QString::fromUtf8("Aumente a seção."));
    const auto [whole, none] = splitAdvice(QString::fromUtf8("Há ponto com torção acima da resistente."));
    EXPECT_EQ(whole, QString::fromUtf8("Há ponto com torção acima da resistente."));
    EXPECT_TRUE(none.isEmpty());
    const auto [inside, then] = splitAdvice(QString::fromUtf8("Lance 1: nenhuma armadura atende (φ32: não cabe). Aumente a seção ou o fck."));
    EXPECT_EQ(inside, QString::fromUtf8("Lance 1: nenhuma armadura atende (φ32: não cabe)."));
    EXPECT_EQ(then, QString::fromUtf8("Aumente a seção ou o fck."));
}

TEST(PendingUi, ListFollowsTheProjectFromEmptyToApproved) {
    Screen s(storey());
    ASSERT_NE(s.pending(), nullptr);
    // Sem calcular, nada foi verificado.
    EXPECT_TRUE(any(s.pending()->items(), "Estrutura", "não calculada"));
    s.action("actionPending");
    ASSERT_TRUE(s.doc().analyze());
    EXPECT_TRUE(any(s.pending()->items(), "V", "viga sem detalhamento"));
    EXPECT_TRUE(any(s.pending()->items(), "P", "pilar sem detalhamento"));
    auto* tabs = s.w.findChild<QTabWidget*>("bottomTabs");
    EXPECT_TRUE(tabs->tabText(tabs->indexOf(s.pending())).contains(QString::number(s.pending()->count())));
    // Cada peça detalhada sai da lista.
    for (int id = 1; id <= 8; ++id) {
        viga::concrete::BeamDetail d;
        d.elements = {id}, d.column = id <= 4, d.params.fck = 25e6;
        ASSERT_TRUE(s.doc().setDetail(d));
    }
    for (const auto& item : s.pending()->items())
        ADD_FAILURE() << item.piece.toStdString() << ": " << item.problem.toStdString();
    EXPECT_TRUE(s.w.findChild<QLabel*>("pendingSummary")->text().contains(QString::fromUtf8("não aprova o projeto")));
}

TEST(PendingUi, FailuresShowAdviceAndLeadToThePiece) {
    // Laje de 7 cm num vão de 5 m e vigas muito carregadas.
    Screen s(storey(0.07, 90e3));
    viga::concrete::BeamDetail d;
    d.elements = {5}, d.params.fck = 25e6;
    ASSERT_TRUE(s.doc().analyze());
    ASSERT_TRUE(s.doc().setDetail(d));
    s.action("actionPending");
    const auto& items = s.pending()->items();
    ASSERT_FALSE(items.empty());
    EXPECT_EQ(items.front().level, Pending::Level::Fails);  // o que não passa vem primeiro
    for (const auto& item : items) EXPECT_FALSE(item.advice.isEmpty()) << item.problem.toStdString();
    shot(&s.w, "o-que-falta");
    // Tudo que o cálculo reprovou está na lista.
    std::size_t failures = s.doc().designs().begin()->second.failures.size();
    ASSERT_GT(failures, 0u);
    for (const auto& slab : s.doc().slabDesigns()) failures += slab.failures.size();
    EXPECT_GE(items.size(), failures);
    const auto choose = [&](Pending::Target target) {
        for (int i = 0; i < s.pending()->count(); ++i)
            if (items[static_cast<std::size_t>(i)].target == target) return s.list()->setCurrentItem(s.list()->topLevelItem(i));
        ADD_FAILURE();
    };
    // Oculta a laje: ir até ela a mostra de novo e a seleciona.
    s.doc().setKindShown(Document::kSlabs, false);
    choose(Pending::Target::Slabs);
    s.w.findChild<QPushButton*>("pendingGo")->click();
    EXPECT_TRUE(s.doc().kindShown(Document::kSlabs));
    EXPECT_EQ(s.doc().selectedSlabs().size(), 1);
    EXPECT_TRUE(s.canvas().rect().contains(s.canvas().screenOf({3, 2.5, 3}).toPoint()));
    choose(Pending::Target::Bars);
    s.w.findChild<QPushButton*>("pendingOpen")->click();
    auto* dialog = s.w.findChild<DetailDialog*>("detailDialog");
    ASSERT_NE(dialog, nullptr);
    EXPECT_EQ(s.doc().selectedElements(), QSet<int>{5});
    dialog->close();
}
