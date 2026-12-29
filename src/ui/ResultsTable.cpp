#include "ui/ResultsTable.h"
#include "core/foundations/FootingDesign.h"
#include "core/units/Number.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

namespace viga::ui {
namespace {
constexpr int kIds = Qt::UserRole + 1, kTarget = Qt::UserRole + 2;

// Ordena pelo número, e não pelo texto: V2 antes de V10.
class Cell : public QTableWidgetItem {
public:
    Cell(const QString& text, double key) : QTableWidgetItem(text) {
        setData(Qt::UserRole, key);
        setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    }
    bool operator<(const QTableWidgetItem& other) const override {
        return data(Qt::UserRole).toDouble() < other.data(Qt::UserRole).toDouble();
    }
};

QString plain(double v, int places) {
    if (std::abs(v) < 0.5 * std::pow(10.0, -places)) v = 0;
    return QString::number(v, 'f', places).replace('.', ',');
}
constexpr double kNothing = -std::numeric_limits<double>::max();
Cell* cell(double v, int places = 2) {
    auto* out = new Cell(plain(v, places), v);
    out->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    return out;
}
Cell* none() { return new Cell(QString::fromUtf8("—"), kNothing); }
Cell* state(bool designed, bool solved, bool ok, const QString& missing) {
    auto* out = new Cell(!designed ? missing : !solved ? "fora do cálculo" : ok ? "atende" : QString::fromUtf8("não atende"),
                         !designed ? 2 : !solved ? 0 : ok ? 3 : 1);
    if (designed) out->setForeground(QColor(solved && ok ? "#288c46" : "#c81e1e"));
    return out;
}

// Esforços de uma barra: N, V, o momento principal e o lateral, com os extremos (N e N·m).
struct Efforts {
    double nMax = kNothing, nMin = -kNothing, v = 0, mMax = kNothing, mMin = -kNothing, side = 0;
    bool any() const { return mMax > kNothing || nMax > kNothing; }
    void join(const Efforts& o) {
        nMax = std::max(nMax, o.nMax), nMin = std::min(nMin, o.nMin), v = std::max(v, o.v);
        mMax = std::max(mMax, o.mMax), mMin = std::min(mMin, o.mMin), side = std::max(side, o.side);
    }
};

std::map<int, Efforts> effortsOf(const Document& doc) {
    std::map<int, Efforts> out;
    using solver::Effort;
    const auto at = [](Effort e) { return static_cast<std::size_t>(e); };
    const auto put = [&](int element, const auto& high, const auto& low) {
        Efforts& e = out[element];
        const auto biggest = [&](Effort what) { return std::max(std::abs(high(at(what))), std::abs(low(at(what)))); };
        e.nMax = high(at(Effort::Axial)), e.nMin = low(at(Effort::Axial));
        e.v = std::max(biggest(Effort::ShearY), biggest(Effort::ShearZ));
        e.mMax = high(at(Effort::MomentZ)), e.mMin = low(at(Effort::MomentZ));
        e.side = biggest(Effort::MomentY);
    };
    if (const auto* envelope = doc.shownEnvelope()) {
        for (const auto& b : envelope->bars)
            put(b.element, [&](std::size_t i) { return b.max[i].value; }, [&](std::size_t i) { return b.min[i].value; });
    } else if (const auto& spatial = doc.spatialResults()) {
        for (const auto& m : spatial->members)
            put(m.element, [&](std::size_t i) { return m.effort[i].max; }, [&](std::size_t i) { return m.effort[i].min; });
    } else if (const auto& results = doc.results()) {
        using solver::Quantity;
        for (const auto q : {Quantity::Axial, Quantity::Shear, Quantity::Moment})
            for (const auto& point : solver::keyPoints(*results, q)) {
                Efforts& e = out[results->pieces[point.piece].element];
                if (q == Quantity::Axial) e.nMax = std::max(e.nMax, point.value), e.nMin = std::min(e.nMin, point.value);
                if (q == Quantity::Shear) e.v = std::max(e.v, std::abs(point.value));
                if (q == Quantity::Moment) e.mMax = std::max(e.mMax, point.value), e.mMin = std::min(e.mMin, point.value);
            }
        // Trechos sem pontos de destaque (tudo zero) ainda são barras calculadas.
        for (const auto& piece : results->pieces) {
            Efforts& e = out[piece.element];
            if (e.nMax == kNothing) e.nMax = e.nMin = 0;
            if (e.mMax == kNothing) e.mMax = e.mMin = 0;
        }
    }
    return out;
}

// Flecha e limite do vão de cada barra (m).
std::map<int, std::pair<double, double>> spansOf(const Document& doc) {
    std::map<int, std::pair<double, double>> out;
    const auto read = [&](const auto& spans) {
        for (const auto& span : spans)
            for (int element : span.elements) out[element] = {span.deflection, span.limit};
    };
    if (const auto& spatial = doc.spatialResults()) read(spatial->spans);
    else if (const auto& results = doc.results()) read(results->spans);
    return out;
}
}

ResultsTable::ResultsTable(Document* document, std::function<void(const Pending&)> go, QWidget* parent)
    : QWidget(parent), document_(document), go_(std::move(go)) {
    auto* all = new QVBoxLayout(this);
    all->setContentsMargins(4, 4, 4, 0);
    all->setSpacing(2);
    auto* line = new QHBoxLayout;
    kind_ = new QComboBox;
    kind_->setObjectName("tableKind");
    kind_->addItem(tr("Vigas"), Beams);
    kind_->addItem(tr("Pilares"), Columns);
    kind_->addItem(tr("Outras barras"), Others);
    kind_->addItem(tr("Lajes"), Slabs);
    kind_->addItem(tr("Fundações"), Footings);
    kind_->addItem(tr("Reações de apoio"), Reactions);
    what_ = new QLabel;
    what_->setObjectName("tableWhat");
    line->addWidget(kind_);
    line->addWidget(what_, 1);
    all->addLayout(line);
    table_ = new QTableWidget;
    table_->setObjectName("resultsTable");
    table_->verticalHeader()->hide();
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setAlternatingRowColors(true);
    table_->horizontalHeader()->setSortIndicator(0, Qt::AscendingOrder);
    all->addWidget(table_, 1);
    connect(kind_, &QComboBox::currentIndexChanged, this, [this] {
        table_->horizontalHeader()->setSortIndicator(0, Qt::AscendingOrder);
        refresh();
    });
    connect(table_, &QTableWidget::cellClicked, this, [this](int row, int) {
        const auto* first = table_->item(row, 0);
        if (!first) return;
        Pending item;
        item.target = static_cast<Pending::Target>(first->data(kTarget).toInt());
        for (const auto& id : first->data(kIds).toList()) item.ids.insert(id.toInt());
        go_(item);  // pode refazer a tabela: nada dela é usado depois
    });
}

void ResultsTable::refresh() {
    const auto& m = document_->model();
    const auto kind = static_cast<Kind>(kind_->currentData().toInt());
    const bool solved = document_->solved();
    QString what = tr("Calcule a estrutura (F5) para ver os números.");
    if (solved) {
        const auto& all = document_->combined();
        const int shown = document_->shownCombination();
        what = document_->shownEnvelope() ? tr("Envoltória das combinações últimas, valores de cálculo.")
               : all && shown >= 0
                   ? QString::fromStdString(all->list[static_cast<std::size_t>(shown)].name()) + "."
                   : tr("Valores característicos.");
        what += " " + tr("Clique numa linha para ir até a peça.");
    }
    if (kind == Slabs || kind == Footings) what = solved ? tr("Dimensionamento. Clique numa linha para ir até a peça.") : what;
    what_->setText(what);

    table_->setSortingEnabled(false);
    table_->setRowCount(0);
    const auto headers = [&](const QStringList& names) {
        table_->setColumnCount(names.size());
        table_->setHorizontalHeaderLabels(names);
    };
    const auto row = [&](const QString& name, double key, Pending::Target target, const QList<int>& ids,
                         const std::vector<Cell*>& cells) {
        const int r = table_->rowCount();
        table_->insertRow(r);
        auto* first = new Cell(name, key);
        first->setData(kTarget, static_cast<int>(target));
        QVariantList list;
        for (int id : ids) list << id;
        first->setData(kIds, list);
        table_->setItem(r, 0, first);
        for (std::size_t c = 0; c < cells.size(); ++c) table_->setItem(r, static_cast<int>(c) + 1, cells[c]);
    };
    const bool spatial = m.spatial();

    if (kind == Beams || kind == Columns || kind == Others) {
        if (kind == Columns && spatial)
            // Os mesmos nomes dos diagramas: Mz é o momento na altura da seção, My na largura.
            headers({tr("Pilar"), tr("N compressão (kN)"), tr("N tração (kN)"), tr("Mz (kN·m)"), tr("My (kN·m)"),
                     tr("V (kN)"), tr("Aço (kg)"), tr("Situação")});
        else if (kind == Columns)
            headers({tr("Pilar"), tr("N compressão (kN)"), tr("N tração (kN)"), tr("M (kN·m)"), tr("V (kN)"),
                     tr("Aço (kg)"), tr("Situação")});
        else
            headers({kind == Beams ? tr("Viga") : tr("Barra"), tr("N (kN)"), tr("V (kN)"), tr("M+ (kN·m)"),
                     tr("M− (kN·m)"), tr("Flecha do vão (mm)"), tr("Aço (kg)"), tr("Situação")});
        const auto efforts = effortsOf(*document_);
        const auto spans = spansOf(*document_);
        const auto belongs = [&](int id) {
            if (kind == Columns) return m.vertical(id);
            if (kind == Beams) return m.level(id);
            return !m.vertical(id) && !m.level(id);
        };
        std::set<int> done;
        const auto add = [&](std::vector<int> ids, bool designed, bool ran, bool ok, double steel) {
            std::sort(ids.begin(), ids.end());
            Efforts joined;
            double sag = -1, limit = 0;
            for (int id : ids) {
                done.insert(id);
                if (const auto found = efforts.find(id); found != efforts.end()) joined.join(found->second);
                if (const auto found = spans.find(id); found != spans.end() && found->second.first > sag)
                    sag = found->second.first, limit = found->second.second;
            }
            const std::vector<int> some(ids.begin(), ids.begin() + std::min<std::size_t>(ids.size(), 4));
            QString name = QString::fromStdString(m.elementNames(some));
            if (ids.size() > some.size()) name += tr(" e mais %1").arg(ids.size() - some.size());
            const auto kilo = [&](double v) { return joined.any() ? cell(v / 1000) : none(); };
            std::vector<Cell*> cells;
            if (kind == Columns) {
                cells = {kilo(std::max(0.0, -joined.nMin)), kilo(std::max(0.0, joined.nMax)),
                         kilo(std::max(std::abs(joined.mMax), std::abs(joined.mMin)))};
                if (spatial) cells.push_back(kilo(joined.side));
                cells.push_back(kilo(joined.v));
            } else {
                const double n = std::abs(joined.nMin) > std::abs(joined.nMax) ? joined.nMin : joined.nMax;
                cells = {kilo(n), kilo(joined.v), kilo(std::max(0.0, joined.mMax)), kilo(std::min(0.0, joined.mMin))};
                auto* deflection = sag >= 0 ? cell(sag * 1000, 1) : none();
                if (sag >= 0 && limit > 0) {
                    deflection->setText(plain(sag * 1000, 1) + " / " + plain(limit * 1000, 1));
                    if (sag > limit) deflection->setForeground(QColor("#c81e1e"));
                }
                cells.push_back(deflection);
            }
            cells.push_back(designed && ran ? cell(steel, 1) : none());
            cells.push_back(state(designed, ran, ok, tr("não detalhada")));
            // "V10" vem depois de "V2": a chave é o número do primeiro nome.
            const int first = QString::fromStdString(m.elementName(ids.front())).mid(1).toInt();
            row(name, first, Pending::Target::Bars, QList<int>(ids.begin(), ids.end()), cells);
        };
        const auto designs = [&](const auto& list) {
            for (const auto& [id, d] : list) {
                std::vector<int> ids;
                for (int element : d.elements)
                    if (m.elements().count(element) && belongs(element)) ids.push_back(element);
                if (!ids.empty())
                    add(ids, true, d.errors.empty(), d.ok(), d.steelMass + d.stirrupMass);
            }
        };
        if (kind == Columns) designs(document_->columnDesigns());
        else designs(document_->designs());
        for (const auto& [id, e] : m.elements())
            if (belongs(id) && !done.count(id)) add({id}, false, false, false, 0);
    } else if (kind == Slabs) {
        headers({tr("Laje"), tr("h (cm)"), tr("Carga total (kN/m²)"), tr("Flecha (mm)"), tr("Limite (mm)"),
                 tr("Aço (kg)"), tr("Situação")});
        for (const auto& d : document_->slabDesigns()) {
            const bool ran = d.errors.empty();
            row(QString("L%1").arg(d.id), d.id, Pending::Target::Slabs, {d.id},
                {cell(d.h * 100, 0), ran ? cell(d.load / 1000) : none(), ran ? cell(d.net() * 1000, 1) : none(),
                 ran ? cell(d.limit * 1000, 1) : none(), ran ? cell(d.steelMass + d.studMass, 1) : none(),
                 state(true, ran, d.ok(), {})});
        }
    } else if (kind == Footings) {
        headers({tr("Fundação"), tr("X × Y × h (cm)"), tr("Solo (kPa)"), tr("Recalque (mm)"), tr("Aço (kg)"),
                 tr("Situação")});
        for (const auto& [id, d] : document_->footingDesigns()) {
            if (!m.footings().count(id)) continue;
            const auto& f = m.footings().at(id);
            const bool ran = d.errors.empty();
            auto* size = new Cell(plain(f.a * 100, 0) + " × " + plain(f.b * 100, 0) + " × " + plain(f.h * 100, 0),
                                  f.a * f.b * f.h);
            const bool cap = f.kind == model::FootingKind::PileCap;
            row(QString::fromStdString(foundations::nameOf(f)), id, Pending::Target::Footings, {id},
                {size, ran && !cap ? cell(d.peak / 1000, 0) : none(),
                 !d.settlements.empty() || (ran && f.elastic()) ? cell(d.settlement * 1000, 1) : none(),
                 ran ? cell(d.steelMass, 1) : none(), state(true, ran, d.ok(), {})});
        }
    } else {
        headers(spatial ? QStringList{tr("Nó"), tr("FX (kN)"), tr("FY (kN)"), tr("FZ (kN)"), tr("MX (kN·m)"),
                                      tr("MY (kN·m)"), tr("MZ (kN·m)")}
                        : QStringList{tr("Nó"), tr("Horizontal (kN)"), tr("Vertical (kN)"), tr("Momento (kN·m)")});
        const auto add = [&](int node, const std::vector<Cell*>& cells) {
            row(QString("N%1").arg(node), node, Pending::Target::Nodes, {node}, cells);
        };
        if (const auto* envelope = document_->shownEnvelope()) {
            const std::vector<std::size_t> parts = spatial ? std::vector<std::size_t>{0, 1, 2, 3, 4, 5}
                                                           : std::vector<std::size_t>{0, 2, 4};
            for (const auto& s : envelope->supports) {
                std::vector<Cell*> cells;
                for (std::size_t c : parts) {
                    if (!s.restrained[c]) {
                        cells.push_back(none());
                        continue;
                    }
                    auto* both = cell(s.max[c].value / 1000);
                    both->setText(plain(s.max[c].value / 1000, 2) + " / " + plain(s.min[c].value / 1000, 2));
                    cells.push_back(both);
                }
                add(s.node, cells);
            }
        } else if (const auto& results3d = document_->spatialResults()) {
            for (const auto& r : results3d->reactions) {
                std::vector<Cell*> cells;
                for (int i = 0; i < 6; ++i) cells.push_back(r.restrained[i] ? cell(r.value[i] / 1000) : none());
                add(r.node, cells);
            }
        } else if (const auto& results = document_->results()) {
            for (const auto& r : results->reactions)
                add(r.node, {r.hasForceX ? cell(r.forceX / 1000) : none(), r.hasForce ? cell(r.force / 1000) : none(),
                             r.hasMoment ? cell(r.moment / 1000) : none()});
        }
    }
    table_->setSortingEnabled(true);
    table_->resizeColumnsToContents();
}
}
