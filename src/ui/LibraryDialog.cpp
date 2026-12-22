#include "ui/LibraryDialog.h"

#include "core/units/Number.h"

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
    resize(640, 360);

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
    } else {
        firstUnit_ = unitBox(units::kAreaUnits, "firstUnit");
        secondUnit_ = unitBox(units::kInertiaUnits, "secondUnit");
        row(tr("Área A"), first_, firstUnit_);
        row(tr("Inércia I"), second_, secondUnit_);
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

    connect(list_, &QListWidget::currentRowChanged, this, [this] { display(currentId()); });
    reload(0);
}

int LibraryDialog::currentId() const {
    const auto* item = list_->currentItem();
    return item ? item->data(Qt::UserRole).toInt() : 0;
}

void LibraryDialog::reload(int selectId) {
    list_->clear();
    const auto add = [this](int id, const std::string& name) {
        auto* item = new QListWidgetItem(QString::fromStdString(name), list_);
        item->setData(Qt::UserRole, id);
    };
    if (kind_ == Kind::Materials)
        for (const auto& [id, m] : document_->model().materials()) add(id, m.name);
    else
        for (const auto& [id, s] : document_->model().sections()) add(id, s.name);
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
    } else {
        const auto& s = document_->model().sections().at(id);
        name_->setText(QString::fromStdString(s.name));
        set(first_, firstUnit_, s.area, s.areaUnit);
        set(second_, secondUnit_, s.inertia, s.inertiaUnit);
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
        ok = document_->putMaterial(m);
        if (ok && !id) saved = document_->model().materials().rbegin()->first;
    } else {
        const auto old = id ? document_->model().sections().at(id) : model::Section{};
        model::Section s{id, name, read(first_, firstUnit_, old.area, old.areaUnit),
                         read(second_, secondUnit_, old.inertia, old.inertiaUnit),
                         firstUnit_->currentData().toString().toStdString(),
                         secondUnit_->currentData().toString().toStdString()};
        ok = document_->putSection(s);
        if (ok && !id) saved = document_->model().sections().rbegin()->first;
    }
    if (ok) reload(saved);
    return ok;
}
}
