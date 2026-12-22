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
    doc.select({}, {2});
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
