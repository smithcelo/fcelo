#include "core/sections/Shapes.h"
#include "persistence/GlobalLibrary.h"
#include "ui/GroupPanel.h"
#include "ui/LibraryDialog.h"
#include "ui/PresetItems.h"
#include "ui/PropertiesPanel.h"

#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QTreeWidget>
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

TEST(LibraryUi, RolledProfileHasFiveDimensions) {
    Document doc;
    LibraryDialog d(&doc, LibraryDialog::Kind::Sections);
    // Toda forma cabe na janela.
    for (const auto& shape : viga::sections::shapes()) {
        unit(d, "sectionShape", shape.id);
        for (std::size_t i = 0; i < shape.dimensions.size(); ++i) ASSERT_TRUE(d.findChild<QLineEdit*>(QString("dimension%1").arg(i))) << shape.id;
    }
    fill(d, "itemName", "Meu W");
    unit(d, "sectionShape", "w");
    unit(d, "dimensionUnit", "mm");
    for (auto [name, v] : {std::pair{"dimension0", "310"}, {"dimension1", "165"}, {"dimension2", "5,8"}, {"dimension3", "9,7"}, {"dimension4", "10"}}) fill(d, name, v);
    const double area = QString(d.findChild<QLineEdit*>("firstValue")->text()).replace(',', '.').toDouble();
    EXPECT_NEAR(area, 49.7, 0.1) << "a do W 310 x 38,7 da tabela";
    d.resize(700, 600);
    d.grab();
    const auto before = doc.model().sections().size();
    press(d, "createItem");
    ASSERT_EQ(doc.model().sections().size(), before + 1);
    EXPECT_EQ(doc.model().sections().rbegin()->second.dimensions.size(), 5u);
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

TEST(LibraryUi, ListsComeInAlphabeticalOrder) {
    Document doc;
    buildBeam(doc);
    for (const char* name : {"Viga V100", "Árvore", "Viga V20", "viga V3"}) {
        viga::model::Section s;
        s.name = name;
        s.area = 1e-2;
        s.inertia = 1e-5;
        ASSERT_TRUE(doc.putSection(s));
    }
    // Sem diferença de maiúscula e acento; V3 antes de V20 e de V100.
    PropertiesPanel panel(&doc);
    doc.select({}, {1});
    auto* box = panel.findChild<QComboBox*>("elementSection");
    QStringList own, ready;
    bool after = false;
    for (int i = 0; i < box->count(); ++i) {
        if (box->itemText(i).isEmpty()) after = true;  // o traço entre projeto e prontos
        else if (box->itemData(i).toInt() > 0) own << box->itemText(i);
        else if (box->itemData(i).toInt() < 0) ready << box->itemText(i);
        if (box->itemData(i).toInt() > 0) EXPECT_FALSE(after);
    }
    const auto position = [](const QStringList& list, const QString& name) { return list.indexOf(name); };
    EXPECT_EQ(position(own, "Árvore"), 0);
    EXPECT_LT(position(own, "viga V3"), position(own, "Viga V20"));
    EXPECT_LT(position(own, "Viga V20"), position(own, "Viga V100"));
    ASSERT_FALSE(ready.isEmpty());
    EXPECT_TRUE(ready.front().startsWith("Circular D 25"));
    EXPECT_LT(position(ready, "Retangular 15x60 cm"), position(ready, "Retangular 20x30 cm"));
    EXPECT_LT(position(ready, "Retangular 40x80 cm"), ready.size());
    // Escolher um item da lista ordenada aplica o mesmo item.
    box->setCurrentIndex(box->findText("Retangular 20x40 cm"));
    emit box->activated(box->currentIndex());
    EXPECT_EQ(doc.model().sections().at(doc.model().elements().at(1).section).name, "Retangular 20x40 cm");

    // A janela de seções segue a mesma ordem, e "Prontas" adiciona a escolhida.
    LibraryDialog d(&doc, LibraryDialog::Kind::Sections);
    auto* list = d.findChild<QListWidget*>("libraryList");
    ASSERT_NE(list, nullptr);
    EXPECT_EQ(list->item(0)->text(), "Árvore");
    auto* presets = d.findChild<QComboBox*>("presetSection");
    EXPECT_TRUE(presets->itemText(0).startsWith("Circular D 25"));
    presets->setCurrentIndex(presets->findText("Parede 20x150 cm"));
    d.findChild<QPushButton*>("addPresetSection")->click();
    EXPECT_EQ(doc.model().sections().rbegin()->second.name, "Parede 20x150 cm");

    // Grupos, na janela deles: os do usuário também em ordem.
    for (const char* name : {"Grupo 10", "Grupo 2", "Cobertura"}) ASSERT_TRUE(doc.putGroup(0, name));
    GroupPanel groups(&doc);
    auto* rows = groups.findChild<QTreeWidget*>();
    ASSERT_NE(rows, nullptr);
    QStringList mine;
    ASSERT_EQ(rows->topLevelItem(0)->text(0), "Meus grupos");
    for (int i = 0; i < rows->topLevelItem(0)->childCount(); ++i) mine << rows->topLevelItem(0)->child(i)->text(0);
    EXPECT_EQ(mine, (QStringList{"Cobertura", "Grupo 2", "Grupo 10"}));
}

TEST(LibraryUi, AlphabeticalOrderKeepsTheDefaultConcrete) {
    Document doc;
    ASSERT_TRUE(doc.putMaterial({0, "Concreto da obra", 27e9}));
    ASSERT_TRUE(doc.putMaterial({0, "Aço novo", 200e9}));
    QComboBox box;
    addMaterials(&box, doc.model());
    // Na lista vem em ordem; escolhido continua o mais antigo do projeto.
    EXPECT_LT(box.findText("Aço novo"), box.findText("Concreto da obra"));
    EXPECT_EQ(box.currentData().toInt(), doc.model().materials().begin()->first);
}
