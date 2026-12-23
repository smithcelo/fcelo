#include "persistence/GlobalLibrary.h"
#include "ui/LibraryDialog.h"
#include "ui/PropertiesPanel.h"

#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTemporaryDir>
#include <gtest/gtest.h>

using namespace viga::ui;

namespace {
void fill(QDialog& d, const char* name, const QString& value) {
    d.findChild<QLineEdit*>(name)->setText(value);
}
void unit(QDialog& d, const char* name, const char* id) {
    auto* box = d.findChild<QComboBox*>(name);
    box->setCurrentIndex(box->findData(QString(id)));
}
void press(QDialog& d, const char* name) { d.findChild<QPushButton*>(name)->click(); }
void buildBeam(Document& doc) {
    for (double x : {0.0, 4.0, 10.0}) doc.addNode(x);
    doc.addElement(1, 2);
    doc.addElement(2, 3);
}
}

TEST(LibraryUi, CreateAndEditMaterial) {
    Document doc;
    buildBeam(doc);
    doc.select({}, {1, 2});
    ASSERT_TRUE(doc.assignToSelection(1, 1));
    LibraryDialog d(&doc, LibraryDialog::Kind::Materials);
    fill(d, "itemName", "Alumínio");
    fill(d, "firstValue", "70000");
    unit(d, "firstUnit", "MPa");
    press(d, "createItem");
    ASSERT_EQ(doc.model().materials().size(), 4u);
    EXPECT_DOUBLE_EQ(doc.model().materials().at(4).e, 70e9);
    // Alterar o material em uso (id 1) pede confirmação com a contagem.
    auto* list = d.findChild<QWidget*>("libraryList");
    ASSERT_NE(list, nullptr);
    QString question;
    doc.confirm = [&](const QString& q) { question = q; return false; };
    EXPECT_FALSE(doc.putMaterial({1, "Aço alterado", 210e9}));
    EXPECT_TRUE(question.contains("2 elemento(s)"));
    EXPECT_DOUBLE_EQ(doc.model().materials().at(1).e, 200e9);
}

TEST(LibraryUi, CreateSectionWithUnits) {
    Document doc;
    LibraryDialog d(&doc, LibraryDialog::Kind::Sections);
    // Salvar sem mudar nada não altera o valor por arredondamento de exibição.
    const auto original = doc.model().sections().at(1);
    press(d, "updateItem");
    EXPECT_EQ(doc.model().sections().at(1), original);
    fill(d, "itemName", "Perfil");
    unit(d, "sectionShape", "custom");
    fill(d, "firstValue", "53,8");
    fill(d, "secondValue", "8356");
    press(d, "createItem");
    ASSERT_EQ(doc.model().sections().size(), 2u);
    EXPECT_NEAR(doc.model().sections().at(2).area, 53.8e-4, 1e-15);
    EXPECT_NEAR(doc.model().sections().at(2).inertia, 8356e-8, 1e-15);
}

TEST(LibraryUi, BatchAssignmentInPanel) {
    Document doc;
    PropertiesPanel panel(&doc);
    buildBeam(doc);
    for (const auto& [id, e] : doc.model().elements()) {
        EXPECT_EQ(e.material, 0);
        EXPECT_EQ(e.section, 0);
    }
    doc.select({}, {1, 2});
    ASSERT_TRUE(doc.assignToSelection(1, 1));
    doc.select({}, {2});
    EXPECT_EQ(panel.findChild<QComboBox*>("elementEI"), nullptr);
    auto* box = panel.findChild<QComboBox*>("elementMaterial");
    ASSERT_NE(box, nullptr);
    box->setCurrentIndex(box->findData(3));
    emit box->activated(box->currentIndex());
    EXPECT_EQ(doc.model().elements().at(2).material, 3);
    doc.select({}, {1, 2});
    box = panel.findChild<QComboBox*>("elementMaterial");
    EXPECT_EQ(box->currentText(), "Valores variados");
    EXPECT_NE(panel.findChild<QComboBox*>("elementSection")->currentText(), "Valores variados");
    emit box->activated(box->findData(2));
    EXPECT_EQ(doc.model().elements().at(1).material, 2);
    EXPECT_EQ(doc.model().elements().at(2).material, 2);
    EXPECT_EQ(doc.model().elements().at(1).section, 1);
    // EI = 25 GPa x 1,0667e-3 m⁴ = 26666,67 kN·m²
    doc.select({}, {1});
    EXPECT_EQ(panel.findChild<QLabel*>("elementEI")->text(), "26666,66667");
}

TEST(LibraryUi, GlobalLibraryCopies) {
    QTemporaryDir dir;
    Document doc;
    doc.libraryPath = dir.filePath("sub/biblioteca.viga");
    ASSERT_TRUE(doc.putMaterial({0, "Meu aço", 205e9}));
    ASSERT_TRUE(doc.exportMaterial(4));
    ASSERT_TRUE(doc.putMaterial({4, "Meu aço", 190e9}));
    const auto library = viga::persistence::loadLibrary(doc.libraryPath.toStdU16String());
    ASSERT_EQ(library.materials().size(), 1u);
    EXPECT_DOUBLE_EQ(library.materials().begin()->second.e, 205e9);
    doc.reset();
    EXPECT_EQ(doc.importLibrary(), 1);
    EXPECT_DOUBLE_EQ(doc.model().materials().at(4).e, 205e9);
    EXPECT_EQ(doc.importLibrary(), 0);  // nome já existe: não sobrescreve
}

TEST(LibraryUi, ShapeComputesAreaAndInertia) {
    Document doc;
    LibraryDialog d(&doc, LibraryDialog::Kind::Sections);
    fill(d, "itemName", "Viga I");
    unit(d, "sectionShape", "i");
    unit(d, "dimensionUnit", "mm");
    for (auto [name, v] : {std::pair{"dimension0", "300"}, {"dimension1", "150"},
                           {"dimension2", "8"}, {"dimension3", "12"}})
        fill(d, name, v);
    EXPECT_TRUE(d.findChild<QLineEdit*>("firstValue")->isReadOnly());
    EXPECT_EQ(d.findChild<QLineEdit*>("firstValue")->text(), "58,08");       // cm²
    EXPECT_EQ(d.findChild<QLineEdit*>("secondValue")->text(), "8870,9184");  // cm⁴
    press(d, "createItem");
    ASSERT_EQ(doc.model().sections().size(), 2u);
    EXPECT_EQ(doc.model().sections().at(2).shape, "i");
    EXPECT_NEAR(doc.model().sections().at(2).inertia, 88709184e-12, 1e-15);
    // Medidas impossíveis não criam seção.
    fill(d, "itemName", "Errada");
    fill(d, "dimension3", "200");
    EXPECT_EQ(d.findChild<QLineEdit*>("firstValue")->text(), "");
    press(d, "createItem");
    EXPECT_EQ(doc.model().sections().size(), 2u);
}

TEST(LibraryUi, PoissonAndTorsionPropertiesForSpatialFrames) {
    Document doc;
    {
        LibraryDialog d(&doc, LibraryDialog::Kind::Materials);
        fill(d, "itemName", "Liga");
        fill(d, "firstValue", "70000");
        unit(d, "firstUnit", "MPa");
        fill(d, "poisson", "0,33");
        press(d, "createItem");
        EXPECT_DOUBLE_EQ(doc.model().materials().at(4).poisson, 0.33);
    }
    LibraryDialog d(&doc, LibraryDialog::Kind::Sections);
    // Seção por medidas: inércia lateral e J saem calculados e não se editam.
    fill(d, "itemName", "20x40");
    unit(d, "sectionShape", "rectangle");
    unit(d, "dimensionUnit", "cm");
    fill(d, "dimension0", "20");
    fill(d, "dimension1", "40");
    EXPECT_TRUE(d.findChild<QLineEdit*>("torsionConstant")->isReadOnly());
    EXPECT_FALSE(d.findChild<QLineEdit*>("torsionConstant")->text().isEmpty());
    EXPECT_FALSE(d.findChild<QLineEdit*>("inertiaWeak")->text().isEmpty());
    press(d, "createItem");
    // Nas paramétricas, saem das medidas a cada cálculo: não se gravam.
    const int shaped = doc.model().sections().rbegin()->first;
    EXPECT_EQ(doc.model().sections().at(shaped).torsion, 0);
    // Seção livre: os dois são informados.
    fill(d, "itemName", "Tubo");
    unit(d, "sectionShape", "custom");
    fill(d, "firstValue", "50");
    fill(d, "secondValue", "800");
    fill(d, "inertiaWeak", "200");
    fill(d, "torsionConstant", "100");
    press(d, "createItem");
    const auto& own = doc.model().sections().rbegin()->second;
    EXPECT_NE(doc.model().sections().rbegin()->first, shaped);
    EXPECT_NEAR(own.inertiaWeak, 200e-8, 1e-15);
    EXPECT_NEAR(own.torsion, 100e-8, 1e-15);
}
