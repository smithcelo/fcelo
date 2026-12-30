#include "ui/PropertiesPanel.h"

#include "core/units/Number.h"
#include "ui/ActionDialogs.h"
#include "ui/PresetItems.h"
#include "ui/ResultsText.h"
#include "ui/SlabBearing.h"
#include "visualization/Symbols.h"

#include <algorithm>
#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QToolButton>
#include <QMenu>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>
#include <cmath>
#include <numbers>

namespace viga::ui {
namespace {
QString number(double v) { return QString::fromStdString(units::formatDecimal(v)); }

QLabel* value(const QString& text, const char* name) {
    auto* label = new QLabel(text);
    label->setObjectName(name);
    return label;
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

void PropertiesPanel::setSpatial(bool spatial) {
    if (spatial_ == spatial) return;
    spatial_ = spatial;
    emit newSupportChanged(newSupport());
    refresh();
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
    connect(document_, &Document::resultsChanged, this, &PropertiesPanel::refresh);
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
        Q_UNUSED(library);
        if (material) addMaterials(box, m);
        else addSections(box, m);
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
    // Grupos de exibição: um menu com caixas, porque a peça pode estar em vários.
    const auto groupRow = [&](const std::vector<std::vector<int>>& memberships) {
        auto* button = new QToolButton;
        button->setObjectName("elementGroup");
        button->setPopupMode(QToolButton::InstantPopup);
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        button->setToolTip(tr("Marque quantos quiser. Servem para mostrar, ocultar e selecionar (aba Grupos). Não mudam o cálculo."));
        auto* menu = new QMenu(button);
        std::vector<std::pair<QString, int>> named;
        for (const auto& [id, name] : m.groups()) named.emplace_back(QString::fromStdString(name), id);
        sortByName(named);
        QStringList in;
        for (const auto& [name, id] : named) {
            const auto count = std::count_if(memberships.begin(), memberships.end(),
                                             [id = id](const auto& all) { return std::find(all.begin(), all.end(), id) != all.end(); });
            const bool every = count == static_cast<std::ptrdiff_t>(memberships.size());
            if (count) in << (every ? name : tr("%1 (parte)").arg(name));
            auto* entry = menu->addAction(count && !every ? tr("%1 (parte das escolhidas)").arg(name) : name);
            entry->setObjectName(QString("group%1").arg(id));
            entry->setCheckable(true);
            entry->setChecked(every);
            connect(entry, &QAction::triggered, this, [this, id = id, every] {
                // Só depois de o menu fechar: mudar o grupo refaz este painel.
                QMetaObject::invokeMethod(this, [this, id, every] { document_->joinGroup(id, !every); }, Qt::QueuedConnection);
            });
        }
        if (!named.empty()) menu->addSeparator();
        auto* fresh = menu->addAction(tr("Novo grupo..."));
        fresh->setObjectName("groupFresh");
        connect(fresh, &QAction::triggered, this, [this] { QMetaObject::invokeMethod(this, [this] { emit newGroupRequested(); }, Qt::QueuedConnection); });
        button->setMenu(menu);
        button->setText(in.isEmpty() ? tr("Nenhum") : in.join(", "));
        form->addRow(tr("Grupos"), button);
    };
    // Campo numérico de lajes e sapatas: vazio com valores diferentes entre as escolhidas.
    const auto shared = [&](const char* name, const QString& label, const std::vector<double>& values,
                            const std::function<void(double)>& apply) {
        const bool same = std::all_of(values.begin(), values.end(), [&](double v) { return std::abs(v - values[0]) < 1e-9; });
        auto* edit = coordinate(name, same ? number(values[0]) : QString(), apply);
        if (!same) edit->setPlaceholderText(tr("variados"));
        form->addRow(label, edit);
    };
    const auto concreteRow = [&](const char* name, const QSet<int>& used, const std::function<void(int)>& apply) {
        auto* box = new QComboBox;
        box->setObjectName(name);
        box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        addConcretes(box, m);
        const int at = used.size() == 1 ? box->findData(*used.begin()) : -1;
        if (at < 0) {
            const QString text = used.size() > 1 ? tr("Valores variados")
                                                 : QString::fromStdString(m.materials().at(*used.begin()).name);
            box->insertItem(0, text, 0);
        }
        box->setCurrentIndex(std::max(at, 0));
        connect(box, &QComboBox::activated, this, [box, apply](int index) {
            if (const int id = box->itemData(index).toInt()) apply(id);
        });
        form->addRow(tr("Concreto"), box);
    };
    if (const auto& chosen = document_->selectedSlabs(); !chosen.isEmpty()) {
        std::vector<int> ids(chosen.begin(), chosen.end());
        std::sort(ids.begin(), ids.end());
        QStringList names;
        for (int id : ids) names << QString("L%1").arg(id);
        form->addRow(value(tr("Laje %1").arg(names.size() > 6 ? tr("(%1 escolhidas)").arg(names.size())
                                                              : names.join(", ")), "selectionTitle"));
        const auto values = [&](auto field, double factor) {
            std::vector<double> out;
            for (int id : ids) out.push_back(m.slabs().at(id).*field / factor);
            return out;
        };
        const auto change = [this, chosen](auto field, double factor) {
            return [this, chosen, field, factor](double v) {
                document_->changeSlabs(chosen, [=](model::Slab& slab) { slab.*field = v * factor; });
            };
        };
        shared("slabPanelLive", tr("Sobrecarga de uso (kN/m²)"), values(&model::Slab::live, 1e3), change(&model::Slab::live, 1e3));
        shared("slabPanelFinishes", tr("Revestimento (kN/m²)"), values(&model::Slab::finishes, 1e3),
               change(&model::Slab::finishes, 1e3));
        QSet<int> kinds;
        for (int id : ids) kinds << static_cast<int>(m.slabs().at(id).kind);
        if (kinds.size() == 1 && *kinds.begin()) {
            const auto& r = m.slabs().at(ids.front()).ribs;
            auto* type = value(slabKindName(m.slabs().at(ids.front()).kind), "slabPanelKind");
            form->addRow(tr("Tipo"), type);
            if (ids.size() == 1)
                form->addRow(tr("Nervuras"), value(tr("%1 a cada %2 cm, capa de %3").arg(number(r.width * 100), number(r.spacing * 100), number(r.topping * 100)), "slabPanelRibs"));
        }
        if (kinds.size() == 1 && !*kinds.begin()) {
            // Em que vigas a maciça se apoia.
            auto* box = new QComboBox;
            box->setObjectName("slabPanelBearing");
            addSlabBearings(box);
            QSet<int> ways;
            for (int id : ids) ways << m.slabs().at(id).way;
            box->setCurrentIndex(ways.size() == 1 ? box->findData(*ways.begin()) : -1);
            connect(box, &QComboBox::activated, this, [this, chosen, box] {
                const int way = box->currentData().toInt();
                document_->changeSlabs(chosen, [way](model::Slab& slab) { slab.way = way; });
            });
            form->addRow(tr("Apoio"), box);
        }
        shared("slabPanelThickness", kinds.contains(0) ? tr("Espessura h (cm)") : tr("Altura total h (cm)"), values(&model::Slab::thickness, 1e-2),
               change(&model::Slab::thickness, 1e-2));
        shared("slabPanelEdge", tr("Carga na borda livre (kN/m)"), values(&model::Slab::edgeLoad, 1e3), change(&model::Slab::edgeLoad, 1e3));
        QSet<int> materials;
        std::vector<std::vector<int>> groups;
        for (int id : ids) materials << m.slabs().at(id).material, groups.push_back(groupsOf(m.slabs().at(id)));
        concreteRow("slabPanelMaterial", materials, [this, chosen](int material) {
            document_->changeSlabs(chosen, [material](model::Slab& slab) { slab.material = material; });
        });
        groupRow(groups);
        if (ids.size() == 1)
            for (const auto& d : document_->slabDesigns())
                if (d.id == ids.front() && d.errors.empty()) {
                    form->addRow(tr("Peso próprio (kN/m²)"), value(number(std::round(d.self / 10) / 100), "slabPanelSelf"));
                    form->addRow(tr("Carga total (kN/m²)"), value(number(std::round(d.load / 10) / 100), "slabPanelTotal"));
                    form->addRow(tr("Situação"), value(d.ok() ? tr("atende") : tr("não atende"), "slabPanelState"));
                }
        auto* hint = new QLabel(tr("Permanente: revestimento e peso próprio. Acidental: sobrecarga. Depois de mudar, "
                                   "calcule de novo (F5)."));
        hint->setWordWrap(true);
        form->addRow(hint);
        if (std::any_of(ids.begin(), ids.end(), [&](int id) { return !m.slabs().at(id).openings.empty(); })) {
            auto* fill = new QPushButton(tr("Fechar as aberturas"));
            fill->setObjectName("slabPanelFill");
            connect(fill, &QPushButton::clicked, this, [this, chosen] {
                document_->changeSlabs(chosen, [](model::Slab& slab) { slab.openings.clear(); });
            });
            form->addRow(fill);
        }
        auto* open = new QPushButton(tr("Abrir lajes (L)"));
        open->setObjectName("slabPanelOpen");
        connect(open, &QPushButton::clicked, this, [this] { emit slabsRequested(); });
        form->addRow(open);
        return;
    }
    if (const auto& chosen = document_->selectedFootings(); !chosen.isEmpty()) {
        std::vector<int> ids(chosen.begin(), chosen.end());
        std::sort(ids.begin(), ids.end());
        QStringList names;
        for (int id : ids) names << QString::fromStdString(foundations::nameOf(m.footings().at(id)));
        form->addRow(value(tr("Fundação %1").arg(names.size() > 6 ? tr("(%1 escolhidas)").arg(names.size())
                                                                : names.join(", ")), "selectionTitle"));
        const auto row = [&](const char* name, const QString& label, double model::Footing::*field, double factor) {
            std::vector<double> out;
            for (int id : ids) out.push_back(m.footings().at(id).*field / factor);
            shared(name, label, out, [this, chosen, field, factor](double v) {
                document_->changeFootings(chosen, [=](model::Footing& f) { f.*field = v * factor; });
            });
        };
        using model::FootingKind;
        const auto every = [&](auto test) { return std::all_of(ids.begin(), ids.end(), [&](int id) { return test(m.footings().at(id)); }); };
        const bool caps = every([](const auto& f) { return f.kind == FootingKind::PileCap; });
        const bool shallow = every([](const auto& f) { return f.kind != FootingKind::PileCap; });
        const bool girders = every([](const auto& f) { return f.kind == FootingKind::Boundary || f.kind == FootingKind::Combined || f.kind == FootingKind::Strip; });
        if (shallow) {
            row("footingPanelA", tr("Lado em X (cm)"), &model::Footing::a, 1e-2);
            row("footingPanelB", tr("Lado em Y (cm)"), &model::Footing::b, 1e-2);
        }
        row("footingPanelH", girders ? tr("Altura da aba h (cm)") : tr("Altura h (cm)"), &model::Footing::h, 1e-2);
        if (girders) {
            row("footingPanelBeamWidth", tr("Largura da viga (cm)"), &model::Footing::beamWidth, 1e-2);
            row("footingPanelBeamHeight", tr("Altura da viga (cm)"), &model::Footing::beamHeight, 1e-2);
        }
        if (caps) {
            row("footingPanelPile", tr("Diâmetro das estacas (cm)"), &model::Footing::pileDiameter, 1e-2);
            row("footingPanelSpacing", tr("Entre eixos (cm)"), &model::Footing::pileSpacing, 1e-2);
            row("footingPanelLoad", tr("Carga por estaca (kN)"), &model::Footing::pileLoad, 1e3);
        }
        row("footingPanelDepth", tr("Profundidade da base (cm)"), &model::Footing::depth, 1e-2);
        if (shallow) row("footingPanelSoil", tr("Tensão admissível (kPa)"), &model::Footing::soil, 1e3);
        if (every([](const auto& f) { return f.kind == FootingKind::Isolated || f.elastic(); })) {
            row("footingPanelSubgrade", tr("Reação do solo kv (kN/m³)"), &model::Footing::subgrade, 1e3);
            if (!document_->analysisOptions().soil &&
                every([](const auto& f) { return f.kind == FootingKind::Isolated; })) {
                form->itemAt(form->rowCount() - 1, QFormLayout::FieldRole)->widget()->setEnabled(false);
                auto* off = new QLabel(tr("Solo ignorado. Para usar o kv, ligue em Considerações."));
                off->setObjectName("footingPanelSoilOff");
                off->setWordWrap(true);
                form->addRow(off);
            }
        }
        QSet<int> materials;
        std::vector<std::vector<int>> groups;
        for (int id : ids) materials << m.footings().at(id).material, groups.push_back(groupsOf(m.footings().at(id)));
        concreteRow("footingPanelMaterial", materials, [this, chosen](int material) {
            document_->changeFootings(chosen, [material](model::Footing& f) { f.material = material; });
        });
        groupRow(groups);
        if (ids.size() == 1) {
            const auto& d = document_->footingDesigns().at(ids.front());
            if (d.errors.empty() && caps)
                form->addRow(tr("Estaca mais carregada (kN)"), value(number(std::round(d.pilePeak / 1000)), "footingPanelPeak"));
            else if (d.errors.empty())
                form->addRow(tr("Tensão no solo (kPa)"), value(number(std::round(d.peak / 1000)), "footingPanelPeak"));
            if (!d.settlements.empty() || (d.errors.empty() && d.settlement > 0))
                form->addRow(tr("Recalque (mm)"), value(number(std::round(d.settlement * 1e4) / 10), "footingPanelSettlement"));
            auto* state = value(!d.errors.empty()     ? QString::fromStdString(d.errors.front())
                                : !d.failures.empty() ? QString::fromStdString(d.failures.front())
                                                      : tr("atende"), "footingPanelState");
            state->setWordWrap(true);
            form->addRow(tr("Situação"), state);
        }
        auto* open = new QPushButton(tr("Abrir fundações (B)"));
        open->setObjectName("footingPanelOpen");
        connect(open, &QPushButton::clicked, this, [this] { emit footingsRequested(); });
        form->addRow(open);
        return;
    }
    if (const auto& chosen = document_->selectedWorks(); !chosen.isEmpty()) {
        QStringList names;
        for (const auto& d : document_->workDesigns())
            if (chosen.contains(d.id)) names << QString::fromStdString(d.name);
        auto* title = value(names.join(", "), "selectionTitle");
        title->setWordWrap(true);
        form->addRow(title);
        for (const auto& d : document_->workDesigns())
            if (chosen.size() == 1 && chosen.contains(d.id)) {
                const auto cells = workCells(m, d);
                for (const auto& [label, at] : {std::pair{tr("Medidas"), 1}, std::pair{tr("Situação"), 4}}) {
                    auto* line = value(cells[at], at == 1 ? "workPanelSize" : "workPanelState");
                    line->setWordWrap(true);
                    form->addRow(label, line);
                }
            }
        auto* open = new QPushButton(tr("Abrir muros, reservatórios e consolos"));
        open->setObjectName("workPanelOpen");
        connect(open, &QPushButton::clicked, this, [this] { emit worksRequested(); });
        form->addRow(open);
        return;
    }
    if (const auto& chosen = document_->selectedStairs(); !chosen.isEmpty()) {
        std::vector<int> ids(chosen.begin(), chosen.end());
        std::sort(ids.begin(), ids.end(), std::greater<>());
        QStringList names;
        QSet<int> stairs, materials;
        std::vector<std::vector<int>> groups;
        for (int id : ids) {
            names << (id > 0 ? QString("ESC%1").arg(id) : QString("EL%1").arg(-id));
            groups.push_back(id > 0 ? groupsOf(m.stairs().at(id)) : groupsOf(m.elevators().at(-id)));
            if (id > 0) stairs << id, materials << m.stairs().at(id).material;
        }
        auto* title = value(names.join(", "), "selectionTitle");
        title->setWordWrap(true);
        form->addRow(title);
        if (stairs.size() == chosen.size()) {
            const auto line = [&](const char* name, const QString& label, double model::Stair::*field, double factor) {
                std::vector<double> out;
                for (int id : ids) out.push_back(m.stairs().at(id).*field / factor);
                shared(name, label, out, [this, stairs, field, factor](double v) {
                    document_->changeStairs(stairs, [=](model::Stair& s) { s.*field = v * factor; });
                });
            };
            line("stairPanelLive", tr("Sobrecarga de uso (kN/m²)"), &model::Stair::live, 1e3);
            line("stairPanelFinishes", tr("Revestimento (kN/m²)"), &model::Stair::finishes, 1e3);
            line("stairPanelThickness", tr("Espessura h (cm)"), &model::Stair::thickness, 1e-2);
            concreteRow("stairPanelMaterial", materials, [this, stairs](int material) {
                document_->changeStairs(stairs, [material](model::Stair& s) { s.material = material; });
            });
        }
        groupRow(groups);
        if (ids.size() == 1) {
            QString text = tr("atende");
            for (const auto& d : document_->stairDesigns())
                if (d.id == ids.front() && !d.ok()) text = QString::fromStdString(d.errors.empty() ? d.failures.front() : d.errors.front());
            for (const auto& c : document_->elevatorChecks())
                if (-c.id == ids.front()) text = c.ok() ? tr("certo") : QString::fromStdString(c.errors.front());
            auto* state = value(text, "stairPanelState");
            state->setWordWrap(true);
            form->addRow(tr("Situação"), state);
        }
        auto* open = new QPushButton(tr("Abrir escadas e elevadores (U)"));
        open->setObjectName("stairPanelOpen");
        connect(open, &QPushButton::clicked, this, [this] { emit stairsRequested(); });
        form->addRow(open);
        return;
    }
    const auto propertyRows = [&] {
        form->addRow(tr("Material"), chooser("elementMaterial", m.materials(), true));
        form->addRow(tr("Seção"), chooser("elementSection", m.sections(), false));
        std::vector<std::vector<int>> groups;
        for (int id : document_->selectedElements()) groups.push_back(groupsOf(m.elements().at(id)));
        groupRow(groups);
        // Barra de aço: quanto usa do que resiste.
        const auto& chosen = document_->selectedElements();
        if (std::all_of(chosen.begin(), chosen.end(), [&](int id) { return metal::isSteel(m, id); })) {
            const metal::MemberDesign* worst = nullptr;
            for (int id : chosen)
                if (const auto* d = document_->steelAt(id); d && (!worst || std::pair(d->ok(), -d->ratio) < std::pair(worst->ok(), -worst->ratio))) worst = d;
            const auto cells = worst ? steelCells(*worst) : QStringList{};
            auto* use = value(!worst ? tr("calcule (F5)") : worst->verified() ? cells[3] + (worst->checks.empty() ? QString() : " · " + QString::fromStdString(worst->checks.front().name)) : cells[6], "steelPanelUse");
            use->setWordWrap(true);
            form->addRow(chosen.size() > 1 ? tr("Uso, na pior") : tr("Uso"), use);
            auto* open = new QPushButton(tr("Barras de aço (D)"));
            open->setObjectName("steelPanelOpen");
            connect(open, &QPushButton::clicked, this, [this] { emit detailRequested(); });
            form->addRow(open);
            return;
        }
        // Concreto armado: de qual detalhamento faz parte e o botão para abrir.
        QSet<int> details;
        bool horizontal = true, upright = true;
        for (int id : document_->selectedElements()) {
            horizontal = horizontal && m.level(id);
            upright = upright && m.vertical(id);
            details.insert(m.detailOf(id));
        }
        if (!horizontal && !upright) return;
        QString state = tr("Sem detalhamento");
        if (details.size() == 1 && *details.begin())
            state = QString::fromStdString(m.elementNames(m.details().at(*details.begin()).elements));
        else if (details.size() > 1) state = tr("Valores variados");
        form->addRow(tr("Detalhamento"), value(state, "elementDetail"));
        auto* open = new QPushButton(upright ? tr("Detalhar pilar (D)") : tr("Detalhar viga (D)"));
        open->setObjectName("elementDetailButton");
        connect(open, &QPushButton::clicked, this, [this] { emit detailRequested(); });
        form->addRow(open);
    };

    const auto& loads = document_->selectedLoads();
    const auto& supports = document_->selectedSupports();

    using Direction = bool model::Support::*;
    // Na vista 3D, seis travas e atalhos para os apoios comuns.
    const auto spatialSupportRows = [&](const QSet<int>& ids) {
        const std::tuple<const char*, QString, Direction> rows[] = {
            {"lockX", tr("Travar X"), &model::Support::ux},
            {"lockDepth", tr("Travar Y"), &model::Support::ud},
            {"lockY", tr("Travar Z (vertical)"), &model::Support::uy},
            {"lockRX", tr("Travar giro em X"), &model::Support::rx},
            {"lockR", tr("Travar giro em Y"), &model::Support::rz},
            {"lockRZ", tr("Travar giro em Z"), &model::Support::rv}};
        const auto of = [&](int id) { return m.supports().count(id) ? m.supports().at(id) : model::Support{}; };
        const model::Support first = ids.isEmpty() ? newSupport3d_ : of(*ids.begin());
        bool same = true;
        for (int id : ids) same = same && of(id) == first;
        form->addRow(value(ids.isEmpty() ? tr("Novo apoio") : tr("Travamentos"), "supportTitle"));
        for (const auto& [name, text, direction] : rows) {
            auto* check = new QCheckBox(text);
            check->setObjectName(name);
            int locked = 0;
            for (int id : ids) locked += of(id).*direction;
            if (locked && locked < ids.size()) {
                check->setTristate(true);
                check->setCheckState(Qt::PartiallyChecked);
            } else {
                check->setChecked(ids.isEmpty() ? first.*direction : locked > 0);
            }
            connect(check, &QCheckBox::clicked, this, [this, check, ids, direction = direction] {
                const bool lock = check->checkState() != Qt::Unchecked;
                if (ids.isEmpty()) {
                    newSupport3d_.*direction = lock;
                    emit newSupportChanged(newSupport3d_);
                    refresh();
                } else if (!document_->setRestraint(ids, direction, lock)) {
                    refresh();
                } else {
                    document_->select(ids, {});
                }
            });
            form->addRow(check);
        }
        form->addRow(value(same ? supportName(first) : tr("Valores variados"), "supportName"));
        const std::tuple<const char*, QString, model::Support> presets[] = {
            {"presetFixed", tr("Engaste (tudo)"), model::kFixed3d},
            {"presetPinned", tr("Articulado (X, Y, Z)"), model::kPinned3d},
            {"presetNone", tr("Sem apoio"), model::Support{}}};
        for (const auto& [name, text, support] : presets) {
            auto* button = new QPushButton(text);
            button->setObjectName(name);
            connect(button, &QPushButton::clicked, this, [this, ids, support = support] {
                if (ids.isEmpty()) {
                    newSupport3d_ = support;
                    emit newSupportChanged(newSupport3d_);
                    refresh();
                } else if (document_->setSupport(ids, support)) {
                    document_->select(ids, {});
                }
            });
            form->addRow(button);
        }
    };

    // Três travamentos independentes. ids vazio configura o apoio da ferramenta.
    const auto supportRows = [&](const QSet<int>& ids) {
        if (spatial_) {
            spatialSupportRows(ids);
            return;
        }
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
        if (same && first.outOfPlane()) {
            auto* note = value(tr("Há também travas fora do plano: veja na vista 3D (T)."), "supportOutOfPlane");
            note->setWordWrap(true);
            form->addRow(note);
        }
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
        bool sameTurn = true;
        const auto up = [](const model::Load& l) { return l.value != 0 ? l.value > 0 : l.endValue() > 0; };
        for (int id : loads) {
            const auto& l = m.loads().at(id);
            sameType = sameType && l.type == type;
            sameSize = sameSize && std::abs(std::abs(l.value) - std::abs(first.value)) < 1e-9;
            sameEnd = sameEnd && std::abs(std::abs(l.endValue()) - std::abs(first.endValue())) < 1e-9;
            sameSense = sameSense && up(l) == up(first);
            sameAxis = sameAxis && l.direction == first.direction;
            sameTurn = sameTurn && l.axis == first.axis;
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
            if (spatial_ || first.direction == model::LoadDirection::Depth)
                axis->addItem(tr("Horizontal (Y)"), static_cast<int>(model::LoadDirection::Depth));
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
        if (type == model::LoadType::PointMoment && (spatial_ || first.axis != model::MomentAxis::Front)) {
            auto* around = new QComboBox;
            around->setObjectName("loadMomentAxis");
            around->addItem(tr("Em torno de Y (de frente)"), static_cast<int>(model::MomentAxis::Front));
            around->addItem(tr("Em torno de X"), static_cast<int>(model::MomentAxis::X));
            around->addItem(tr("Em torno de Z"), static_cast<int>(model::MomentAxis::Z));
            if (sameTurn) around->setCurrentIndex(around->findData(static_cast<int>(first.axis)));
            else around->setPlaceholderText(tr("Valores variados")), around->setCurrentIndex(-1);
            connect(around, &QComboBox::activated, this, [this, around](int index) {
                const auto chosen = static_cast<model::MomentAxis>(around->itemData(index).toInt());
                if (!document_->editSelectedLoads([chosen](model::Load& l) { l.axis = chosen; })) refresh();
            });
            form->addRow(tr("Eixo"), around);
        }
        auto* sense = new QComboBox;
        sense->setObjectName("loadDirection");
        if (type == model::LoadType::PointMoment && sameTurn && first.axis != model::MomentAxis::Front) {
            sense->addItem(tr("Positivo (mão direita)"), true);
            sense->addItem(tr("Negativo"), false);
        } else if (type == model::LoadType::PointMoment) {
            sense->addItem(tr("Anti-horário"), true);
            sense->addItem(tr("Horário"), false);
        } else if (sameAxis && first.direction == model::LoadDirection::X) {
            sense->addItem(tr("Para a esquerda"), false);
            sense->addItem(tr("Para a direita"), true);
        } else if (sameAxis && first.direction == model::LoadDirection::Depth) {
            sense->addItem(tr("No sentido de −Y"), false);
            sense->addItem(tr("No sentido de +Y"), true);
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
        {
            // Natureza: decide em que combinações a carga entra.
            bool same = true;
            for (int id : loads) same = same && m.loads().at(id).action == first.action;
            auto* nature = new QComboBox;
            nature->setObjectName("loadAction");
            nature->setToolTip(tr("Define como a carga entra nas combinações (Analisar > Ações e combinações)."));
            fillActions(nature, spatial_ || first.action >= model::Action::WindYPlus);
            if (same) nature->setCurrentIndex(nature->findData(static_cast<int>(first.action)));
            else nature->setPlaceholderText(tr("Valores variados")), nature->setCurrentIndex(-1);
            connect(nature, &QComboBox::activated, this, [this, nature](int index) {
                const auto chosen = static_cast<model::Action>(nature->itemData(index).toInt());
                if (!document_->editSelectedLoads([chosen](model::Load& l) { l.action = chosen; })) refresh();
            });
            form->addRow(tr("Natureza"), nature);
            if (loads.size() == 1 && first.origin != model::LoadOrigin::User)
                form->addRow(tr("Criada por"),
                             value(first.origin == model::LoadOrigin::Wall ? tr("Paredes") : tr("Vento"), "loadOrigin"));
        }
        if (type == model::LoadType::PointForce) {
            auto* offset = coordinate("loadOffset", sameOffset ? number(first.offset) : QString(), [this](double v) {
                document_->editSelectedLoads([v](model::Load& l) { l.offset = v; });
            });
            offset->setPlaceholderText(tr("Valores variados"));
            form->addRow(tr("Excentricidade (m)"), offset);
        }
        if (loads.size() != 1) return;
        const int id = *loads.begin();
        if (spatial_) {
            const auto [from, to] = m.loadEnds3d(id);
            // Três campos por ponta: X, Y e Z da tela.
            const auto place = [&](const QString& label, const char* nameX, const char* nameDepth, const char* nameY,
                                   model::Point3 at, std::function<void(model::Point3)> apply) {
                form->addRow(tr("%1 X (m)").arg(label), coordinate(nameX, number(at.x), [apply, at](double v) {
                                 apply({v, at.y, at.z});
                             }));
                form->addRow(tr("%1 Y (m)").arg(label), coordinate(nameDepth, number(at.y), [apply, at](double v) {
                                 apply({at.x, v, at.z});
                             }));
                form->addRow(tr("%1 Z (m)").arg(label), coordinate(nameY, number(at.z), [apply, at](double v) {
                                 apply({at.x, at.y, v});
                             }));
            };
            if (spread) {
                place(tr("Início em"), "loadStart", "loadStartDepth", "loadStartY", from,
                      [this, id, to = to](model::Point3 p) { document_->moveLoad3d(id, p, to); });
                place(tr("Fim em"), "loadEnd", "loadEndDepth", "loadEndY", to,
                      [this, id, from = from](model::Point3 p) { document_->moveLoad3d(id, from, p); });
            } else {
                place(tr("Posição"), "loadPosition", "loadPositionDepth", "loadPositionY", from,
                      [this, id](model::Point3 p) { document_->moveLoad3d(id, p, p); });
            }
            return;
        }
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

    // Giro da seção em torno da barra (só o cálculo 3D usa).
    const auto rollRow = [&] {
        if (!spatial_) return;
        const double first = m.elements().at(*elements.begin()).roll;
        bool same = true;
        for (int id : elements) same = same && m.elements().at(id).roll == first;
        const QSet<int> ids = elements;
        auto* edit = coordinate("elementRoll", same ? number(first * 180 / std::numbers::pi) : QString(),
                                [this, ids](double v) { document_->setRoll(ids, v * std::numbers::pi / 180); });
        edit->setPlaceholderText(tr("Valores variados"));
        form->addRow(tr("Girar seção (°)"), edit);
    };
    // Máximos e mínimos da barra, depois de calcular em 3D.
    const auto effortRows = [&](int id) {
        const auto& r = document_->spatialResults();
        if (!r) return;
        for (const auto& member : r->members) {
            if (member.element != id) continue;
            const char* names[] = {"N (kN)", "Vy (kN)", "Vz (kN)", "T (kN·m)", "My (kN·m)", "Mz (kN·m)"};
            form->addRow(new QLabel(tr("Esforços (máx. / mín.):")));
            for (int i = 0; i < solver::kEfforts; ++i)
                form->addRow(QString::fromUtf8(names[i]),
                             value(QString("%1 / %2").arg(number(units::toKilo(member.effort[i].max)),
                                                          number(units::toKilo(member.effort[i].min))),
                                   QString("effort%1").arg(i).toUtf8().constData()));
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
        supportRows(nodes);
        hingeRow(nodes);
        // Reações do nó, depois de calcular em 3D.
        if (const auto& r = document_->spatialResults())
            for (const auto& reaction : r->reactions) {
                if (reaction.node != id) continue;
                form->addRow(new QLabel(tr("Reações:")));
                for (int i = 0; i < 6; ++i)
                    if (reaction.restrained[i])
                        form->addRow(QString("%1 (%2)").arg(solver::kForceNames[i], i < 3 ? "kN" : "kN·m"),
                                     value(number(std::round(units::toKilo(reaction.value[i]) * 1000) / 1000),
                                           QString("reaction%1").arg(solver::kForceNames[i]).toUtf8().constData()));
            }
    } else if (elements.size() == 1 && nodes.isEmpty()) {
        const int id = *elements.begin();
        const auto& e = m.elements().at(id);
        const auto& shown = document_->model();
        form->addRow(value(tr("%1 %2").arg(shown.vertical(id) ? tr("Pilar") : shown.level(id) ? tr("Viga") : tr("Elemento"),
                                         QString::fromStdString(shown.elementName(id))), "selectionTitle"));
        form->addRow(tr("Tipo"), value(memberKind(id), "elementKind"));
        form->addRow(tr("Nós"), value(QString("N%1 – N%2").arg(e.start).arg(e.end), "elementNodes"));
        form->addRow(tr("Comprimento (m)"), value(number(m.length(id)), "elementLength"));
        propertyRows();
        rollRow();
        effortRows(id);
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
            rollRow();
            releaseRows();
            springRows();
        } else if (elements.isEmpty()) {
            supportRows(nodes);
            hingeRow(nodes);
        }
    }
}
}
