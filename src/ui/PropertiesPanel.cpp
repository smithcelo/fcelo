#include "ui/PropertiesPanel.h"

#include "core/units/Number.h"

#include <QComboBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QVBoxLayout>
#include <cmath>

namespace viga::ui {
namespace {
QString number(double v) { return QString::fromStdString(units::formatDecimal(v)); }

QLabel* value(const QString& text, const char* name) {
    auto* label = new QLabel(text);
    label->setObjectName(name);
    return label;
}
}

PropertiesPanel::PropertiesPanel(Document* document, QWidget* parent) : QWidget(parent), document_(document) {
    setMinimumWidth(290);
    new QVBoxLayout(this);
    connect(document_, &Document::selectionChanged, this, &PropertiesPanel::refresh);
    connect(document_, &Document::changed, this, &PropertiesPanel::refresh);
    refresh();
}

void PropertiesPanel::refresh() {
    if (content_) {
        content_->hide();
        content_->setParent(nullptr);
        content_->deleteLater();  // o campo que disparou a edição pode estar aqui
    }
    content_ = new QWidget;
    auto* form = new QFormLayout(content_);
    form->setContentsMargins(0, 0, 0, 0);
    layout()->addWidget(content_);
    static_cast<QVBoxLayout*>(layout())->setAlignment(content_, Qt::AlignTop);

    const auto& m = document_->model();
    const auto& nodes = document_->selectedNodes();
    const auto& elements = document_->selectedElements();

    // Campo de coordenada: aplica ao pressionar Enter ou sair do campo.
    const auto coordinate = [this](const char* name, const QString& text, std::function<void(double)> apply) {
        auto* edit = new QLineEdit(text);
        edit->setObjectName(name);
        connect(edit, &QLineEdit::editingFinished, this, [this, edit, text, apply] {
            if (edit->text() == text) return;
            const QString typed = edit->text();
            edit->setText(text);
            if (const auto v = units::parseDecimal(typed.toStdString())) apply(*v);
            else emit document_->message(tr("Número inválido: %1").arg(typed));
        });
        return edit;
    };

    // Lista de materiais ou seções para os elementos selecionados.
    const auto chooser = [this, &m, &elements](const char* name, const auto& library, bool material) {
        auto* box = new QComboBox;
        box->setObjectName(name);
        box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        for (const auto& [id, item] : library) box->addItem(QString::fromStdString(item.name), id);
        std::optional<int> common;
        bool varied = false;
        for (int id : elements) {
            const int v = material ? m.elements().at(id).material : m.elements().at(id).section;
            if (common && *common != v) varied = true;
            common = v;
        }
        if (varied || *common == 0) {
            box->insertItem(0, varied ? tr("Valores variados") : tr("Não definido"), 0);
            box->setCurrentIndex(0);
        } else {
            box->setCurrentIndex(box->findData(*common));
        }
        connect(box, &QComboBox::activated, this, [this, box, material](int index) {
            const int id = box->itemData(index).toInt();
            if (!id) return;
            if (material) document_->assignToSelection(id, std::nullopt);
            else document_->assignToSelection(std::nullopt, id);
        });
        return box;
    };
    const auto propertyRows = [&] {
        form->addRow(tr("Material"), chooser("elementMaterial", m.materials(), true));
        form->addRow(tr("Seção"), chooser("elementSection", m.sections(), false));
    };

    if (nodes.size() + elements.size() == 0) {
        form->addRow(value(tr("Nada selecionado"), "selectionTitle"));
        form->addRow(tr("Novo nó em X (m)"),
                     coordinate("newNodeX", "", [this](double x) { document_->addNode(x); }));
    } else if (nodes.size() == 1 && elements.isEmpty()) {
        const int id = *nodes.begin();
        form->addRow(value(tr("Nó N%1").arg(id), "selectionTitle"));
        form->addRow(tr("X (m)"), coordinate("nodeX", number(m.nodes().at(id).x),
                                             [this, id](double x) { document_->moveNode(id, x); }));
        form->addRow(tr("Y (m)"), value("0", "nodeY"));
    } else if (elements.size() == 1 && nodes.isEmpty()) {
        const int id = *elements.begin();
        const auto& e = m.elements().at(id);
        form->addRow(value(tr("Elemento E%1").arg(id), "selectionTitle"));
        form->addRow(tr("Nós"), value(QString("N%1 – N%2").arg(e.start).arg(e.end), "elementNodes"));
        form->addRow(tr("Comprimento (m)"), value(number(m.length(id)), "elementLength"));
        propertyRows();
        if (e.material && e.section) {
            const double ei = m.materials().at(e.material).e * m.sections().at(e.section).inertia;
            form->addRow(tr("EI (kN·m²)"), value(number(ei / 1000), "elementEI"));
        }
    } else {
        form->addRow(value(tr("%1 nó(s), %2 elemento(s)").arg(nodes.size()).arg(elements.size()), "selectionTitle"));
        if (nodes.isEmpty()) {
            const double first = m.length(*elements.begin());
            bool same = true;
            for (int id : elements) same = same && std::abs(m.length(id) - first) <= model::kCoincidence;
            form->addRow(tr("Comprimento (m)"), value(same ? number(first) : tr("Valores variados"), "elementLength"));
            propertyRows();
        }
    }
}
}
