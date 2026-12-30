#include "ui/LibraryDialog.h"

#include "core/materials/Presets.h"
#include "core/sections/Shapes.h"
#include "core/units/Number.h"
#include "ui/PresetItems.h"
#include "ui/SectionPreview.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

namespace viga::ui {
namespace {
QString number(double v) { return QString::fromStdString(units::formatDecimal(v)); }
// Resistência em MPa; vazio quando não informada.
QString strengthText(double pascal) {
    return pascal > 0 ? QString::number(units::toMega(pascal), 'g', 6).replace('.', ',') : QString();
}

QComboBox* unitBox(const units::Unit (&table)[3], const char* name) {
    auto* box = new QComboBox;
    box->setObjectName(name);
    for (const auto& u : table) box->addItem(QString::fromUtf8(u.label), QString(u.id));
    return box;
}
}

LibraryDialog::LibraryDialog(Document* document, Kind kind, QWidget* parent)
    : QDialog(parent), document_(document), kind_(kind) {
    const bool materials = kind == Kind::Materials;
    setWindowTitle(materials ? tr("Materiais do projeto") : tr("Seções do projeto"));
    resize(materials ? 640 : 880, materials ? 360 : 500);

    list_ = new QListWidget;
    list_->setObjectName("libraryList");
    name_ = new QLineEdit;
    name_->setObjectName("itemName");
    first_ = new QLineEdit;
    first_->setObjectName("firstValue");
    second_ = new QLineEdit;
    second_->setObjectName("secondValue");

    auto* form = new QFormLayout;
    form->addRow(tr("Nome"), name_);
    const auto row = [form](const QString& label, QLineEdit* edit, QComboBox* unit) {
        auto* line = new QHBoxLayout;
        line->addWidget(edit);
        line->addWidget(unit);
        form->addRow(label, line);
    };
    if (materials) {
        firstUnit_ = unitBox(units::kModulusUnits, "firstUnit");
        row(tr("Módulo E"), first_, firstUnit_);
        second_->setParent(this);
        second_->hide();
        for (auto** edit : {&tension_, &compression_}) {
            *edit = new QLineEdit;
            (*edit)->setPlaceholderText(tr("vazio: não verificar"));
        }
        tension_->setObjectName("strengthTension");
        compression_->setObjectName("strengthCompression");
        form->addRow(tr("Resistência à tração (MPa)"), tension_);
        form->addRow(tr("Resistência à compressão (MPa)"), compression_);
        weight_ = new QLineEdit;
        weight_->setObjectName("unitWeight");
        weight_->setPlaceholderText(tr("vazio: sem peso"));
        form->addRow(tr("Peso específico (kN/m³)"), weight_);
        poisson_ = new QLineEdit;
        poisson_->setObjectName("poisson");
        poisson_->setPlaceholderText(tr("vazio: 0,2 (só na torção 3D)"));
        form->addRow(tr("Coeficiente de Poisson"), poisson_);
        auto* presets = new QComboBox;
        presets->setObjectName("presetMaterial");
        std::vector<std::pair<QString, int>> materials;
        for (const auto& m : model::presetMaterials())
            materials.emplace_back(QString("%1: %2 GPa").arg(QString::fromStdString(m.name),
                                                             QString::number(m.e / units::unitFactor("GPa"), 'f', 1)
                                                                 .replace('.', ',')),
                                   static_cast<int>(materials.size()));
        sortByName(materials);
        for (const auto& [name, index] : materials) presets->addItem(name, index);
        auto* add = new QPushButton(tr("Adicionar ao projeto"));
        add->setObjectName("addPreset");
        add->setAutoDefault(false);
        connect(add, &QPushButton::clicked, this, [this, presets] {
            const auto m = model::presetMaterials().at(presets->currentData().toInt());
            if (document_->putMaterial(m)) reload(document_->model().materials().rbegin()->first);
        });
        auto* line = new QHBoxLayout;
        line->addWidget(presets, 1);
        line->addWidget(add);
        form->addRow(tr("Prontos"), line);
    } else {
        firstUnit_ = unitBox(units::kAreaUnits, "firstUnit");
        secondUnit_ = unitBox(units::kInertiaUnits, "secondUnit");
        shape_ = new QComboBox;
        shape_->setObjectName("sectionShape");
        for (const auto& s : sections::shapes()) shape_->addItem(QString::fromUtf8(s.label), QString(s.id));
        form->addRow(tr("Tipo"), shape_);
        dimensionUnit_ = unitBox(units::kLengthUnits, "dimensionUnit");
        form->addRow(tr("Unidade das medidas"), dimensionUnit_);
        auto* presets = new QComboBox;
        presets->setObjectName("presetSection");
        std::vector<std::pair<QString, int>> sections;
        for (const auto& s : model::presetSections())
            sections.emplace_back(QString::fromStdString(s.name), static_cast<int>(sections.size()));
        sortByName(sections);
        for (const auto& [name, index] : sections) presets->addItem(name, index);
        auto* add = new QPushButton(tr("Adicionar ao projeto"));
        add->setObjectName("addPresetSection");
        add->setAutoDefault(false);
        connect(add, &QPushButton::clicked, this, [this, presets] {
            const auto s = model::presetSections().at(static_cast<std::size_t>(presets->currentData().toInt()));
            if (document_->putSection(s)) reload(document_->model().sections().rbegin()->first);
        });
        auto* ready = new QHBoxLayout;
        ready->addWidget(presets, 1);
        ready->addWidget(add);
        form->insertRow(0, tr("Prontas"), ready);
        firstRow_ = form->rowCount();
        for (int i = 0; i < kDimensions; ++i) {
            dimension_[i] = new QLineEdit;
            dimension_[i]->setObjectName(QString("dimension%1").arg(i));
            form->addRow(new QLabel, dimension_[i]);  // o rótulo muda com o tipo
            connect(dimension_[i], &QLineEdit::textChanged, this, [this] { recompute(); });
        }
        row(tr("Área A"), first_, firstUnit_);
        row(tr("Inércia I"), second_, secondUnit_);
        weak_ = new QLineEdit;
        weak_->setObjectName("inertiaWeak");
        form->addRow(tr("Inércia lateral (3D)"), weak_);
        torsion_ = new QLineEdit;
        torsion_->setObjectName("torsionConstant");
        form->addRow(tr("Constante de torção J (3D)"), torsion_);
        result_ = new QLabel;
        result_->setObjectName("sectionNote");
        result_->setWordWrap(true);
        form->addRow(result_);
        preview_ = new SectionPreview;
        form_ = form;
        connect(shape_, &QComboBox::currentIndexChanged, this, [this] { shapeChanged(); });
        for (auto* box : {dimensionUnit_, firstUnit_, secondUnit_})
            connect(box, &QComboBox::currentIndexChanged, this, [this] { recompute(); });
    }

    const auto button = [this](const QString& text, const char* name, std::function<void()> run) {
        auto* b = new QPushButton(text);
        b->setObjectName(name);
        b->setAutoDefault(false);
        connect(b, &QPushButton::clicked, this, [run] { run(); });
        return b;
    };
    auto* actions = new QHBoxLayout;
    actions->addWidget(button(tr("Criar novo"), "createItem", [this] { apply(0); }));
    actions->addWidget(button(tr("Salvar alterações"), "updateItem", [this] {
        if (currentId()) apply(currentId());
    }));
    actions->addWidget(button(tr("Excluir"), "removeItem", [this, materials] {
        const int id = currentId();
        if (id && (materials ? document_->removeMaterial(id) : document_->removeSection(id))) reload(0);
    }));

    auto* global = new QHBoxLayout;
    global->addWidget(button(tr("Copiar para a biblioteca global"), "exportItem", [this, materials] {
        const int id = currentId();
        if (!id) return;
        if (materials) document_->exportMaterial(id);
        else document_->exportSection(id);
    }));
    global->addWidget(button(tr("Importar da biblioteca global"), "importLibrary", [this] {
        const int id = currentId();
        document_->importLibrary();
        reload(id);
    }));

    auto* error = new QLabel;
    error->setObjectName("libraryMessage");
    error->setWordWrap(true);
    connect(document_, &Document::message, error, &QLabel::setText);

    auto* right = new QVBoxLayout;
    right->addLayout(form);
    right->addLayout(actions);
    right->addLayout(global);
    right->addWidget(error);
    right->addStretch();
    auto* close = new QDialogButtonBox(QDialogButtonBox::Close);
    close->button(QDialogButtonBox::Close)->setText(tr("Fechar"));
    close->button(QDialogButtonBox::Close)->setAutoDefault(false);
    connect(close, &QDialogButtonBox::rejected, this, &QDialog::reject);
    right->addWidget(close);
    auto* main = new QHBoxLayout(this);
    main->addWidget(list_);
    main->addLayout(right, 1);
    if (preview_) main->addWidget(preview_);

    connect(list_, &QListWidget::currentRowChanged, this, [this] { display(currentId()); });
    if (shape_) shapeChanged();
    reload(0);
}

std::string LibraryDialog::shapeId() const { return shape_->currentData().toString().toStdString(); }

std::vector<double> LibraryDialog::typedDimensions() const {
    const auto* shape = sections::findShape(shapeId());
    const double factor = units::unitFactor(dimensionUnit_->currentData().toString().toStdString());
    std::vector<double> out;
    for (std::size_t i = 0; i < shape->dimensions.size(); ++i)
        out.push_back(units::parseDecimal(dimension_[i]->text().toStdString()).value_or(0) * factor);
    return out;
}

void LibraryDialog::shapeChanged() {
    const auto* shape = sections::findShape(shapeId());
    const bool custom = shapeId() == "custom";
    for (int i = 0; i < kDimensions; ++i) {
        const bool used = i < static_cast<int>(shape->dimensions.size());
        if (used)
            qobject_cast<QLabel*>(form_->labelForField(dimension_[i]))->setText(QString::fromUtf8(shape->dimensions[i]));
        form_->setRowVisible(firstRow_ + i, used);
    }
    form_->setRowVisible(firstRow_ - 1, !custom);
    first_->setReadOnly(!custom);
    second_->setReadOnly(!custom);
    weak_->setReadOnly(!custom);
    torsion_->setReadOnly(!custom);
    // Ao virar personalizada, os calculados ficam como ponto de partida.
    recompute();
}

void LibraryDialog::recompute() {
    if (shapeId() == "custom") {
        preview_->setShape("custom", {});
        result_->setText(tr("Digite A e I. Para calcular em 3D, também a inércia lateral e J, na unidade da "
                            "inércia."));
        return;
    }
    const auto dimensions = typedDimensions();
    preview_->setShape(shapeId(), dimensions);
    std::string error;
    const auto p = sections::compute(shapeId(), dimensions, &error);
    const auto text = [](double si, const QComboBox* box) {
        return number(si / units::unitFactor(box->currentData().toString().toStdString()));
    };
    first_->setText(p ? text(p->area, firstUnit_) : QString());
    second_->setText(p ? text(p->inertia, secondUnit_) : QString());
    weak_->setText(p ? text(p->inertiaWeak, secondUnit_) : QString());
    torsion_->setText(p ? text(p->torsion, secondUnit_) : QString());
    QString note = p ? tr("A e I calculados das medidas, para flexão no plano vertical.")
                     : QString::fromStdString(error);
    if (shapeId() == "l")
        note += tr("\nAtenção: o L não é simétrico. O pórtico usa os eixos das abas e ignora a inclinação "
                   "dos eixos principais; o detalhamento do pilar em L considera os momentos nas duas direções.");
    else if (shapeId() == "i" || shapeId() == "h" || shapeId() == "u")
        note += tr("\nSem os raios de concordância: perfis laminados de catálogo diferem um pouco.");
    result_->setText(note);
}

int LibraryDialog::currentId() const {
    const auto* item = list_->currentItem();
    return item ? item->data(Qt::UserRole).toInt() : 0;
}

void LibraryDialog::reload(int selectId) {
    list_->clear();
    std::vector<std::pair<QString, int>> items;
    if (kind_ == Kind::Materials)
        for (const auto& [id, m] : document_->model().materials()) items.emplace_back(QString::fromStdString(m.name), id);
    else
        for (const auto& [id, s] : document_->model().sections()) items.emplace_back(QString::fromStdString(s.name), id);
    sortByName(items);
    for (const auto& [name, id] : items) (new QListWidgetItem(name, list_))->setData(Qt::UserRole, id);
    for (int i = 0; i < list_->count(); ++i)
        if (list_->item(i)->data(Qt::UserRole).toInt() == selectId) list_->setCurrentRow(i);
    if (!list_->currentItem() && list_->count()) list_->setCurrentRow(0);
}

void LibraryDialog::display(int id) {
    if (!id) return;
    const auto set = [](QLineEdit* edit, QComboBox* box, double si, const std::string& unit) {
        box->setCurrentIndex(box->findData(QString::fromStdString(unit)));
        edit->setText(number(si / units::unitFactor(box->currentData().toString().toStdString())));
    };
    if (kind_ == Kind::Materials) {
        const auto& m = document_->model().materials().at(id);
        name_->setText(QString::fromStdString(m.name));
        set(first_, firstUnit_, m.e, m.unit);
        tension_->setText(strengthText(m.strengthTension));
        compression_->setText(strengthText(m.strengthCompression));
        weight_->setText(m.unitWeight > 0 ? number(units::toKilo(m.unitWeight)) : QString());
        poisson_->setText(m.poisson > 0 ? number(m.poisson) : QString());
    } else {
        const auto& s = document_->model().sections().at(id);
        name_->setText(QString::fromStdString(s.name));
        shape_->setCurrentIndex(shape_->findData(QString::fromStdString(s.shape)));
        dimensionUnit_->setCurrentIndex(dimensionUnit_->findData(QString::fromStdString(s.dimensionUnit)));
        const double factor = units::unitFactor(s.dimensionUnit);
        for (std::size_t i = 0; i < static_cast<std::size_t>(kDimensions); ++i)
            dimension_[i]->setText(i < s.dimensions.size() ? number(s.dimensions[i] / factor) : QString());
        set(first_, firstUnit_, s.area, s.areaUnit);
        set(second_, secondUnit_, s.inertia, s.inertiaUnit);
        if (s.shape == "custom") {
            const double factor = units::unitFactor(secondUnit_->currentData().toString().toStdString());
            weak_->setText(s.inertiaWeak > 0 ? number(s.inertiaWeak / factor) : QString());
            torsion_->setText(s.torsion > 0 ? number(s.torsion / factor) : QString());
        }
    }
}

bool LibraryDialog::apply(int id) {
    // Se o texto do valor e a unidade não mudaram, mantém o valor exato guardado.
    const auto read = [](QLineEdit* edit, QComboBox* box, double old, const std::string& oldUnit) {
        const std::string unit = box->currentData().toString().toStdString();
        const double factor = units::unitFactor(unit);
        if (old > 0 && unit == oldUnit && edit->text() == number(old / factor)) return old;
        return units::parseDecimal(edit->text().toStdString()).value_or(0) * factor;
    };
    const std::string name = name_->text().trimmed().toStdString();
    int saved = id;
    bool ok;
    if (kind_ == Kind::Materials) {
        const auto old = id ? document_->model().materials().at(id) : model::Material{};
        model::Material m{id, name, read(first_, firstUnit_, old.e, old.unit),
                          firstUnit_->currentData().toString().toStdString()};
        // Texto não alterado mantém o valor exato; texto inválido é recusado.
        const auto strength = [](const QLineEdit* edit, double before) {
            const QString text = edit->text().trimmed();
            if (text.isEmpty()) return 0.0;
            if (before > 0 && text == strengthText(before)) return before;
            const auto value = units::parseDecimal(text.toStdString());
            return value && *value >= 0 ? units::fromMega(*value) : -1.0;
        };
        m.strengthTension = strength(tension_, old.strengthTension);
        m.strengthCompression = strength(compression_, old.strengthCompression);
        const QString weight = weight_->text().trimmed();
        if (weight.isEmpty()) m.unitWeight = 0;
        else if (old.unitWeight > 0 && weight == number(units::toKilo(old.unitWeight))) m.unitWeight = old.unitWeight;
        else {
            const auto value = units::parseDecimal(weight.toStdString());
            m.unitWeight = value && *value >= 0 ? units::fromKilo(*value) : -1.0;
        }
        const QString ratio = poisson_->text().trimmed();
        if (ratio.isEmpty()) m.poisson = 0;
        else if (old.poisson > 0 && ratio == number(old.poisson)) m.poisson = old.poisson;
        else m.poisson = units::parseDecimal(ratio.toStdString()).value_or(-1);
        ok = document_->putMaterial(m);
        if (ok && !id) saved = document_->model().materials().rbegin()->first;
    } else {
        const auto old = id ? document_->model().sections().at(id) : model::Section{};
        model::Section s{id, name, read(first_, firstUnit_, old.area, old.areaUnit),
                         read(second_, secondUnit_, old.inertia, old.inertiaUnit),
                         firstUnit_->currentData().toString().toStdString(),
                         secondUnit_->currentData().toString().toStdString()};
        s.shape = shapeId();
        s.dimensionUnit = dimensionUnit_->currentData().toString().toStdString();
        if (s.shape != "custom") {
            s.dimensions = typedDimensions();
            // Medida não alterada mantém o valor exato guardado.
            const double factor = units::unitFactor(s.dimensionUnit);
            if (s.shape == old.shape && s.dimensionUnit == old.dimensionUnit)
                for (std::size_t i = 0; i < s.dimensions.size() && i < old.dimensions.size(); ++i)
                    if (dimension_[i]->text() == number(old.dimensions[i] / factor))
                        s.dimensions[i] = old.dimensions[i];
        }
        if (s.shape == "custom") {
            // Vazio: não informado. Texto inválido é recusado.
            const auto extra = [&](const QLineEdit* edit, double before) {
                const double factor = units::unitFactor(s.inertiaUnit);
                const QString typed = edit->text().trimmed();
                if (typed.isEmpty()) return 0.0;
                if (before > 0 && s.inertiaUnit == old.inertiaUnit && typed == number(before / factor)) return before;
                const auto value = units::parseDecimal(typed.toStdString());
                return value && *value >= 0 ? *value * factor : -1.0;
            };
            s.inertiaWeak = extra(weak_, old.inertiaWeak);
            s.torsion = extra(torsion_, old.torsion);
        }
        ok = document_->putSection(s);
        if (ok && !id) saved = document_->model().sections().rbegin()->first;
    }
    if (ok) reload(saved);
    return ok;
}
}
