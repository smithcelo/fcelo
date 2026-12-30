// Ligações metálicas na tela: criar, sugerir, alterar, desenho, 3D, memorial, pranchas, quantitativo e pendências.
#include "core/drawing/JointSheet.h"
#include "helpers/Shed.h"
#include "ui/Canvas3D.h"
#include "ui/JointDialog.h"
#include "ui/MainWindow.h"
#include "ui/Pending.h"
#include "ui/Report.h"
#include "ui/ResultsText.h"
#include "ui/SheetExport.h"
#include "ui/View3D.h"
#include "visualization/Solids.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QTest>
#include <QWheelEvent>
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
    Shed shed;
    explicit Screen(bool solved = true) {
        w.confirmDiscard = [] { return true; };
        doc().confirm = [](const QString&) { return true; };
        w.resize(1366, 768);
        w.show();
        EXPECT_TRUE(QTest::qWaitForWindowExposed(&w));
        doc().adopt(shed.build());
        if (solved) EXPECT_TRUE(doc().analyze());
    }
    Document& doc() { return *w.document(); }
    JointDialog* open() {
        w.findChild<QAction*>("actionJointsSteel")->trigger();
        QTest::qWait(20);
        auto* d = w.findChild<JointDialog*>();
        EXPECT_TRUE(d);
        return d;
    }
};
void press(QWidget* d, const char* name) {
    auto* b = d->findChild<QPushButton*>(name);
    ASSERT_TRUE(b) << name;
    b->click();
    QTest::qWait(20);
}
QString status(QWidget* d) { return d->findChild<QLabel*>("jointStatus")->text(); }
}

TEST(JointUi, EveryMissingConnectionIsCreatedInOneStep) {
    Screen s;
    auto* d = s.open();
    const auto before = s.doc().model();
    press(d, "jointCreateAll");
    EXPECT_EQ(s.doc().model().joints().size(), 70u) << status(d).toStdString();
    ASSERT_TRUE(s.doc().solved()) << "ligação não muda os esforços";
    for (const auto& j : s.doc().jointDesigns()) EXPECT_TRUE(j.ok()) << j.name << " " << j.place << " " << (j.errors.empty() ? j.failures.empty() ? "" : j.failures.front() : j.errors.front());
    auto* table = d->findChild<QTableWidget*>("jointTable");
    EXPECT_EQ(table->rowCount(), 70);
    // Iguais saem iguais: quatro bases de canto e quatro do meio, no máximo duas soluções.
    std::set<std::tuple<int, double, double, double>> bases;
    for (const auto& [id, j] : s.doc().model().joints())
        if (j.kind == model::JointKind::Base) bases.insert({j.anchors, j.plate, j.width, j.height});
    EXPECT_LE(bases.size(), 2u);
    shot(d, "ligacoes_base");
    for (int r = 0; r < table->rowCount(); ++r) {
        const int id = table->item(r, 0)->data(Qt::UserRole).toInt();
        static std::set<int> seen;
        const int kind = static_cast<int>(s.doc().model().joints().at(id).kind);
        if (!seen.insert(kind).second) continue;
        d->show(id);
        QTest::qWait(10);
        const std::string name = "ligacao_" + std::to_string(kind);
        shot(d, name.c_str());
    }
    // De novo: não há mais o que criar. Um Ctrl+Z tira todas.
    press(d, "jointCreateAll");
    EXPECT_EQ(s.doc().model().joints().size(), 70u);
    s.doc().undoStack()->undo();
    EXPECT_TRUE(s.doc().model() == before);
}

TEST(JointUi, TypedSuggestedStoredAndApplied) {
    Screen s;
    s.doc().select({}, {s.shed.columns[2]});
    auto* d = s.open();
    auto* kind = d->findChild<QComboBox*>("jointKind");
    kind->setCurrentIndex(static_cast<int>(model::JointKind::Base));
    QTest::qWait(10);
    const int foot = s.doc().model().elements().at(s.shed.columns[2]).start;
    d->findChild<QLineEdit*>("jointNode")->setText(QString("N%1").arg(foot));
    emit d->findChild<QLineEdit*>("jointNode")->editingFinished();
    press(d, "jointSuggest");
    EXPECT_TRUE(s.doc().model().joints().empty()) << "só mostra";
    EXPECT_TRUE(status(d).contains("Prévia")) << status(d).toStdString();
    press(d, "jointCreate");
    ASSERT_EQ(s.doc().model().joints().size(), 1u);
    const auto stored = s.doc().model().joints().begin()->second;
    EXPECT_EQ(stored.kind, model::JointKind::Base);
    EXPECT_EQ(stored.bar, s.shed.columns[2]);
    EXPECT_TRUE(d->findChild<QTextEdit*>("jointReport")->toPlainText().contains("Concreto sob a placa"));
    // Placa fina: reprova na prévia e, aplicada, vira pendência.
    auto* plate = d->findChild<QLineEdit*>("joint_plate");
    ASSERT_TRUE(plate);
    plate->setText("4,8");
    emit plate->editingFinished();
    EXPECT_TRUE(status(d).contains("Não atende")) << status(d).toStdString();
    press(d, "jointApply");
    EXPECT_NEAR(s.doc().model().joints().begin()->second.plate, 0.0048, 1e-9);
    const auto pending = pendingItems(s.doc());
    EXPECT_TRUE(std::any_of(pending.begin(), pending.end(), [](const Pending& p) { return p.target == Pending::Target::Joints && !p.advice.isEmpty(); }));
    plate->setText("abc");
    emit plate->editingFinished();
    EXPECT_TRUE(status(d).contains("não é um número"));
    // A mesma ponta não recebe duas.
    s.doc().undoStack()->undo();
    QTest::qWait(20);
    press(d, "jointCreate");
    EXPECT_EQ(s.doc().model().joints().size(), 1u);
    press(d, "jointRemove");
    EXPECT_TRUE(s.doc().model().joints().empty());
}

TEST(JointUi, ReportSheetsTakeoffAndDrawing) {
    Screen s;
    ASSERT_EQ(s.doc().createJoints({}), 70);
    const auto takeoff = s.doc().takeoff();
    double bolts = 0;
    for (const auto& c : takeoff.connections)
        if (c.unit == "un") bolts += c.quantity;
    int counted = 0, anchors = 0;
    for (const auto& j : s.doc().jointDesigns()) (j.kind == model::JointKind::Base ? anchors : counted) += j.bolts;
    EXPECT_NEAR(bolts, counted, 1e-9);
    EXPECT_GE(anchors, 16);
    EXPECT_TRUE(takeoff.jointsFailing.empty());
    const auto report = reportHtml(s.doc(), {}, 900);
    EXPECT_TRUE(report.contains("Ligações metálicas") && report.contains("Chapa de topo, espessura com alavanca"));
    EXPECT_TRUE(resultsCsv(s.doc()).contains("LIGAÇÕES METÁLICAS"));
    const auto sheets = sheetsOf(s.doc());
    const auto found = std::find_if(sheets.begin(), sheets.end(), [](const auto& sheet) { return sheet.title.find("LIGAÇÕES") != std::string::npos; });
    ASSERT_NE(found, sheets.end());
    EXPECT_GT(found->drawing.circles.size(), 10u);
    if (const char* folder = std::getenv("VIGA_SHOTS")) {
        int n = 0;
        for (const auto& sheet : sheets) {
            if (sheet.title.find("LIGAÇÕES") == std::string::npos) continue;
            QImage image(static_cast<int>(sheet.width * 0.8), static_cast<int>(sheet.height * 0.8), QImage::Format_RGB32);
            image.fill(Qt::white);
            QPainter p(&image);
            p.setRenderHint(QPainter::Antialiasing);
            paintSheet(p, sheet, 4);
            p.end();
            image.save(QString("%1/prancha_ligacoes_%2.png").arg(folder).arg(++n));
        }
    }
    // Todo desenho tem as vistas dentro de uma caixa de tamanho razoável e nenhum texto vazio.
    for (const auto& j : s.doc().jointDesigns()) {
        const auto drawing = viga::drawing::jointDrawing(j);
        EXPECT_FALSE(drawing.paths.empty()) << j.name;
        for (const auto& t : drawing.texts) EXPECT_FALSE(t.text.empty()) << j.name;
        const auto box = drawing.bounds();
        EXPECT_LT(box.width(), 5000) << j.name;
        const auto solid = viga::view::jointSolid(j);
        EXPECT_GE(solid.faces.size(), 6u) << j.name;
    }
    // Na vista 3D, com a seção real.
    s.w.findChild<QAction*>("actionView3d")->setChecked(true);
    QTest::qWait(30);
    auto* canvas = s.w.findChild<Canvas3D*>();
    ASSERT_TRUE(canvas);
    canvas->setSolids(Canvas3D::AllSolids);
    QTest::qWait(30);
    shot(&s.w, "ligacoes_3d");
    const int knee = s.doc().model().elements().at(s.shed.columns[0]).end;
    const auto at = s.doc().model().point3d(knee);
    canvas->focusOn({{at.x - 0.2, at.y - 0.2, at.z - 0.2}, {at.x + 0.3, at.y + 0.2, at.z + 0.2}});
    canvas->setStressColors(false);
    const QPointF middle(canvas->width() / 2.0, canvas->height() / 2.0);
    for (int i = 0; i < 12; ++i) {
        QWheelEvent wheel(middle, canvas->mapToGlobal(middle), {}, {0, 120}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(canvas, &wheel);
    }
    QTest::qWait(30);
    shot(&s.w, "ligacoes_3d_joelho");
}

TEST(JointUi, CleatsAndSpliceFromTheWindow) {
    Screen s;
    auto* d = s.open();
    const auto place = [&](model::JointKind kind, int node, int bar) {
        d->findChild<QComboBox*>("jointKind")->setCurrentIndex(static_cast<int>(kind));
        QTest::qWait(10);
        d->findChild<QLineEdit*>("jointNode")->setText(QString("N%1").arg(node));
        d->findChild<QLineEdit*>("jointBar")->setText(QString::fromStdString(s.doc().model().elementName(bar)));
        emit d->findChild<QLineEdit*>("jointBar")->editingFinished();
        press(d, "jointSuggest");
        if (kind == model::JointKind::Cleats) {
            // A terça é baixa demais para os 45 kN de mínimo, e a janela diz como resolver.
            EXPECT_TRUE(status(d).contains("força mínima")) << status(d).toStdString();
            d->findChild<QCheckBox*>("joint_minimum")->setChecked(false);
            press(d, "jointSuggest");
        }
        EXPECT_TRUE(status(d).contains("Prévia") && !status(d).contains("Não atende")) << status(d).toStdString();
        press(d, "jointCreate");
    };
    // Terça numa viga do pórtico, com um par de cantoneiras; e a emenda da viga nesse nó.
    const auto& m = s.doc().model();
    const int rafter = s.shed.rafters[0], node = m.elements().at(rafter).end;
    int purlin = 0;
    for (int id : s.shed.roof)
        if (m.elements().at(id).start == node || m.elements().at(id).end == node) purlin = id;
    ASSERT_GT(purlin, 0);
    place(model::JointKind::Cleats, node, purlin);
    shot(d, "ligacao_0");
    place(model::JointKind::Splice, node, rafter);
    shot(d, "ligacao_4");
    ASSERT_EQ(m.joints().size(), 2u);
    for (const auto& j : s.doc().jointDesigns()) {
        EXPECT_TRUE(j.ok()) << j.name << " " << j.place;
        EXPECT_GE(j.views.size(), 2u);
        EXPECT_GT(j.bolts, 0);
    }
}

TEST(JointUi, NothingWithoutResultsOrSteel) {
    Screen s(false);
    auto* d = s.open();
    EXPECT_TRUE(d->findChild<QPushButton*>("jointCalculate")->isVisibleTo(d));
    d->accept();
    EXPECT_TRUE(s.doc().jointDesigns().empty());
    EXPECT_FALSE(reportHtml(s.doc(), {}, 700).contains("Ligações metálicas</h2>"));
}
