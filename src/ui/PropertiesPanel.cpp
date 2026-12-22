#include "ui/PropertiesPanel.h"

#include "core/units/Number.h"
#include "visualization/Symbols.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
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

// Como o apoio será desenhado na extremidade esquerda de uma viga.
class SupportPreview : public QWidget {
public:
    explicit SupportPreview(model::Support support) : support_(support) {
        setObjectName("supportPreview");
        setMinimumSize(150, 96);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.fillRect(rect(), Qt::white);
        p.setRenderHint(QPainter::Antialiasing);
        const QPointF node(width() / 2.0, 40);
        p.setPen(QPen(QColor(35, 40, 50), 4));
        p.drawLine(node, node + QPointF(60, 0));
        drawSupport(p, node, support_, -1);
        p.setPen(QPen(QColor(35, 40, 50), 2));
        p.setBrush(Qt::white);
        p.drawEllipse(node, 5, 5);
    }

private:
    model::Support support_;
};
}

void PropertiesPanel::setSupportTool(bool active) {
    if (supportTool_ == active) return;
    supportTool_ = active;
    refresh();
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

    const auto& loads = document_->selectedLoads();
    const auto& supports = document_->selectedSupports();

    // Três travamentos independentes. ids vazio configura o apoio da ferramenta.
    const auto supportRows = [&](const QSet<int>& ids) {
        using Direction = bool model::Support::*;
        const std::tuple<const char*, const char*, Direction> rows[] = {
            {"lockX", "Travar X (horizontal)", &model::Support::ux},
            {"lockY", "Travar Y (vertical)", &model::Support::uy},
            {"lockR", "Travar rotação", &model::Support::rz}};
        const auto of = [&](int id) { return m.supports().count(id) ? m.supports().at(id) : model::Support{}; };
        const model::Support first = ids.isEmpty() ? newSupport_ : of(*ids.begin());
        bool same = true, anyX = first.ux;
        for (int id : ids) {
            same = same && of(id) == first;
            anyX = anyX || of(id).ux;
        }
        form->addRow(value(ids.isEmpty() ? tr("Novo apoio") : tr("Travamentos"), "supportTitle"));
        for (const auto& [name, text, direction] : rows) {
            auto* check = new QCheckBox(QString::fromUtf8(text));
            check->setObjectName(name);
            int locked = 0;
            for (int id : ids) locked += of(id).*direction;
            if (locked && locked < ids.size()) {
                check->setTristate(true);
                check->setCheckState(Qt::PartiallyChecked);
            } else {
                check->setChecked(ids.isEmpty() ? newSupport_.*direction : locked > 0);
            }
            connect(check, &QCheckBox::clicked, this, [this, check, ids, direction = direction] {
                const bool lock = check->checkState() != Qt::Unchecked;
                if (ids.isEmpty()) {
                    newSupport_.*direction = lock;
                    emit newSupportChanged(newSupport_);
                    refresh();
                    return;
                }
                const bool wasSupport = !document_->selectedSupports().isEmpty();
                if (!document_->setRestraint(ids, direction, lock)) refresh();
                // Sem travamento o apoio some; os nós continuam selecionados para escolher outro.
                else if (wasSupport && document_->selectedSupports().size() < ids.size())
                    document_->select(ids, {});
            });
            form->addRow(check);
        }
        form->addRow(value(same ? supportName(first) : tr("Valores variados"), "supportName"));
        if (same) form->addRow(new SupportPreview(first));
        if (anyX) {
            auto* note = value(tr("Ainda não há cargas horizontais: a trava em X não muda o resultado."),
                               "supportNote");
            note->setWordWrap(true);
            form->addRow(note);
        }
    };
    const auto hingeRow = [&](const QSet<int>& ids) {
        auto* check = new QCheckBox(tr("Rótula interna"));
        check->setObjectName("nodeHinge");
        int count = 0;
        for (int id : ids) count += m.hinges().count(id);
        if (count && count < ids.size()) {
            check->setTristate(true);
            check->setCheckState(Qt::PartiallyChecked);
        } else {
            check->setChecked(count > 0);
        }
        connect(check, &QCheckBox::clicked, this, [this, check, ids] {
            if (!document_->setHinge(ids, check->checkState() != Qt::Unchecked)) refresh();
        });
        form->addRow(check);
    };
    const auto loadRows = [&] {
        const auto type = m.loads().at(*loads.begin()).type;
        bool sameType = true, sameSize = true, sameSense = true;
        const double first = m.loads().at(*loads.begin()).value;
        for (int id : loads) {
            const auto& l = m.loads().at(id);
            sameType = sameType && l.type == type;
            sameSize = sameSize && std::abs(std::abs(l.value) - std::abs(first)) < 1e-9;
            sameSense = sameSense && (l.value > 0) == (first > 0);
        }
        if (!sameType) return;
        const QString unit = type == model::LoadType::PointForce ? "kN"
                             : type == model::LoadType::PointMoment ? "kN·m" : "kN/m";
        auto* size = coordinate("loadMagnitude", sameSize ? number(units::toKilo(std::abs(first))) : QString(),
                                [this](double v) { document_->setSelectedLoads(units::fromKilo(v), std::nullopt); });
        size->setPlaceholderText(tr("Valores variados"));
        form->addRow(tr("Valor (%1)").arg(unit), size);
        auto* sense = new QComboBox;
        sense->setObjectName("loadDirection");
        if (type == model::LoadType::PointMoment) {
            sense->addItem(tr("Anti-horário"), true);
            sense->addItem(tr("Horário"), false);
        } else {
            sense->addItem(tr("Para baixo"), false);
            sense->addItem(tr("Para cima"), true);
        }
        if (sameSense) sense->setCurrentIndex(sense->findData(first > 0));
        else sense->setPlaceholderText(tr("Valores variados")), sense->setCurrentIndex(-1);
        connect(sense, &QComboBox::activated, this, [this, sense](int index) {
            document_->setSelectedLoads(std::nullopt, sense->itemData(index).toBool());
        });
        form->addRow(tr("Sentido"), sense);
        if (loads.size() != 1) return;
        const int id = *loads.begin();
        const auto [x1, x2] = m.loadSpan(id);
        if (type == model::LoadType::Distributed) {
            form->addRow(tr("Início em X (m)"), coordinate("loadStart", number(x1),
                         [this, id, x2 = x2](double v) { document_->moveLoad(id, v, x2); }));
            form->addRow(tr("Fim em X (m)"), coordinate("loadEnd", number(x2),
                         [this, id, x1 = x1](double v) { document_->moveLoad(id, x1, v); }));
        } else {
            form->addRow(tr("Posição X (m)"), coordinate("loadPosition", number(x1),
                         [this, id](double v) { document_->moveLoad(id, v, v); }));
        }
    };

    const int total = nodes.size() + elements.size() + loads.size() + supports.size();
    if (supportTool_) {
        supportRows({});
        auto* hint = value(tr("Clique em um nó para colocar o apoio. Sem nenhuma trava, o clique remove o apoio."),
                           "supportHint");
        hint->setWordWrap(true);
        form->addRow(hint);
    } else if (total && loads.size() == total) {
        form->addRow(value(total == 1 ? tr("Carga C%1").arg(*loads.begin()) : tr("%1 cargas").arg(total),
                           "selectionTitle"));
        loadRows();
    } else if (total && supports.size() == total) {
        form->addRow(value(total == 1 ? tr("Apoio em N%1").arg(*supports.begin()) : tr("%1 apoios").arg(total),
                           "selectionTitle"));
        supportRows(supports);
    } else if (loads.size() + supports.size() > 0) {
        form->addRow(value(tr("%1 itens de tipos diferentes").arg(total), "selectionTitle"));
    } else if (total == 0) {
        form->addRow(value(tr("Nada selecionado"), "selectionTitle"));
        form->addRow(tr("Novo nó em X (m)"),
                     coordinate("newNodeX", "", [this](double x) { document_->addNode(x); }));
    } else if (nodes.size() == 1 && elements.isEmpty()) {
        const int id = *nodes.begin();
        form->addRow(value(tr("Nó N%1").arg(id), "selectionTitle"));
        form->addRow(tr("X (m)"), coordinate("nodeX", number(m.nodes().at(id).x),
                                             [this, id](double x) { document_->moveNode(id, x); }));
        form->addRow(tr("Y (m)"), value("0", "nodeY"));
        supportRows(nodes);
        hingeRow(nodes);
    } else if (elements.size() == 1 && nodes.isEmpty()) {
        const int id = *elements.begin();
        const auto& e = m.elements().at(id);
        form->addRow(value(tr("Elemento E%1").arg(id), "selectionTitle"));
        form->addRow(tr("Nós"), value(QString("N%1 – N%2").arg(e.start).arg(e.end), "elementNodes"));
        form->addRow(tr("Comprimento (m)"), value(number(m.length(id)), "elementLength"));
        propertyRows();
        if (e.material && e.section) {
            const double ei = m.materials().at(e.material).e * m.sections().at(e.section).inertia;
            form->addRow(tr("EI (kN·m²)"), value(number(units::toKilo(ei)), "elementEI"));
        }
    } else {
        form->addRow(value(tr("%1 nó(s), %2 elemento(s)").arg(nodes.size()).arg(elements.size()), "selectionTitle"));
        if (nodes.isEmpty()) {
            const double first = m.length(*elements.begin());
            bool same = true;
            for (int id : elements) same = same && std::abs(m.length(id) - first) <= model::kCoincidence;
            form->addRow(tr("Comprimento (m)"), value(same ? number(first) : tr("Valores variados"), "elementLength"));
            propertyRows();
        } else if (elements.isEmpty()) {
            supportRows(nodes);
            hingeRow(nodes);
        }
    }
}
}
