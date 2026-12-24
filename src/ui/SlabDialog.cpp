#include "ui/SlabDialog.h"

#include "core/units/Number.h"
#include "ui/DetailViews.h"
#include "ui/PresetItems.h"
#include "ui/ResultsText.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScreen>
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
constexpr double kMargin = 36, kLegend = 46;

// Momentos: azul traciona embaixo, vermelho traciona em cima.
QColor signedColour(double value, double scale) {
    const double t = scale > 0 ? std::clamp(std::abs(value) / scale, 0.0, 1.0) : 0.0;
    // Faixas discretas, como nos diagramas das barras.
    const double step = std::ceil(t * 5) / 5;
    const QColor full = value >= 0 ? QColor(35, 90, 190) : QColor(200, 60, 40);
    const auto mix = [&](int c) { return static_cast<int>(std::lround(255 + (c - 255) * step)); };
    return {mix(full.red()), mix(full.green()), mix(full.blue())};
}
}

SlabPlanDrawing::SlabPlanDrawing(QWidget* parent) : QWidget(parent) {
    setObjectName("slabPlan");
    setMinimumSize(300, 300);
    setCursor(Qt::PointingHandCursor);
}

void SlabPlanDrawing::show(const model::StructuralModel& model, const std::vector<slabs::SlabDesign>& floors,
                           double level, Quantity quantity, const QSet<int>& marked) {
    floors_.clear();
    for (const auto& d : floors)
        if (d.errors.empty() && std::abs(d.rect.z - level) < 1e-4) floors_.push_back(d);
    quantity_ = quantity;
    marked_ = marked;
    // Mesmo enquadramento em todos os pisos.
    x0_ = y0_ = 1e30, x1_ = y1_ = -1e30;
    for (const auto& [id, n] : model.nodes()) {
        const auto p = model.point3d(id);
        x0_ = std::min(x0_, p.x), x1_ = std::max(x1_, p.x);
        y0_ = std::min(y0_, p.y), y1_ = std::max(y1_, p.y);
    }
    if (x0_ > x1_) x0_ = y0_ = 0, x1_ = y1_ = 1;
    update();
}

QList<int> SlabPlanDrawing::shown() const {
    QList<int> out;
    for (const auto& d : floors_) out << d.id;
    return out;
}

QPointF SlabPlanDrawing::screenPoint(double x, double y) const {
    const double w = std::max(x1_ - x0_, 1e-6), h = std::max(y1_ - y0_, 1e-6);
    const double scale = std::min((width() - 2 * kMargin) / w, (height() - 2 * kMargin - kLegend) / h);
    const double left = (width() - w * scale) / 2, top = kMargin + (height() - 2 * kMargin - kLegend - h * scale) / 2;
    return {left + (x - x0_) * scale, top + (y1_ - y) * scale};
}

QRectF SlabPlanDrawing::screenRect(const slabs::Rect& r) const { return {screenPoint(r.x0, r.y1), screenPoint(r.x1, r.y0)}; }

QPainterPath SlabPlanDrawing::outline(const slabs::Region& region) const {
    QPainterPath out;
    out.setFillRule(Qt::OddEvenFill);
    const auto add = [&](const std::vector<model::PlanPoint>& loop) {
        QPolygonF polygon;
        for (const auto& q : loop) polygon << screenPoint(q[0], q[1]);
        out.addPolygon(polygon);
        out.closeSubpath();
    };
    add(region.outline);
    for (const auto& hole : region.holes) add(hole);
    return out;
}

int SlabPlanDrawing::slabAt(const QPointF& point) const {
    for (const auto& d : floors_)
        if (outline(d.region).contains(point)) return d.id;
    return 0;
}

void SlabPlanDrawing::mousePressEvent(QMouseEvent* event) {
    if (const int id = slabAt(event->position()); id && picked) picked(id);
}

void SlabPlanDrawing::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), Qt::white);
    if (floors_.empty()) {
        p.drawText(rect(), Qt::AlignCenter | Qt::TextWordWrap, tr("Nenhuma laje neste piso."));
        return;
    }
    // Escala comum a todas as lajes do piso.
    const auto value = [&](const slabs::SlabDesign& d, const slabs::PlatePoint& q) {
        switch (quantity_) {
        case Quantity::Deflection: return q.w[1] * d.cracking * (1 + d.creep);
        case Quantity::Mx: return q.mx[0];
        case Quantity::My: return q.my[0];
        case Quantity::Mxy: return q.mxy[0];
        default: return 0.0;
        }
    };
    double largest = 0;
    for (const auto& d : floors_)
        for (const auto& q : d.field.points) largest = std::max(largest, std::abs(value(d, q)));

    for (const auto& d : floors_) {
        if (quantity_ == Quantity::Situation) {
            p.fillPath(outline(d.region), d.failures.empty() ? QColor(215, 238, 218) : QColor(250, 208, 204));
        } else if (d.field.nx > 0 && d.field.ny > 0) {
            for (int j = 0; j < d.field.ny; ++j)
                for (int i = 0; i < d.field.nx; ++i) {
                    if (!d.field.covers(i, j)) continue;
                    double mean = 0;
                    for (int k = 0; k < 4; ++k) mean += value(d, d.field.at(i + k % 2, j + k / 2)) / 4;
                    QColor colour = quantity_ == Quantity::Deflection
                                        ? utilizationColor(d.limit > 0 ? mean / d.limit : 0)
                                        : signedColour(mean, largest);
                    if (quantity_ == Quantity::Deflection) colour.setAlpha(170);
                    const auto& a = d.field.at(i, j);
                    const auto& b = d.field.at(i + 1, j + 1);
                    p.fillRect(screenRect({a.x, b.x, a.y, b.y, 0}).adjusted(0, 0, 0.6, 0.6), colour);
                }
        }
    }
    p.setRenderHint(QPainter::Antialiasing);
    for (const auto& d : floors_) {
        const QRectF whole = screenRect(d.rect);
        const bool marked = marked_.contains(d.id);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(marked ? QColor(230, 126, 34) : QColor(60, 65, 75), marked ? 3 : 1.5));
        p.drawPath(outline(d.region));
        // Lados contínuos: traço duplo por dentro.
        const QLineF edges[4] = {{whole.bottomLeft(), whole.bottomRight()}, {whole.topRight(), whole.bottomRight()},
                                 {whole.topLeft(), whole.topRight()}, {whole.topLeft(), whole.bottomLeft()}};
        const QPointF inward[4] = {{0, -4}, {-4, 0}, {0, 4}, {4, 0}};
        p.setPen(QPen(QColor(60, 65, 75), 1.5, Qt::DashLine));
        for (int e = 0; e < 4; ++e)
            if (d.continuous[static_cast<std::size_t>(e)]) p.drawLine(edges[e].translated(inward[e]));
        // Por malha: traço cheio e grosso onde há viga.
        p.setPen(QPen(QColor(60, 65, 75), 3.5));
        for (const auto& l : d.lines) {
            const auto& s = l.support;
            p.drawLine(s.alongX ? QLineF(screenPoint(s.from, s.at), screenPoint(s.to, s.at)) : QLineF(screenPoint(s.at, s.from), screenPoint(s.at, s.to)));
        }

        QStringList text{QString("L%1").arg(d.id), tr("h = %1 cm").arg(decimal(d.h * 100, 0))};
        if (quantity_ == Quantity::Deflection)
            text << tr("%1 mm (lim. %2)").arg(decimal(d.deflection * 1000, 1), decimal(d.limit * 1000, 1));
        if (quantity_ == Quantity::Situation)
            for (const auto& s : d.steel) {
                if (s.face == slabs::SlabFace::BottomX) text << "x: " + slabSteelChoice(s);
                if (s.face == slabs::SlabFace::BottomY) text << "y: " + slabSteelChoice(s);
            }
        text.removeDuplicates();
        const QString label = text.join('\n');
        // O nome vai na maior parte da laje; num retângulo, no centro.
        const auto parts = d.region.parts();
        const QRectF box = screenRect(*std::max_element(parts.begin(), parts.end(), [](const auto& a, const auto& b) { return a.lx() * a.ly() < b.lx() * b.ly(); }));
        const QRectF needed = p.boundingRect(box, Qt::AlignCenter, label);
        if (needed.width() <= box.width() && needed.height() <= box.height()) {
            p.fillRect(needed.adjusted(-3, -1, 3, 1), QColor(255, 255, 255, 215));
            p.setPen(QColor(25, 30, 40));
            p.drawText(box, Qt::AlignCenter, label);
        } else {
            p.setPen(QColor(25, 30, 40));
            p.drawText(box, Qt::AlignCenter, QString("L%1").arg(d.id));
        }
    }
    p.setPen(QColor(60, 65, 75));
    QString legend;
    switch (quantity_) {
    case Quantity::Situation:
        legend = tr("Verde atende, vermelho não atende. Tracejado: lado contínuo (engastado). Linha grossa: "
                    "viga de um piso por malha.");
        break;
    case Quantity::Deflection:
        legend = tr("Flecha total / l/250: verde até 60%, verde-amarelo até 80%, amarelo até 100%, vermelho acima. "
                    "Máxima no piso: %1 mm.")
                     .arg(decimal(largest * 1000, 1));
        break;
    default:
        legend = (quantity_ == Quantity::Mxy ? tr("Momento de torção; o sinal só indica o sentido. Máximo: %1 kN·m/m.")
                                             : tr("Azul traciona embaixo, vermelho traciona em cima. Máximo: %1 kN·m/m."))
                     .arg(decimal(largest / 1000, 2));
    }
    p.drawText(QRectF(8, height() - kLegend, width() - 16, kLegend - 4), Qt::AlignCenter | Qt::TextWordWrap, legend);
    p.drawText(QRectF(8, 4, width() - 16, 20), Qt::AlignLeft, tr("Planta: x para a direita, y para cima"));
}

SlabDialog::SlabDialog(Document* document, QWidget* parent)
    : QDialog(parent), document_(document), elements_(document->selectedElements()),
      nodes_(document->selectedNodes()) {
    setObjectName("slabDialog");
    setWindowTitle(tr("Lajes maciças"));
    QSize size(1240, 760);
    if (const auto* display = screen()) size = size.boundedTo(display->availableGeometry().size() - QSize(40, 60));
    resize(size);
    setWindowFlag(Qt::WindowMaximizeButtonHint);

    auto* form = new QFormLayout;
    material_ = new QComboBox;
    material_->setObjectName("slabMaterial");
    material_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    addConcretes(material_, document->model());
    form->addRow(tr("Material"), material_);
    const auto field = [&](QLineEdit*& edit, const char* name, const QString& label, double value,
                           const QString& tip = {}) {
        edit = new QLineEdit(plain(value));
        edit->setObjectName(name);
        edit->setMaximumWidth(80);
        edit->setToolTip(tip);
        form->addRow(label, edit);
    };
    field(thickness_, "slabThickness", tr("Espessura h (cm)"), 10);
    field(finishes_, "slabFinishes", tr("Revestimento (kN/m²)"), 1.0,
          tr("Piso, contrapiso e reboco. O peso próprio da laje é somado à parte."));
    field(live_, "slabLive", tr("Sobrecarga de uso (kN/m²)"), 1.5,
          tr("Em residências, salas e dormitórios usam 1,5 kN/m². Confira o uso do ambiente na NBR 6120."));
    psi_ = new QComboBox;
    psi_->setObjectName("slabPsi2");
    psi_->addItem(tr("0,3 — residencial"), 0.3);
    psi_->addItem(tr("0,4 — comercial, escritórios"), 0.4);
    psi_->addItem(tr("0,6 — depósito, garagem"), 0.6);
    form->addRow(tr("ψ2 (flecha)"), psi_);
    field(cover_, "slabCover", tr("Cobrimento (cm)"), 2.5);
    field(edge_, "slabEdgeLoad", tr("Carga na borda livre (kN/m)"), 0,
          tr("Permanente: guarda-corpo, mureta ou parede na borda sem viga."));
    phi_ = new QComboBox;
    phi_->setObjectName("slabPhi");
    phi_->addItem(tr("Automática"), 0.0);
    for (double d : slabs::slabDiameters()) phi_->addItem(QString::fromUtf8("φ") + plain(units::toMilli(d)) + " mm", d);
    form->addRow(tr("Bitola"), phi_);

    const auto button = [&](const QString& text, const char* name, const std::function<void()>& run) {
        auto* b = new QPushButton(text);
        b->setObjectName(name);
        b->setAutoDefault(false);
        connect(b, &QPushButton::clicked, this, run);
        return b;
    };
    auto* create = button(elements_.isEmpty() && nodes_.isEmpty() ? tr("Criar em todos os vãos livres")
                                                                  : tr("Criar nos vãos selecionados"),
                          "slabCreate", [this] {
                              if (const auto slab = readForm()) {
                                  document_->setSlabTemplate(*slab);
                                  document_->createSlabs(*slab, elements_, nodes_, irregular_->isChecked());
                                  refresh();
                              }
                          });
    auto* apply = button(tr("Aplicar às marcadas"), "slabApply", [this] {
        const auto ids = marked();
        if (ids.isEmpty()) {
            status_->setText(tr("Marque na tabela as lajes que devem receber estes dados."));
            return;
        }
        if (const auto slab = readForm()) {
            document_->setSlabTemplate(*slab);
            document_->editSlabs(ids, *slab);
            refresh();
        }
    });
    auto* erase = button(tr("Excluir marcadas"), "slabDelete", [this] {
        if (const auto ids = marked(); !ids.isEmpty()) {
            document_->removeSlabs(ids);
            refresh();
        }
    });
    auto* close = button(tr("Fechar"), "slabClose", [this] { reject(); });

    auto* left = new QWidget;
    auto* leftLayout = new QVBoxLayout(left);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->addLayout(form);
    irregular_ = new QCheckBox(tr("Também nos vãos em L, T ou U"));
    irregular_->setObjectName("slabIrregular");
    irregular_->setToolTip(tr("O piso com uma laje dessas passa a ser calculado por malha."));
    irregular_->setVisible(elements_.isEmpty() && nodes_.isEmpty());
    leftLayout->addWidget(irregular_);
    leftLayout->addWidget(create);
    leftLayout->addWidget(apply);
    leftLayout->addWidget(erase);
    mesh_ = new QCheckBox(tr("Calcular todas por malha"));
    mesh_->setObjectName("slabMeshAll");
    mesh_->setChecked(document_->analysisOptions().slabMesh);
    mesh_->setToolTip(tr("Placa contínua sobre vigas que cedem, no lugar das charneiras plásticas. Muda as cargas das vigas."));
    connect(mesh_, &QCheckBox::toggled, this, [this](bool on) { document_->setSlabMesh(on); });
    leftLayout->addWidget(mesh_);
    auto* hint = new QLabel(tr("Aqui se criam as lajes com vigas em volta. Para uma laje em balanço, com borda sem viga ou com "
                               "abertura, feche esta janela e desenhe com a ferramenta Laje livre (C): o piso dela "
                               "é calculado por malha. As cargas vão para as vigas no cálculo (F5).\n\nPara repetir um pavimento, selecione e copie com "
                               "Ctrl+C: as lajes vão junto."));
    hint->setWordWrap(true);
    leftLayout->addWidget(hint);
    leftLayout->addStretch(1);
    left->setMaximumWidth(300);

    table_ = new QTableWidget(0, 8);
    table_->setObjectName("slabTable");
    table_->setHorizontalHeaderLabels({tr("Laje"), tr("Cota (m)"), tr("Vãos (m)"), tr("h (cm)"), tr("p (kN/m²)"),
                                       tr("Flecha / limite (mm)"), tr("Aço (kg)"), tr("Situação")});
    table_->verticalHeader()->hide();
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setStretchLastSection(true);

    quantity_ = new QComboBox;
    quantity_->setObjectName("slabQuantity");
    quantity_->addItems({tr("Situação e armaduras"), tr("Flecha"), tr("Momento Mx"), tr("Momento My"),
                         tr("Torção Mxy")});
    plan_ = new SlabPlanDrawing;
    report_ = new QTextEdit;
    report_->setObjectName("slabReport");
    report_->setReadOnly(true);
    report_->setMinimumWidth(340);

    auto* planBox = new QWidget;
    auto* planLayout = new QVBoxLayout(planBox);
    planLayout->setContentsMargins(0, 0, 0, 0);
    auto* pick = new QHBoxLayout;
    pick->addWidget(new QLabel(tr("Mostrar na planta:")));
    pick->addWidget(quantity_);
    pick->addStretch(1);
    planLayout->addLayout(pick);
    planLayout->addWidget(plan_, 1);

    auto* bottom = new QSplitter(Qt::Horizontal);
    bottom->addWidget(planBox);
    bottom->addWidget(report_);
    bottom->setSizes({380, 560});
    auto* right = new QSplitter(Qt::Vertical);
    right->addWidget(table_);
    right->addWidget(bottom);
    right->setSizes({200, 500});

    auto* top = new QHBoxLayout;
    top->addWidget(left);
    top->addWidget(right, 1);
    status_ = new QLabel;
    status_->setObjectName("slabStatus");
    status_->setWordWrap(true);
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(status_, 1);
    buttons->addWidget(close);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(top, 1);
    layout->addLayout(buttons);

    connect(table_, &QTableWidget::itemSelectionChanged, this, [this] {
        if (filling_) return;
        const auto rows = table_->selectionModel()->selectedRows();
        if (rows.isEmpty()) return;
        const int row = table_->currentRow() >= 0 && table_->item(table_->currentRow(), 0)->isSelected()
                            ? table_->currentRow()
                            : rows.front().row();
        current_ = table_->item(row, 0)->data(Qt::UserRole).toInt();
        if (const auto found = document_->model().slabs().find(current_); found != document_->model().slabs().end())
            loadForm(found->second);
        showCurrent();
    });
    connect(quantity_, &QComboBox::currentIndexChanged, this, [this] { showCurrent(); });
    plan_->picked = [this](int id) { select(id); };
    // Desfazer com a janela aberta atualiza a tabela.
    connect(document_, &Document::changed, this, [this] { refresh(); });
    refresh();
    // Abre na laje selecionada no desenho; sem uma, na primeira.
    if (const auto& chosen = document_->selectedSlabs(); !chosen.isEmpty()) select(*chosen.begin());
    else if (!document_->model().slabs().empty()) select(document_->model().slabs().begin()->first);
}

std::optional<model::Slab> SlabDialog::readForm() {
    model::Slab slab;
    if (material_->currentIndex() < 0) {
        status_->setText(tr("Cadastre um material de concreto primeiro."));
        return std::nullopt;
    }
    slab.material = material_->currentData().toInt();
    const std::pair<QLineEdit*, std::pair<double*, double>> fields[] = {
        {thickness_, {&slab.thickness, 1e-2}},
        {finishes_, {&slab.finishes, 1e3}},
        {live_, {&slab.live, 1e3}},
        {cover_, {&slab.cover, 1e-2}},
        {edge_, {&slab.edgeLoad, 1e3}}};
    for (const auto& [edit, target] : fields) {
        const auto value = units::parseDecimal(edit->text().toStdString());
        if (!value) {
            status_->setText(tr("\"%1\" não é um número.").arg(edit->text()));
            return std::nullopt;
        }
        *target.first = *value * target.second;
    }
    slab.psi2 = psi_->currentData().toDouble();
    slab.phi = phi_->currentData().toDouble();
    status_->clear();
    return slab;
}

void SlabDialog::loadForm(const model::Slab& slab) {
    const int m = material_->findData(slab.material);
    if (m >= 0) material_->setCurrentIndex(m);
    thickness_->setText(plain(slab.thickness * 100));
    finishes_->setText(plain(slab.finishes / 1000));
    live_->setText(plain(slab.live / 1000));
    cover_->setText(plain(slab.cover * 100));
    edge_->setText(plain(slab.edgeLoad / 1000));
    const auto pick = [](QComboBox* box, double value) {
        for (int i = 0; i < box->count(); ++i)
            if (std::abs(box->itemData(i).toDouble() - value) < 1e-9) box->setCurrentIndex(i);
    };
    pick(psi_, slab.psi2);
    pick(phi_, slab.phi);
}

QSet<int> SlabDialog::marked() const {
    QSet<int> out;
    for (const auto& index : table_->selectionModel()->selectedRows())
        out.insert(table_->item(index.row(), 0)->data(Qt::UserRole).toInt());
    return out;
}

void SlabDialog::select(int id) {
    for (int r = 0; r < table_->rowCount(); ++r)
        if (table_->item(r, 0)->data(Qt::UserRole).toInt() == id) {
            table_->selectRow(r);
            return;
        }
}

void SlabDialog::refresh() {
    const auto keep = marked();
    {
        const QSignalBlocker block(mesh_);
        mesh_->setChecked(document_->analysisOptions().slabMesh);
    }
    filling_ = true;
    // Um concreto pronto que entrou no projeto passa a ter o número dele.
    const QString concreteName = material_->currentText();
    material_->clear();
    addConcretes(material_, document_->model());
    material_->setCurrentIndex(std::max(0, material_->findText(concreteName)));
    table_->setRowCount(0);
    const auto& floors = document_->slabDesigns();
    int failing = 0;
    for (const auto& d : floors) {
        const int r = table_->rowCount();
        table_->insertRow(r);
        const bool solved = d.errors.empty();
        QString situation = tr("atende");
        if (!solved) situation = QString::fromStdString(d.errors.front());
        else if (!d.failures.empty()) situation = tr("não atende: ") + QString::fromStdString(d.failures.front());
        failing += !d.ok();
        const QStringList cells{
            QString("L%1").arg(d.id),
            solved ? decimal(d.rect.z, 2) : QString("—"),
            solved ? decimal(d.rect.lx(), 2) + " × " + decimal(d.rect.ly(), 2) +
                         (d.region.area() < d.rect.lx() * d.rect.ly() - 1e-6 ? " (" + decimal(d.region.area(), 2) + " m²)" : QString())
                   : QString("—"),
            decimal(d.h * 100, 0),
            solved ? decimal(d.load / 1000, 2) : QString("—"),
            solved ? decimal(d.deflection * 1000, 1) + " / " + decimal(d.limit * 1000, 1) : QString("—"),
            solved ? decimal(d.steelMass, 1) : QString("—"),
            situation};
        for (int c = 0; c < cells.size(); ++c) {
            auto* item = new QTableWidgetItem(cells[c]);
            item->setData(Qt::UserRole, d.id);
            item->setToolTip(c == 7 ? situation : QString());
            if (c == 7) item->setForeground(d.ok() ? QColor(40, 140, 70) : QColor(200, 30, 30));
            table_->setItem(r, c, item);
        }
    }
    table_->setSelectionMode(QAbstractItemView::MultiSelection);
    for (int r = 0; r < table_->rowCount(); ++r)
        if (keep.contains(table_->item(r, 0)->data(Qt::UserRole).toInt())) table_->selectRow(r);
    table_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    filling_ = false;
    if (!document_->model().slabs().count(current_))
        current_ = floors.empty() ? 0 : floors.front().id;
    if (floors.empty()) status_->setText(tr("Ainda não há lajes."));
    else if (failing) status_->setText(tr("<b style='color:#c81e1e'>%1 de %2 laje(s) não atendem.</b>")
                                           .arg(failing)
                                           .arg(floors.size()));
    else status_->setText(tr("<b style='color:#288c46'>%1 laje(s), todas atendem.</b>").arg(floors.size()));
    showCurrent();
}

void SlabDialog::showCurrent() {
    const auto& floors = document_->slabDesigns();
    const auto found = std::find_if(floors.begin(), floors.end(), [&](const auto& d) { return d.id == current_; });
    if (found == floors.end()) {
        plan_->show(document_->model(), {}, 0, SlabPlanDrawing::Quantity::Situation, {});
        report_->clear();
        return;
    }
    plan_->show(document_->model(), floors, found->rect.z,
                static_cast<SlabPlanDrawing::Quantity>(quantity_->currentIndex()), marked());
    report_->setHtml(slabReportHtml(document_->model(), *found));
}
}
