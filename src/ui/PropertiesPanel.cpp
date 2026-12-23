#include "ui/PropertiesPanel.h"

#include "core/units/Number.h"
#include "visualization/Symbols.h"

#include <algorithm>
#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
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

QLabel* spatialHint() {
    auto* hint = value(QObject::tr("Apoios e cargas em 3D chegam na próxima entrega."), "spatialHint");
    hint->setWordWrap(true);
    return hint;
}

// Como o apoio é desenhado. A barra de exemplo sai para o lado livre.
class SupportPreview : public QWidget {
public:
    SupportPreview(model::Support support, model::Facing facing) : support_(support), facing_(facing) {
        setObjectName("supportPreview");
        setMinimumSize(150, 96);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.fillRect(rect(), Qt::white);
        p.setRenderHint(QPainter::Antialiasing);
        const QPointF node(width() / 2.0, facing_ == model::Facing::Up ? 56 : 40);
        p.setPen(QPen(QColor(35, 40, 50), 4));
        const QPointF bar = facing_ == model::Facing::Right ? QPointF(-60, 0) : QPointF(60, 0);
        p.drawLine(node, node + bar);
        drawSupport(p, node, support_, facing_);
        p.setPen(QPen(QColor(35, 40, 50), 2));
        p.setBrush(Qt::white);
        p.drawEllipse(node, 5, 5);
    }

private:
    model::Support support_;
    model::Facing facing_;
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
        // Viga de concreto: de qual detalhamento faz parte e o botão para abrir.
        QSet<int> details;
        bool horizontal = true;
        for (int id : document_->selectedElements()) {
            horizontal = horizontal && m.level(id);
            details.insert(m.detailOf(id));
        }
        if (!horizontal || !m.planar()) return;
        QString state = tr("Sem detalhamento");
        if (details.size() == 1 && *details.begin()) state = QString("V%1").arg(*details.begin());
        else if (details.size() > 1) state = tr("Valores variados");
        form->addRow(tr("Detalhamento"), value(state, "elementDetail"));
        auto* open = new QPushButton(tr("Detalhar viga (D)"));
        open->setObjectName("elementDetailButton");
        connect(open, &QPushButton::clicked, this, [this] { emit detailRequested(); });
        form->addRow(open);
    };

    const auto& loads = document_->selectedLoads();
    const auto& supports = document_->selectedSupports();

    // Três travamentos independentes. ids vazio configura o apoio da ferramenta.
    const auto supportRows = [&](const QSet<int>& ids) {
        using Direction = bool model::Support::*;
        const std::tuple<const char*, const char*, Direction> rows[] = {
            {"lockX", "Travar X (horizontal)", &model::Support::ux},
            {"lockY", "Travar Z (vertical)", &model::Support::uy},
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
        if (same) {
            // Ainda sem nó: a ponta esquerda de uma viga.
            const bool left = (first.ux && !first.uy) || (first.ux && first.rz);
            const auto facing = !ids.isEmpty() ? m.supportFacing(*ids.begin())
                                : left         ? model::Facing::Left
                                               : model::Facing::Down;
            form->addRow(new SupportPreview(first, facing));
        }
        const bool any = std::any_of(ids.begin(), ids.end(), [&](int id) { return m.supports().count(id) > 0; });
        if (any) {
            auto* turn = new QPushButton(tr("Girar 90° (G)"));
            turn->setObjectName("rotateSupport");
            turn->setToolTip(tr("Gira o desenho do apoio. Se ele trava uma só direção, ela gira junto."));
            connect(turn, &QPushButton::clicked, this, [this, ids] { document_->rotateSupports(ids); });
            form->addRow(turn);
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
        const auto first = m.loads().at(*loads.begin());
        const auto type = first.type;
        bool sameType = true, sameSize = true, sameSense = true, sameAxis = true, sameEnd = true, sameOffset = true;
        const auto up = [](const model::Load& l) { return l.value != 0 ? l.value > 0 : l.endValue() > 0; };
        for (int id : loads) {
            const auto& l = m.loads().at(id);
            sameType = sameType && l.type == type;
            sameSize = sameSize && std::abs(std::abs(l.value) - std::abs(first.value)) < 1e-9;
            sameEnd = sameEnd && std::abs(std::abs(l.endValue()) - std::abs(first.endValue())) < 1e-9;
            sameSense = sameSense && up(l) == up(first);
            sameAxis = sameAxis && l.direction == first.direction;
            sameOffset = sameOffset && l.offset == first.offset;
        }
        if (!sameType) return;
        const QString unit = type == model::LoadType::PointForce ? "kN"
                             : type == model::LoadType::PointMoment ? "kN·m" : "kN/m";
        const bool spread = type == model::LoadType::Distributed;
        auto* size = coordinate("loadMagnitude",
                                sameSize ? number(units::toKilo(std::abs(first.value))) : QString(), [this](double v) {
                                    // Zero só vale para a ponta de uma carga triangular.
                                    document_->editSelectedLoads([v](model::Load& l) {
                                        const bool positive = l.value != 0 ? l.value > 0 : l.endValue() > 0;
                                        const double si = units::fromKilo(std::abs(v));
                                        l.value = positive ? si : -si;
                                    });
                                });
        size->setPlaceholderText(tr("Valores variados"));
        form->addRow(spread ? tr("Valor no início (%1)").arg(unit) : tr("Valor (%1)").arg(unit), size);
        if (spread) {
            auto* end = coordinate("loadEndValue",
                                   sameEnd ? number(units::toKilo(std::abs(first.endValue()))) : QString(),
                                   [this](double v) {
                                       document_->editSelectedLoads([v](model::Load& l) {
                                           const bool positive = l.value != 0 ? l.value > 0 : l.endValue() > 0;
                                           const double si = units::fromKilo(std::abs(v));
                                           l.valueEnd = positive ? si : -si;
                                       });
                                   });
            end->setPlaceholderText(tr("Valores variados"));
            form->addRow(tr("Valor no fim (%1)").arg(unit), end);
        }
        if (type != model::LoadType::PointMoment) {
            auto* axis = new QComboBox;
            axis->setObjectName("loadAxis");
            axis->addItem(tr("Vertical (Z)"), static_cast<int>(model::LoadDirection::Y));
            axis->addItem(tr("Horizontal (X)"), static_cast<int>(model::LoadDirection::X));
            axis->addItem(tr("Perpendicular à barra"), static_cast<int>(model::LoadDirection::Local));
            if (spread)
                axis->addItem(tr("Vertical por metro horizontal"),
                              static_cast<int>(model::LoadDirection::ProjectedY));
            if (sameAxis) axis->setCurrentIndex(axis->findData(static_cast<int>(first.direction)));
            else axis->setPlaceholderText(tr("Valores variados")), axis->setCurrentIndex(-1);
            connect(axis, &QComboBox::activated, this, [this, axis](int index) {
                const auto chosen = static_cast<model::LoadDirection>(axis->itemData(index).toInt());
                if (!document_->editSelectedLoads([chosen](model::Load& l) { l.direction = chosen; })) refresh();
            });
            form->addRow(tr("Direção"), axis);
        }
        auto* sense = new QComboBox;
        sense->setObjectName("loadDirection");
        if (type == model::LoadType::PointMoment) {
            sense->addItem(tr("Anti-horário"), true);
            sense->addItem(tr("Horário"), false);
        } else if (sameAxis && first.direction == model::LoadDirection::X) {
            sense->addItem(tr("Para a esquerda"), false);
            sense->addItem(tr("Para a direita"), true);
        } else if (sameAxis && first.direction == model::LoadDirection::Local) {
            sense->addItem(tr("Sentido −y da barra"), false);
            sense->addItem(tr("Sentido +y da barra"), true);
        } else {
            sense->addItem(tr("Para baixo"), false);
            sense->addItem(tr("Para cima"), true);
        }
        if (sameSense) sense->setCurrentIndex(sense->findData(up(first)));
        else sense->setPlaceholderText(tr("Valores variados")), sense->setCurrentIndex(-1);
        connect(sense, &QComboBox::activated, this, [this, sense](int index) {
            document_->setSelectedLoads(std::nullopt, sense->itemData(index).toBool());
        });
        form->addRow(tr("Sentido"), sense);
        if (type == model::LoadType::PointForce) {
            auto* offset = coordinate("loadOffset", sameOffset ? number(first.offset) : QString(), [this](double v) {
                document_->editSelectedLoads([v](model::Load& l) { l.offset = v; });
            });
            offset->setPlaceholderText(tr("Valores variados"));
            form->addRow(tr("Excentricidade (m)"), offset);
        }
        if (loads.size() != 1) return;
        const int id = *loads.begin();
        const auto [a, b] = m.loadEnds(id);
        const bool flat = m.horizontal();
        // Um campo por coordenada; em viga reta basta o X.
        const auto position = [&](const QString& label, const char* nameX, const char* nameY, model::Point at,
                                  std::function<void(model::Point)> apply) {
            form->addRow(tr("%1 X (m)").arg(label),
                         coordinate(nameX, number(at.x), [apply, at](double v) { apply({v, at.y}); }));
            if (!flat)
                form->addRow(tr("%1 Z (m)").arg(label),
                             coordinate(nameY, number(at.y), [apply, at](double v) { apply({at.x, v}); }));
        };
        if (spread) {
            position(tr("Início em"), "loadStart", "loadStartY", a,
                     [this, id, b = b](model::Point p) { document_->moveLoad(id, p, b); });
            position(tr("Fim em"), "loadEnd", "loadEndY", b,
                     [this, id, a = a](model::Point p) { document_->moveLoad(id, a, p); });
        } else {
            position(tr("Posição"), "loadPosition", "loadPositionY", a,
                     [this, id](model::Point p) { document_->moveLoad(id, p, p); });
        }
    };

    // Ligação semirrígida: rigidez à rotação; vazio ou zero é ligação rígida.
    const auto springRows = [&] {
        for (bool atStart : {true, false}) {
            const auto of = [&m, atStart](int id) {
                const auto& e = m.elements().at(id);
                return atStart ? e.springStart : e.springEnd;
            };
            const double first = of(*elements.begin());
            bool same = true, released = true;
            for (int id : elements) {
                const auto& e = m.elements().at(id);
                same = same && of(id) == first;
                released = released && ((atStart ? e.releaseStart : e.releaseEnd) & model::kReleaseMoment);
            }
            const QString text = same && first > 0 ? number(units::toKilo(first)) : QString();
            auto* edit = new QLineEdit(text);
            edit->setObjectName(atStart ? "springStart" : "springEnd");
            edit->setPlaceholderText(!same ? tr("Valores variados") : released ? tr("momento liberado") : tr("rígida"));
            connect(edit, &QLineEdit::editingFinished, this, [this, edit, text, elements, atStart] {
                if (edit->text() == text) return;
                const QString typed = edit->text();
                edit->setText(text);
                const auto v = typed.trimmed().isEmpty() ? std::optional<double>(0)
                                                         : units::parseDecimal(typed.toStdString());
                if (v) document_->setSpring(elements, atStart, units::fromKilo(*v));
                else emit document_->message(tr("Número inválido: %1").arg(typed));
            });
            form->addRow(atStart ? tr("Mola no início (kN·m/rad)") : tr("Mola no fim (kN·m/rad)"), edit);
        }
    };

    // Viga, pilar ou barra inclinada, pela direção.
    const auto memberKind = [&m](int id) {
        return m.level(id) ? tr("Viga") : m.vertical(id) ? tr("Pilar") : tr("Barra inclinada");
    };

    // Ligações liberadas nas pontas das barras selecionadas.
    const auto releaseRows = [&] {
        const std::pair<unsigned, const char*> kinds[] = {{model::kReleaseMoment, "Momento"},
                                                          {model::kReleaseShear, "Cortante"},
                                                          {model::kReleaseAxial, "Normal"}};
        const char* codes[] = {"M", "V", "N"};
        for (bool atStart : {true, false}) {
            form->addRow(new QLabel(atStart ? tr("Liberar no início:") : tr("Liberar no fim:")));
            auto* line = new QWidget;
            auto* boxes = new QHBoxLayout(line);
            boxes->setContentsMargins(0, 0, 0, 0);
            for (int k = 0; k < 3; ++k) {
                const unsigned bit = kinds[k].first;
                auto* check = new QCheckBox(QString::fromUtf8(kinds[k].second));
                check->setObjectName(QString("release%1%2").arg(atStart ? "Start" : "End", codes[k]));
                int count = 0;
                for (int id : elements) {
                    const auto& e = m.elements().at(id);
                    count += ((atStart ? e.releaseStart : e.releaseEnd) & bit) != 0;
                }
                if (count && count < elements.size()) {
                    check->setTristate(true);
                    check->setCheckState(Qt::PartiallyChecked);
                } else {
                    check->setChecked(count > 0);
                }
                const QSet<int> ids = elements;
                connect(check, &QCheckBox::clicked, this, [this, check, ids, atStart, bit] {
                    if (!document_->setRelease(ids, atStart, bit, check->checkState() != Qt::Unchecked)) refresh();
                });
                boxes->addWidget(check);
            }
            form->addRow(line);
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
        auto* x = new QLineEdit;
        x->setObjectName("newNodeX");
        auto* y = new QLineEdit("0");
        y->setObjectName("newNodeY");
        auto* deep = new QLineEdit("0");
        deep->setObjectName("newNodeDepth");
        auto* create = new QPushButton(tr("Criar nó"));
        create->setObjectName("createNode");
        const auto add = [this, x, y, deep] {
            const auto px = units::parseDecimal(x->text().toStdString());
            const auto py = units::parseDecimal(y->text().toStdString());
            const auto pd = units::parseDecimal(deep->text().toStdString());
            if (px && py && pd) document_->addNode3d({*px, *pd, *py});
            else emit document_->message(tr("Número inválido nas coordenadas do nó."));
        };
        connect(x, &QLineEdit::returnPressed, this, add);
        connect(y, &QLineEdit::returnPressed, this, add);
        connect(deep, &QLineEdit::returnPressed, this, add);
        connect(create, &QPushButton::clicked, this, add);
        form->addRow(tr("Novo nó em X (m)"), x);
        form->addRow(tr("Novo nó em Y (m)"), deep);
        form->addRow(tr("Novo nó em Z (m)"), y);
        form->addRow(create);
    } else if (nodes.size() == 1 && elements.isEmpty()) {
        const int id = *nodes.begin();
        form->addRow(value(tr("Nó N%1").arg(id), "selectionTitle"));
        const auto at = m.point3d(id);
        form->addRow(tr("X (m)"), coordinate("nodeX", number(at.x), [this, id, at](double x) {
                         document_->moveNode3d(id, {x, at.y, at.z});
                     }));
        form->addRow(tr("Y (m)"), coordinate("nodeDepth", number(at.y), [this, id, at](double y) {
                         document_->moveNode3d(id, {at.x, y, at.z});
                     }));
        form->addRow(tr("Z (m)"), coordinate("nodeY", number(at.z), [this, id, at](double z) {
                         document_->moveNode3d(id, {at.x, at.y, z});
                     }));
        if (m.planar()) {
            supportRows(nodes);
            hingeRow(nodes);
        } else {
            form->addRow(spatialHint());
        }
    } else if (elements.size() == 1 && nodes.isEmpty()) {
        const int id = *elements.begin();
        const auto& e = m.elements().at(id);
        form->addRow(value(tr("Elemento E%1").arg(id), "selectionTitle"));
        form->addRow(tr("Tipo"), value(memberKind(id), "elementKind"));
        form->addRow(tr("Nós"), value(QString("N%1 – N%2").arg(e.start).arg(e.end), "elementNodes"));
        form->addRow(tr("Comprimento (m)"), value(number(m.length(id)), "elementLength"));
        propertyRows();
        releaseRows();
        springRows();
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
            releaseRows();
            springRows();
        } else if (elements.isEmpty()) {
            if (m.planar()) {
                supportRows(nodes);
                hingeRow(nodes);
            } else {
                form->addRow(spatialHint());
            }
        }
    }
}
}
