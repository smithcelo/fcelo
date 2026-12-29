// Planta de fundo: janela, escala, posição, camadas e o encaixe do cursor no desenho 3D.
#include "helpers/DxfSample.h"
#include "ui/MainWindow.h"
#include "ui/UnderlayDialog.h"

#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTest>
#include <gtest/gtest.h>

using namespace viga::ui;
namespace model = viga::model;
using viga::tests::DxfSample;

namespace {
QString write(const QString& path, const std::string& content) {
    QFile f(path);
    EXPECT_TRUE(f.open(QIODevice::WriteOnly));
    f.write(content.data(), static_cast<qint64>(content.size()));
    return path;
}
struct Screen {
    MainWindow w{"inexistente"};
    UnderlayDialog* d = nullptr;
    Screen() {
        w.confirmDiscard = [] { return true; };
        doc().confirm = [](const QString&) { return true; };
        w.resize(1366, 768);
        w.show();
        EXPECT_TRUE(QTest::qWaitForWindowExposed(&w));
        d = w.showUnderlays();
    }
    Document& doc() { return *w.document(); }
    Canvas3D& view() { return *w.view3d()->canvas(); }
    void click(model::Point3 p, QPoint off = {}) {
        const QPoint at = view().screenOf(p).toPoint() + off;
        QTest::mouseMove(&view(), at);
        QTest::mouseClick(&view(), Qt::LeftButton, Qt::NoModifier, at);
    }
    void press(const char* name) { d->findChild<QPushButton*>(name)->click(); }
    QLineEdit* edit(const char* name) { return d->findChild<QLineEdit*>(name); }
    QImage scene() {
        QImage out(view().size(), QImage::Format_RGB32);
        QPainter p(&out);
        view().paintScene(p);
        return out;
    }
};
void shot(QWidget* widget, const char* name) {
    if (const char* folder = std::getenv("VIGA_SHOTS")) widget->grab().save(QString("%1/%2.png").arg(folder, name));
}
}

TEST(UnderlayUi, DrawingOverThePlanPlacesColumnsOnItsCentres) {
    QTemporaryDir dir;
    Screen s;
    const QImage empty = s.scene();
    ASSERT_TRUE(s.d->add(write(dir.filePath("térreo.dxf"), DxfSample().text())));
    ASSERT_EQ(s.doc().underlays().size(), 1u);
    EXPECT_EQ(s.view().show(), Canvas3D::Show::Plan);
    EXPECT_FALSE(s.scene() == empty) << "a planta aparece";
    EXPECT_TRUE(s.doc().isModified());
    EXPECT_EQ(s.doc().undoStack()->count(), 0) << "a planta não faz parte da estrutura";
    // O pilar da esquerda está a 1 m do canto do desenho e o canto de baixo é o dele.
    s.press("underlayAlign");
    ASSERT_TRUE(s.view().picking());
    s.click({1, 0.2, 0}, {3, -2});
    EXPECT_FALSE(s.view().picking());
    s.edit("underlayX")->setText("0"), s.edit("underlayY")->setText("0");
    s.press("underlayApplyPosition");
    // Agora os pilares estão em x = 0, 4,20 e 9, e o cursor gruda no centro mesmo com a grade de 1 m.
    s.view().setTool(Canvas::Tool::AddNode);
    for (double x : {0.0, 4.2, 9.0}) s.click({x, 0, 0}, {4, 3});
    ASSERT_EQ(s.doc().model().nodes().size(), 3u);
    std::vector<double> xs;
    for (const auto& [id, n] : s.doc().model().nodes()) {
        xs.push_back(n.x);
        EXPECT_NEAR(n.depth, 0, 1e-9);
    }
    EXPECT_EQ(xs, (std::vector<double>{0, 4.2, 9}));
    shot(&s.w, "planta-de-fundo");
    shot(s.d, "planta-janela");
}

TEST(UnderlayUi, ScaleIsSetByAKnownDistance) {
    QTemporaryDir dir;
    Screen s;
    ASSERT_TRUE(s.d->add(write(dir.filePath("a.dxf"), DxfSample().text())));
    // Entre os dois primeiros pilares são 4,20 m; digamos que o certo fosse 8,40.
    s.press("underlayMeasure");
    s.click({1, 0.2, 0});
    ASSERT_TRUE(s.view().picking()) << "falta o segundo ponto";
    s.click({5.2, 0.2, 0});
    EXPECT_TRUE(s.d->findChild<QLabel*>("underlayStatus")->text().contains("4,2 m"));
    s.edit("underlayDistance")->setText("8,40");
    s.press("underlayApplyScale");
    EXPECT_NEAR(s.doc().underlays()[0].metres, 0.02, 1e-9);
    EXPECT_EQ(s.d->findChild<QComboBox*>("underlayUnit")->currentText(), QString::fromUtf8("medida na planta"));
    // Esc desiste sem mudar nada.
    s.press("underlayMeasure");
    QTest::keyClick(&s.view(), Qt::Key_Escape);
    EXPECT_FALSE(s.view().picking());
    EXPECT_NEAR(s.doc().underlays()[0].metres, 0.02, 1e-9);
}

TEST(UnderlayUi, LayersFloorsAndRemoval) {
    QTemporaryDir dir;
    Screen s;
    ASSERT_TRUE(s.d->add(write(dir.filePath("a.dxf"), DxfSample().text())));
    auto* layers = s.d->findChild<QListWidget*>("underlayLayers");
    const auto row = [&](const QString& name) -> QListWidgetItem* {
        for (int i = 0; i < layers->count(); ++i)
            if (layers->item(i)->data(Qt::UserRole).toString() == name) return layers->item(i);
        return nullptr;
    };
    ASSERT_NE(row("PILARES"), nullptr);
    EXPECT_EQ(row("RASCUNHO")->checkState(), Qt::Unchecked) << "desligada no arquivo, começa escondida";
    ASSERT_TRUE(s.doc().planPoint(1.0, 0.2, 0, 0.1));
    row("PILARES")->setCheckState(Qt::Unchecked);
    QTest::qWait(20);
    EXPECT_TRUE(s.doc().underlays()[0].hidden.count("PILARES"));
    EXPECT_FALSE(s.doc().planPoint(1.0, 0.2, 0, 0.1));
    s.press("underlayAll");
    EXPECT_TRUE(s.doc().underlays()[0].hidden.empty());
    // Só na cota dela; em "todos os pisos", em qualquer uma.
    EXPECT_FALSE(s.doc().planPoint(1.0, 0.2, 3, 0.1));
    auto* level = s.d->findChild<QComboBox*>("underlayLevel");
    emit level->textActivated(level->itemText(0));
    EXPECT_FALSE(s.doc().underlays()[0].level);
    EXPECT_TRUE(s.doc().planPoint(1.0, 0.2, 3, 0.1));
    // Uma segunda planta do mesmo prédio cai no mesmo lugar.
    s.doc().changeUnderlay(0, [](auto& u) { u.moveTo({0, 0}, {10, 5}); });
    ASSERT_TRUE(s.d->add(write(dir.filePath("b.dxf"), DxfSample().text())));
    EXPECT_EQ(s.doc().underlays()[1].at, s.doc().underlays()[0].at);
    s.press("underlayRemove");
    s.press("underlayRemove");
    EXPECT_TRUE(s.doc().underlays().empty());
    EXPECT_TRUE(QFile::exists(dir.filePath("a.dxf")));
    // Um DWG é recusado com a explicação.
    EXPECT_FALSE(s.d->add(write(dir.filePath("c.dxf"), "AC1032")));
    EXPECT_TRUE(s.d->findChild<QLabel*>("underlayStatus")->text().contains("DWG"));
}

TEST(UnderlayUi, TheProjectFindsThePlanAfterTheFolderMoves) {
    QTemporaryDir dir;
    QDir(dir.path()).mkpath("obra/arq");
    {
        Screen s;
        ASSERT_TRUE(s.d->add(write(dir.filePath("obra/arq/a.dxf"), DxfSample().text())));
        ASSERT_TRUE(s.doc().save(dir.filePath("obra/p.viga")));
    }
    ASSERT_TRUE(QDir(dir.path()).rename("obra", "outra"));
    Screen s;
    QStringList told;
    QObject::connect(&s.doc(), &Document::message, &s.w, [&told](const QString& t) { told << t; });
    ASSERT_TRUE(s.w.openProject(dir.filePath("outra/p.viga")));
    ASSERT_EQ(s.doc().underlays().size(), 1u);
    EXPECT_TRUE(s.doc().underlayPlan(0).error.isEmpty());
    EXPECT_FALSE(told.join(' ').contains("não foi encontrada"));
    EXPECT_FALSE(s.doc().isModified());
    // Sem o arquivo, o projeto abre do mesmo jeito e avisa.
    ASSERT_TRUE(QFile::remove(dir.filePath("outra/arq/a.dxf")));
    ASSERT_TRUE(s.w.openProject(dir.filePath("outra/p.viga")));
    EXPECT_TRUE(told.join(' ').contains("não foi encontrada"));
    EXPECT_FALSE(s.scene().isNull());
}
