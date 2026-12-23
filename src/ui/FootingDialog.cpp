#include "ui/FootingDialog.h"

#include "core/concrete/Formulas.h"
#include "core/units/Number.h"
#include "ui/DetailViews.h"
#include "ui/PresetItems.h"
#include "ui/ResultsText.h"

#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QSplitter>
#include <QTableWidget>
#include <QTextEdit>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace viga::ui {
namespace {
QString decimal(double value, int places) { return QString::number(value, 'f', places).replace('.', ','); }
QString plain(double value) { return QString::fromStdString(units::formatDecimal(value)); }
QString centimetres(double v) { return plain(std::round(v * 1000) / 10); }
const QColor kLine(60, 65, 75), kSteel(30, 90, 190), kConcrete(232, 232, 226), kSoil(214, 196, 168);

// Cota horizontal ou vertical com o texto no meio.
void dimension(QPainter& p, QPointF a, QPointF b, const QString& text) {
    p.setPen(QPen(QColor(110, 115, 125), 1));
    p.drawLine(a, b);
    const bool flat = std::abs(a.y() - b.y()) < 1;
    const QPointF tick = flat ? QPointF(0, 4) : QPointF(4, 0);
    p.drawLine(a - tick, a + tick);
    p.drawLine(b - tick, b + tick);
    const QRectF box = QRectF(p.fontMetrics().boundingRect(text)).adjusted(-3, 0, 3, 0);
    QRectF at(QPointF(), box.size());
    at.moveCenter((a + b) / 2);
    p.fillRect(at, Qt::white);
    p.setPen(QColor(40, 45, 55));
    p.drawText(at, Qt::AlignCenter, text);
}
}

FootingDrawing::FootingDrawing(QWidget* parent) : QWidget(parent) {
    setObjectName("footingDrawing");
    setMinimumSize(300, 260);
}

void FootingDrawing::show(const model::Footing& footing, const foundations::FootingDesign& design) {
    footing_ = footing;
    design_ = design;
    update();
}

void FootingDrawing::clear() {
    footing_.reset();
    update();
}

void FootingDrawing::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), Qt::white);
    p.setRenderHint(QPainter::Antialiasing);
    if (!footing_ || !design_.errors.empty()) {
        p.setPen(Qt::gray);
        p.drawText(rect().adjusted(20, 20, -20, -20), Qt::AlignCenter | Qt::TextWordWrap,
                   footing_ ? QString::fromStdString(design_.errors.front()) : tr("Nenhuma sapata escolhida."));
        return;
    }
    // Lado a lado se houver largura; senão, um em cima do outro.
    const QRectF all = QRectF(rect()).adjusted(8, 8, -8, -8);
    if (all.width() > 1.15 * all.height()) {
        drawPlan(p, {all.left(), all.top(), all.width() / 2 - 6, all.height()});
        drawSection(p, {all.center().x() + 6, all.top(), all.width() / 2 - 6, all.height()});
    } else {
        drawPlan(p, {all.left(), all.top(), all.width(), all.height() * 0.58});
        drawSection(p, {all.left(), all.top() + all.height() * 0.60, all.width(), all.height() * 0.40});
    }
}

void FootingDrawing::drawPlan(QPainter& p, const QRectF& area) const {
    const auto& f = *footing_;
    p.setPen(kLine);
    p.drawText(area, Qt::AlignTop | Qt::AlignLeft, tr("Planta: tensão no solo e barras"));
    const QRectF room = area.adjusted(46, 24, -10, -62);
    const double scale = std::min(room.width() / f.a, room.height() / f.b);
    if (!(scale > 0)) return;
    const auto at = [&](double x, double y) { return QPointF(room.center().x() + x * scale, room.center().y() - y * scale); };
    const QRectF base(at(-f.a / 2, f.b / 2), at(f.a / 2, -f.b / 2));
    const auto soil = foundations::contact(f.a, f.b, design_.n, design_.ex, design_.ey);
    constexpr int kCells = 28;
    if (soil)
        for (int i = 0; i < kCells; ++i)
            for (int j = 0; j < kCells; ++j) {
                const double x = ((i + 0.5) / kCells - 0.5) * f.a, y = ((j + 0.5) / kCells - 0.5) * f.b;
                const double s = soil->plane[0] + soil->plane[1] * x + soil->plane[2] * y;
                if (s <= 0) continue;  // sem contato: fica branco
                QColor colour = utilizationColor(s / f.soil);
                colour.setAlpha(110);
                const QPointF corner = at(x - f.a / kCells / 2, y + f.b / kCells / 2);
                p.fillRect(QRectF(corner, QSizeF(f.a / kCells * scale + 0.6, f.b / kCells * scale + 0.6)), colour);
            }
    p.setBrush(Qt::NoBrush);
    // As barras, na posição real.
    for (int k = 0; k < 2; ++k) {
        const auto& s = design_.steel[static_cast<std::size_t>(k)];
        const double across = k ? f.a : f.b, half = (k ? f.b : f.a) / 2 - f.cover;
        p.setPen(QPen(k ? QColor(30, 90, 190, 150) : QColor(190, 60, 40, 150), 1));
        for (int i = 0; i < s.bars; ++i) {
            const double t = -across / 2 + f.cover + s.diameter / 2 + i * s.spacing;
            p.drawLine(k ? at(t, -half) : at(-half, t), k ? at(t, half) : at(half, t));
        }
    }
    p.setPen(QPen(kLine, 1.6));
    p.drawRect(base);
    p.setBrush(QColor(90, 95, 105));
    p.drawRect(QRectF(at(-design_.ap / 2, design_.bp / 2), at(design_.ap / 2, -design_.bp / 2)));
    p.setBrush(Qt::NoBrush);
    dimension(p, {base.left(), base.bottom() + 14}, {base.right(), base.bottom() + 14}, centimetres(f.a) + " cm (X)");
    dimension(p, {base.left() - 16, base.top()}, {base.left() - 16, base.bottom()}, centimetres(f.b));
    const auto bars = [&](int k) {
        const auto& s = design_.steel[static_cast<std::size_t>(k)];
        return s.bars ? footingSteelChoice(s) : tr("não cabe");
    };
    QRectF text(area.left(), base.bottom() + 24, area.width(), 18);
    p.setPen(QColor(190, 60, 40));
    p.drawText(text, Qt::AlignCenter, tr("Paralelas a X: %1").arg(bars(0)));
    text.translate(0, 17);
    p.setPen(kSteel);
    p.drawText(text, Qt::AlignCenter, tr("Paralelas a Y: %1").arg(bars(1)));
}

void FootingDrawing::drawSection(QPainter& p, const QRectF& area) const {
    const auto& f = *footing_;
    p.setPen(kLine);
    p.drawText(area, Qt::AlignTop | Qt::AlignLeft, tr("Corte paralelo a X"));
    const double stub = std::max(0.35, 0.25 * f.a);  // pilar mostrado acima do terreno
    const QRectF room = area.adjusted(48, 26, -54, -26);
    const double scale = std::min(room.width() / f.a, room.height() / (f.depth + stub));
    if (!(scale > 0)) return;
    const double bottom = room.center().y() + (f.depth + stub) * scale / 2;
    const auto at = [&](double x, double z) { return QPointF(room.center().x() + x * scale, bottom - z * scale); };
    // Terreno.
    p.fillRect(QRectF(at(-f.a / 2 - 0.15 * f.a, f.depth), at(f.a / 2 + 0.15 * f.a, 0)), kSoil);
    p.setPen(QPen(QColor(120, 95, 60), 1.5));
    p.drawLine(at(-0.65 * f.a, f.depth), at(0.65 * f.a, f.depth));
    p.setPen(QPen(kLine, 1.5));
    p.setBrush(kConcrete);
    p.drawRect(QRectF(at(-design_.ap / 2, f.depth + stub), at(design_.ap / 2, f.h)));
    p.drawRect(QRectF(at(-f.a / 2, f.h), at(f.a / 2, 0)));
    p.setBrush(Qt::NoBrush);
    // Armadura com os ganchos, a outra direção em corte e os arranques.
    const auto& x = design_.steel[0];
    const auto& y = design_.steel[1];
    if (x.bars) {
        const double hook = (x.length - (f.a - 2 * f.cover)) / 2, z = f.h - x.d, half = f.a / 2 - f.cover;
        p.setPen(QPen(QColor(190, 60, 40), 2));
        p.drawPolyline(QPolygonF{at(-half, z + hook), at(-half, z), at(half, z), at(half, z + hook)});
    }
    if (y.bars) {
        p.setPen(Qt::NoPen);
        p.setBrush(kSteel);
        const double z = f.h - y.d;
        for (int i = 0; i < y.bars; ++i)
            p.drawEllipse(at(-f.a / 2 + f.cover + y.diameter / 2 + i * y.spacing, z), 2.2, 2.2);
        p.setBrush(Qt::NoBrush);
    }
    p.setPen(QPen(QColor(60, 120, 70), 1.6));
    for (int side : {-1, 1}) {
        const double at0 = side * (design_.ap / 2 - 0.04), foot = f.cover + 0.03;
        p.drawPolyline(QPolygonF{at(at0, f.depth + stub * 0.8), at(at0, foot), at(at0 + side * 0.12, foot)});
    }
    const double right = at(f.a / 2, 0).x() + 14, left = at(-f.a / 2, 0).x() - 14;
    dimension(p, {right, at(0, f.h).y()}, {right, at(0, 0).y()}, tr("h %1").arg(centimetres(f.h)));
    dimension(p, {left, at(0, f.depth).y()}, {left, at(0, 0).y()}, centimetres(f.depth));
    p.setPen(QColor(40, 45, 55));
    p.drawText(QRectF(area.left(), bottom + 6, area.width(), 18), Qt::AlignCenter,
               tr("Medidas em cm · concreto %1 m³ · aço %2 kg").arg(decimal(design_.volume, 2), decimal(design_.steelMass, 1)));
}

FootingDialog::FootingDialog(Document* document, QWidget* parent)
    : QDialog(parent), document_(document), nodes_(document->selectedNodes() + document->selectedSupports()) {
    setObjectName("footingDialog");
    setWindowTitle(tr("Sapatas isoladas"));
    QSize size(1260, 780);
    if (const auto* display = screen()) size = size.boundedTo(display->availableGeometry().size() - QSize(40, 60));
    resize(size);
    setWindowFlag(Qt::WindowMaximizeButtonHint);
    const auto& m = document->model();
    // Só os apoios valem; com um nó qualquer selecionado, "Criar" serve a todos.
    nodes_.removeIf([&](int id) { return !m.supports().count(id); });

    auto* form = new QFormLayout;
    material_ = new QComboBox;
    material_->setObjectName("footingMaterial");
    material_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    addConcretes(material_, m);
    form->addRow(tr("Concreto"), material_);
    const model::Footing standard;
    const auto field = [&](QLineEdit*& edit, const char* name, const QString& label, double value, const QString& tip) {
        edit = new QLineEdit(plain(value));
        edit->setObjectName(name);
        edit->setMaximumWidth(80);
        edit->setToolTip(tip);
        form->addRow(label, edit);
    };
    field(soil_, "footingSoil", tr("Tensão admissível (kPa)"), standard.soil / 1000,
          tr("Vem da sondagem e do projeto geotécnico. O valor inicial é só um exemplo. 1 kgf/cm² ≈ 98 kPa."));
    field(depth_, "footingDepth", tr("Profundidade da base (cm)"), standard.depth * 100,
          tr("Do terreno até a base. O nó do apoio é o topo da sapata."));
    field(friction_, "footingFriction", tr("Atrito com o solo (tan δ)"), standard.friction,
          tr("Para o deslizamento. 0 não verifica (por exemplo, com vigas baldrames que travam as sapatas)."));
    field(backfill_, "footingBackfill", tr("Peso do aterro (kN/m³)"), standard.soilWeight / 1000,
          tr("Do solo sobre a sapata."));
    field(cover_, "footingCover", tr("Cobrimento (cm)"), standard.cover * 100, tr("Contra o solo, use 4 cm ou mais."));
    field(subgrade_, "footingSubgrade", tr("Reação do solo kv (kN/m³)"), 0,
          tr("Do relatório geotécnico. Com ele, a sapata cede (recalque) e a estrutura redistribui os esforços. "
             "0 = apoio que não cede. 1 kgf/cm³ ≈ 9807 kN/m³."));
    auto* estimate = new QPushButton(tr("Estimar kv"));
    estimate->setObjectName("footingEstimate");
    estimate->setAutoDefault(false);
    estimate->setToolTip(tr("kv = 120 × tensão admissível (Bowles). É uma estimativa grosseira, só para sentir o "
                            "efeito: o valor de projeto vem do geotécnico."));
    connect(estimate, &QPushButton::clicked, this, [this] {
        if (const auto soil = units::parseDecimal(soil_->text().toStdString()))
            subgrade_->setText(plain(std::round(foundations::estimatedSubgrade(*soil * 1000) / 1000)));
    });
    form->addRow(QString(), estimate);
    phi_ = new QComboBox;
    phi_->setObjectName("footingPhi");
    phi_->addItem(tr("Automática"), 0.0);
    for (double d : concrete::barDiameters())
        if (d > 0.0099 && d < 0.0251) phi_->addItem(QString::fromUtf8("φ") + plain(units::toMilli(d)) + " mm", d);
    form->addRow(tr("Bitola"), phi_);

    const auto button = [&](const QString& text, const char* name, const QString& tip, const std::function<void()>& run) {
        auto* b = new QPushButton(text);
        b->setObjectName(name);
        b->setToolTip(tip);
        b->setAutoDefault(false);
        connect(b, &QPushButton::clicked, this, run);
        return b;
    };
    auto* create = button(nodes_.isEmpty() ? tr("Criar em todos os apoios livres") : tr("Criar nos apoios selecionados"),
                          "footingCreate", tr("Calcula a estrutura, se preciso, e escolhe lados, altura e armadura."),
                          [this] {
                              model::Footing data;
                              if (!readForm(data, false)) return;
                              const int made = document_->createFootings(data, nodes_);
                              refresh();
                              if (!made) status_->setText(tr("Nenhuma sapata criada: veja o motivo na aba Mensagens."));
                          });
    const auto none = [this] { status_->setText(tr("Marque na tabela as sapatas que devem mudar.")); };
    auto* resize = button(tr("Redimensionar marcadas"), "footingResize",
                          tr("Aplica os dados acima e escolhe de novo os lados e a altura."), [this, none] {
        const auto ids = marked();
        if (ids.isEmpty()) return none();
        model::Footing data;
        if (!readForm(data, false)) return;
        auto* undo = document_->undoStack();
        undo->beginMacro(tr("Dimensionar sapatas"));
        const bool ok = document_->changeFootings(ids, [&](model::Footing& f) {
            const auto old = f;
            f = data;
            f.id = old.id, f.node = old.node, f.group = old.group, f.a = old.a, f.b = old.b, f.h = old.h;
        }) && document_->resizeFootings(ids);
        undo->endMacro();
        refresh();
        if (!ok) status_->setText(tr("Não foi possível dimensionar: veja o motivo na aba Mensagens."));
    });

    auto* sizes = new QFormLayout;
    const auto side = [&](QLineEdit*& edit, const char* name, const QString& label) {
        edit = new QLineEdit;
        edit->setObjectName(name);
        edit->setMaximumWidth(80);
        sizes->addRow(label, edit);
    };
    side(a_, "footingA", tr("Lado em X (cm)"));
    side(b_, "footingB", tr("Lado em Y (cm)"));
    side(h_, "footingH", tr("Altura h (cm)"));
    auto* apply = button(tr("Aplicar às marcadas"), "footingApply",
                         tr("Usa os dados e as medidas digitadas, sem escolher outras; o programa só verifica."),
                         [this, none] {
        const auto ids = marked();
        if (ids.isEmpty()) return none();
        model::Footing data;
        if (!readForm(data, true)) return;
        document_->changeFootings(ids, [&](model::Footing& f) {
            const auto old = f;
            f = data;
            f.id = old.id, f.node = old.node, f.group = old.group;
        });
        refresh();
    });
    auto* erase = button(tr("Excluir marcadas"), "footingDelete", {}, [this] {
        if (const auto ids = marked(); !ids.isEmpty()) {
            document_->removeFootings(ids);
            refresh();
        }
    });

    auto* left = new QWidget;
    auto* leftLayout = new QVBoxLayout(left);
    leftLayout->addLayout(form);
    leftLayout->addWidget(create);
    leftLayout->addWidget(resize);
    leftLayout->addSpacing(8);
    leftLayout->addLayout(sizes);
    leftLayout->addWidget(apply);
    leftLayout->addWidget(erase);
    auto* hint = new QLabel(tr("Sapata isolada, rígida, retangular e centrada no pilar. As cargas são as reações de "
                               "todas as combinações. Sapata associada e de divisa não são calculadas."));
    hint->setWordWrap(true);
    leftLayout->addWidget(hint);
    leftLayout->addStretch(1);
    auto* scroll = new QScrollArea;  // telas baixas
    scroll->setWidget(left);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setFixedWidth(312);

    table_ = new QTableWidget(0, 9);
    table_->setObjectName("footingTable");
    table_->setHorizontalHeaderLabels({tr("Sapata"), tr("Pilar"), tr("N serviço (kN)"), tr("X × Y × h (cm)"),
                                       tr("Solo / admissível (kPa)"), tr("Diagonal (%)"), tr("Aço (kg)"), tr("Recalque (mm)"),
                                       tr("Situação")});
    table_->verticalHeader()->hide();
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setStretchLastSection(true);
    drawing_ = new FootingDrawing;
    report_ = new QTextEdit;
    report_->setObjectName("footingReport");
    report_->setReadOnly(true);
    report_->setMinimumWidth(300);
    auto* bottom = new QSplitter(Qt::Horizontal);
    bottom->addWidget(drawing_);
    bottom->addWidget(report_);
    bottom->setSizes({500, 430});
    auto* right = new QSplitter(Qt::Vertical);
    right->addWidget(table_);
    right->addWidget(bottom);
    right->setSizes({220, 500});
    auto* top = new QHBoxLayout;
    top->addWidget(scroll);
    top->addWidget(right, 1);
    status_ = new QLabel;
    status_->setObjectName("footingStatus");
    status_->setWordWrap(true);
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(status_, 1);
    buttons->addWidget(button(tr("Fechar"), "footingClose", {}, [this] { reject(); }));
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(top, 1);
    layout->addLayout(buttons);

    connect(table_, &QTableWidget::itemSelectionChanged, this, [this] {
        if (filling_) return;
        const auto rows = table_->selectionModel()->selectedRows();
        if (rows.isEmpty()) return;
        const int now = table_->currentRow();
        const int row = now >= 0 && table_->item(now, 0)->isSelected() ? now : rows.front().row();
        current_ = table_->item(row, 0)->data(Qt::UserRole).toInt();
        if (const auto found = document_->model().footings().find(current_); found != document_->model().footings().end())
            loadForm(found->second);
        showCurrent();
    });
    connect(document_, &Document::changed, this, [this] { refresh(); });
    connect(document_, &Document::resultsChanged, this, [this] { refresh(); });
    refresh();
    // Abre na sapata selecionada no desenho ou na do apoio selecionado.
    int first = m.footings().empty() ? 0 : m.footings().begin()->first;
    for (int node : nodes_)
        if (const int id = m.footingAt(node)) first = id;
    if (!document_->selectedFootings().isEmpty()) first = *document_->selectedFootings().begin();
    if (first) select(first);
}

bool FootingDialog::readForm(model::Footing& f, bool sizes) {
    if (material_->currentIndex() < 0) {
        status_->setText(tr("Escolha o concreto."));
        return false;
    }
    f.material = material_->currentData().toInt();
    std::vector<std::tuple<QLineEdit*, double*, double>> fields{
        {soil_, &f.soil, 1e3}, {depth_, &f.depth, 1e-2}, {friction_, &f.friction, 1},
        {backfill_, &f.soilWeight, 1e3}, {cover_, &f.cover, 1e-2}, {subgrade_, &f.subgrade, 1e3}};
    if (sizes) fields.insert(fields.end(), {{a_, &f.a, 1e-2}, {b_, &f.b, 1e-2}, {h_, &f.h, 1e-2}});
    for (const auto& [edit, target, factor] : fields) {
        const auto value = units::parseDecimal(edit->text().toStdString());
        if (!value) {
            status_->setText(tr("\"%1\" não é um número.").arg(edit->text()));
            return false;
        }
        *target = *value * factor;
    }
    f.phi = phi_->currentData().toDouble();
    status_->clear();
    return true;
}

void FootingDialog::loadForm(const model::Footing& f) {
    if (const int i = material_->findData(f.material); i >= 0) material_->setCurrentIndex(i);
    soil_->setText(plain(f.soil / 1000));
    depth_->setText(centimetres(f.depth));
    friction_->setText(plain(f.friction));
    backfill_->setText(plain(f.soilWeight / 1000));
    cover_->setText(centimetres(f.cover));
    subgrade_->setText(plain(std::round(f.subgrade / 1000)));
    a_->setText(centimetres(f.a));
    b_->setText(centimetres(f.b));
    h_->setText(centimetres(f.h));
    for (int i = 0; i < phi_->count(); ++i)
        if (std::abs(phi_->itemData(i).toDouble() - f.phi) < 1e-9) phi_->setCurrentIndex(i);
}

QSet<int> FootingDialog::marked() const {
    QSet<int> out;
    for (const auto& index : table_->selectionModel()->selectedRows())
        out.insert(table_->item(index.row(), 0)->data(Qt::UserRole).toInt());
    return out;
}

void FootingDialog::select(int id) {
    for (int r = 0; r < table_->rowCount(); ++r)
        if (table_->item(r, 0)->data(Qt::UserRole).toInt() == id) {
            table_->selectRow(r);
            return;
        }
}

void FootingDialog::refresh() {
    const auto keep = marked();
    filling_ = true;
    // Um concreto pronto que entrou no projeto passa a ter o número dele.
    const QString concreteName = material_->currentText();
    material_->clear();
    addConcretes(material_, document_->model());
    material_->setCurrentIndex(std::max(0, material_->findText(concreteName)));
    table_->setRowCount(0);
    const auto& m = document_->model();
    int failing = 0;
    for (const auto& [id, f] : m.footings()) {
        const auto& d = document_->footingDesigns().at(id);
        const int r = table_->rowCount();
        table_->insertRow(r);
        const bool solved = d.errors.empty();
        QString situation = tr("atende");
        if (!solved) situation = QString::fromStdString(d.errors.front());
        else if (!d.failures.empty()) situation = tr("não atende: ") + QString::fromStdString(d.failures.front());
        failing += !d.ok();
        const QStringList cells{
            QString("S%1").arg(id),
            d.column ? QString::fromStdString(m.elementName(d.column)) : QString("N%1").arg(f.node),
            solved ? decimal(d.n / 1000, 1) : QString("—"),
            QString("%1 × %2 × %3").arg(centimetres(f.a), centimetres(f.b), centimetres(f.h)),
            solved ? decimal(d.peak / 1000, 0) + " / " + decimal(f.soil / 1000, 0) : QString("—"),
            solved && d.tauLimit > 0 ? decimal(100 * d.tau / d.tauLimit, 0) : QString("—"),
            solved ? decimal(d.steelMass, 1) : QString("—"),
            d.settlements.empty() ? QString("—") : decimal(d.settlement * 1000, 1),
            situation};
        for (int c = 0; c < cells.size(); ++c) {
            auto* item = new QTableWidgetItem(cells[c]);
            item->setData(Qt::UserRole, id);
            if (c == 8) {
                item->setToolTip(situation);
                item->setForeground(d.ok() ? QColor(40, 140, 70) : QColor(200, 30, 30));
            }
            table_->setItem(r, c, item);
        }
    }
    table_->setSelectionMode(QAbstractItemView::MultiSelection);
    for (int r = 0; r < table_->rowCount(); ++r)
        if (keep.contains(table_->item(r, 0)->data(Qt::UserRole).toInt())) table_->selectRow(r);
    table_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    filling_ = false;
    if (!m.footings().count(current_)) {
        current_ = m.footings().empty() ? 0 : m.footings().begin()->first;
        if (current_) select(current_);
    }
    if (const auto found = m.footings().find(current_); found != m.footings().end() && keep.contains(current_))
        loadForm(found->second);
    if (m.footings().empty()) status_->setText(tr("Ainda não há sapatas."));
    else if (failing) status_->setText(tr("<b style='color:#c81e1e'>%1 de %2 sapata(s) não atendem.</b>")
                                           .arg(failing).arg(m.footings().size()));
    else status_->setText(tr("<b style='color:#288c46'>%1 sapata(s), todas atendem.</b>").arg(m.footings().size()));
    showCurrent();
}

void FootingDialog::showCurrent() {
    const auto& m = document_->model();
    const auto found = m.footings().find(current_);
    if (found == m.footings().end()) {
        drawing_->clear();
        report_->clear();
        return;
    }
    const auto& design = document_->footingDesigns().at(current_);
    drawing_->show(found->second, design);
    report_->setHtml(footingReportHtml(m, found->second, design));
}
}
