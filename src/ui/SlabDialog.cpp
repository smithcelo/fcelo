#include "ui/SlabDialog.h"
#include "ui/SlabBearing.h"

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
    setMinimumSize(260, 260);
    setCursor(Qt::PointingHandCursor);
}

void SlabPlanDrawing::show(const model::StructuralModel& model, const std::vector<slabs::SlabDesign>& floors,
                           double level, Quantity quantity, const QSet<int>& marked) {
    floors_.clear();
    for (const auto& d : floors)
        if (d.errors.empty() && std::abs(d.rect.z - level) < 1e-4) floors_.push_back(d);
    sides_.clear();
    for (const auto& d : floors_) sides_[d.id] = slabs::supportSides(model, model.slabs().at(d.id));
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

        // Pilares sem viga, com a cor da punção.
        for (const auto& c : d.columns) {
            const auto low = c.input.column.low(), high = c.input.column.high();
            const QRectF where = screenRect({c.x + low[0], c.x + high[0], c.y + low[1], c.y + high[1], 0});
            p.setBrush(c.result.failures.empty() ? c.result.studs.layers ? QColor(225, 160, 40) : QColor(70, 150, 85) : QColor(200, 40, 40));
            p.setPen(QPen(QColor(60, 65, 75), 1));
            c.input.column.round() ? p.drawEllipse(where) : p.drawRect(where);
            p.setBrush(Qt::NoBrush);
        }

        QStringList text{QString("L%1").arg(d.id), tr("h = %1 cm").arg(decimal(d.h * 100, 0))};
        if (quantity_ == Quantity::Deflection)
            text << tr("%1 mm (lim. %2)").arg(decimal(d.net() * 1000, 1), decimal(d.limit * 1000, 1));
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
        QRectF needed = p.boundingRect(box, Qt::AlignCenter, label);
        // Com espaço também para as setas; senão, só o nome.
        const bool fits = needed.width() + 48 <= box.width() && needed.height() + 44 <= box.height();
        if (!fits) needed = p.boundingRect(box, Qt::AlignCenter, QString("L%1").arg(d.id));
        if (fits) {
            p.fillRect(needed.adjusted(-3, -1, 3, 1), QColor(255, 255, 255, 215));
            p.setPen(QColor(25, 30, 40));
            p.drawText(box, Qt::AlignCenter, label);
        } else {
            p.setPen(QColor(25, 30, 40));
            p.drawText(box, Qt::AlignCenter, QString("L%1").arg(d.id));
        }
        drawBearing(p, *std::max_element(parts.begin(), parts.end(), [](const auto& a, const auto& b) { return a.lx() * a.ly() < b.lx() * b.ly(); }),
                    sides_.at(d.id), [this](double x, double y) { return screenPoint(x, y); }, needed.size(), QColor(35, 80, 140));
    }
    p.setPen(QColor(60, 65, 75));
    QString legend;
    switch (quantity_) {
    case Quantity::Situation:
        legend = tr("Verde atende, vermelho não atende. Setas: lados em que a laje se apoia. Tracejado: lado contínuo (engastado). "
                    "Linha grossa: viga de um piso por malha.");
        if (std::any_of(floors_.begin(), floors_.end(), [](const auto& d) { return !d.columns.empty(); }))
            legend = tr("Verde atende, vermelho não atende. Nos pilares, a punção: verde passa sem armadura, laranja com conectores, vermelho não passa.");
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
    setWindowTitle(tr("Lajes"));
    QSize size(1240, 760);
    if (const auto* display = screen()) size = size.boundedTo(display->availableGeometry().size() - QSize(40, 60));
    resize(size);
    setWindowFlag(Qt::WindowMaximizeButtonHint);

    auto* form = form_ = new QFormLayout;
    const auto combo = [&](QComboBox*& box, const char* name, const QString& label, const QString& tip = {}) {
        box = new QComboBox;
        box->setObjectName(name);
        box->setToolTip(tip);
        box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        form->addRow(label, box);
    };
    combo(kind_, "slabKind", tr("Tipo"));
    kind_->addItem(tr("Maciça"), static_cast<int>(model::SlabKind::Solid));
    kind_->addItem(tr("Treliçada (vigotas)"), static_cast<int>(model::SlabKind::Joist));
    kind_->addItem(tr("Nervurada moldada no local"), static_cast<int>(model::SlabKind::Ribbed));
    combo(bearing_, "slabBearing", tr("Apoio"), tr("Em todas as vigas: a laje trabalha nas duas direções. Biapoiada: vence um vão só e descarrega em duas "
                                                    "vigas, sem contar com as lajes vizinhas. As setas na planta mostram onde ela se apoia."));
    addSlabBearings(bearing_);
    combo(preset_, "slabPreset", tr("Medidas prontas"), tr("Preenche altura, capa, nervura e distância entre eixos. Depois dá para mudar."));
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
    field(topping_, "slabTopping", tr("Capa (cm)"), 4, tr("Concreto sobre o enchimento. No mínimo 4 cm e 1/15 da distância livre entre nervuras."));
    field(ribWidth_, "slabRibWidth", tr("Largura da nervura (cm)"), 10, tr("A parte cheia entre os enchimentos. Nas treliçadas, sem a sobra da base da vigota."));
    field(ribSpacing_, "slabRibSpacing", tr("Entre eixos (cm)"), 50, tr("Distância de uma nervura à outra. Acima de 65 cm a norma pede mais verificações."));
    combo(way_, "slabWay", tr("Direção das nervuras"));
    combo(filler_, "slabFiller", tr("Enchimento"), tr("Entra no peso próprio e no quantitativo."));
    filler_->addItem(tr("EPS (isopor)"), 150.0);
    filler_->addItem(tr("Lajota cerâmica"), 5000.0);
    filler_->addItem(tr("Nenhum (cubeta retirada)"), 0.0);
    combo(truss_, "slabTruss", tr("Treliça"), tr("Os fios de baixo contam na armadura da vigota."));
    truss_->addItem(tr("Automática, pela altura"), QString());
    for (const auto& t : slabs::trusses())
        truss_->addItem(tr("%1 (%2 cm)").arg(QString::fromStdString(t.name)).arg(plain(std::round(t.height * 1000) / 10)), QString::fromStdString(t.name));
    field(solid_, "slabSolid", tr("Faixa maciça nos apoios (cm)"), 0, tr("Trecho sem enchimento junto das vigas que as nervuras cruzam. Se faltar, o programa diz quanto."));
    field(camber_, "slabCamber", tr("Contraflecha (cm)"), 0, tr("Curvatura para cima dada no escoramento. Conta até l/350."));
    continuous_ = new QCheckBox(tr("Contar com a continuidade"));
    continuous_->setObjectName("slabContinuous");
    continuous_->setToolTip(tr("Marcada: momento negativo sobre as vigas entre lajes, e menos aço embaixo. Desmarcada: cada vão se resolve sozinho, "
                               "como é usual nas treliçadas."));
    form->addRow(QString(), continuous_);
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

    connect(kind_, &QComboBox::activated, this, [this] {
        // Trocar de tipo parte das medidas usuais dele.
        const auto kind = static_cast<model::SlabKind>(kind_->currentData().toInt());
        showKind();
        if (kind != model::SlabKind::Solid) preset_->setCurrentIndex(kind == model::SlabKind::Joist ? 2 : 1), emit preset_->activated(preset_->currentIndex());
        continuous_->setChecked(kind == model::SlabKind::Ribbed);
        way_->setCurrentIndex(kind == model::SlabKind::Ribbed ? 3 : 0);
    });
    connect(preset_, &QComboBox::activated, this, [this](int index) {
        const QStringList v = preset_->itemData(index).toString().split(';');
        if (v.size() < 5) return;
        thickness_->setText(v[0]), topping_->setText(v[1]), ribWidth_->setText(v[2]), ribSpacing_->setText(v[3]);
        filler_->setCurrentIndex(v[4].toInt());
    });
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
    auto* flat = button(tr("Criar laje lisa sobre os pilares"), "slabFlat", [this] {
        const auto slab = readForm();
        if (!slab) return;
        double beyond = -1;
        if (const QString text = beyond_->text().trimmed(); !text.isEmpty()) {
            const auto v = units::parseDecimal(text.toStdString());
            if (!v || *v < 0 || *v > 400) {
                status_->setText(tr("<b style='color:#c81e1e'>\"%1\" não é uma distância válida.</b>").arg(text.toHtmlEscaped()));
                return;
            }
            beyond = *v / 100;
        }
        document_->setSlabTemplate(*slab);
        document_->createFlatSlabs(*slab, beyond, nodes_);
        refresh();
    });
    flat->setToolTip(tr("Sem vigas, apoiada direto nos pilares, em cada piso que tem pilares e ainda não tem laje. Mínimo de 16 cm. O programa "
                        "verifica a punção e arma a laje sobre os pilares."));
    beyond_ = new QLineEdit;
    beyond_->setObjectName("slabBeyond");
    beyond_->setMaximumWidth(80);
    beyond_->setPlaceholderText(tr("face"));
    beyond_->setToolTip(tr("Do eixo dos pilares de fora até a borda da laje lisa. Vazio: a borda fica na face de fora dos pilares."));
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
    auto* flatRow = new QHBoxLayout;
    flatRow->addWidget(new QLabel(tr("Borda além do eixo (cm)")));
    flatRow->addStretch(1);
    flatRow->addWidget(beyond_);
    leftLayout->addWidget(flat);
    leftLayout->addLayout(flatRow);
    leftLayout->addWidget(apply);
    leftLayout->addWidget(erase);
    edges_ = new QCheckBox(tr("Armadura em cima nas bordas"));
    edges_->setObjectName("slabEdges");
    edges_->setChecked(document_->analysisOptions().slabEdgeSteel);
    edges_->setToolTip(tr("O mínimo da norma onde a laje se liga à viga e não há outra do outro lado. Vale para todas as lajes fora da malha; "
                          "na malha ela já vai."));
    connect(edges_, &QCheckBox::toggled, this, [this](bool on) { document_->setSlabEdgeSteel(on); });
    leftLayout->addWidget(edges_);
    mesh_ = new QCheckBox(tr("Calcular todas por malha"));
    mesh_->setObjectName("slabMeshAll");
    mesh_->setChecked(document_->analysisOptions().slabMesh);
    mesh_->setToolTip(tr("Placa contínua sobre vigas que cedem, no lugar das charneiras plásticas. Muda as cargas das vigas."));
    connect(mesh_, &QCheckBox::toggled, this, [this](bool on) { document_->setSlabMesh(on); });
    leftLayout->addWidget(mesh_);
    auto* hint = new QLabel(tr("Aqui se criam as lajes com vigas em volta e as lisas, direto nos pilares. Para uma laje em balanço, com borda sem viga ou com "
                               "abertura, feche esta janela e desenhe com a ferramenta Laje livre (C): o piso dela "
                               "é calculado por malha. As cargas vão para as vigas no cálculo (F5).\n\nPara repetir um pavimento, selecione e copie com "
                               "Ctrl+C: as lajes vão junto."));
    hint->setWordWrap(true);
    leftLayout->addWidget(hint);
    leftLayout->addStretch(1);
    auto* scroll = new QScrollArea;
    scroll->setWidget(left);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setFixedWidth(385);
    for (auto* box : left->findChildren<QComboBox*>()) box->setMaximumWidth(150);
    showKind();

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
    report_->setMinimumWidth(420);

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
    bottom->setSizes({330, 660});
    auto* right = new QSplitter(Qt::Vertical);
    right->addWidget(table_);
    right->addWidget(bottom);
    right->setSizes({200, 500});

    auto* top = new QHBoxLayout;
    top->addWidget(scroll);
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
        {edge_, {&slab.edgeLoad, 1e3}},
        {topping_, {&slab.ribs.topping, 1e-2}},
        {ribWidth_, {&slab.ribs.width, 1e-2}},
        {ribSpacing_, {&slab.ribs.spacing, 1e-2}},
        {solid_, {&slab.ribs.solid, 1e-2}},
        {camber_, {&slab.ribs.camber, 1e-2}}};
    slab.kind = static_cast<model::SlabKind>(kind_->currentData().toInt());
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
    slab.ribs.way = way_->currentData().toInt();
    slab.ribs.filler = filler_->currentData().toDouble();
    slab.ribs.truss = truss_->currentData().toString().toStdString();
    slab.ribs.continuous = continuous_->isChecked();
    if (!slab.ribbed()) slab.ribs = {}, slab.way = bearing_->currentData().toInt();
    status_->clear();
    return slab;
}

void SlabDialog::showKind() {
    const auto kind = static_cast<model::SlabKind>(kind_->currentData().toInt());
    const bool ribbed = kind != model::SlabKind::Solid, joist = kind == model::SlabKind::Joist;
    for (QWidget* w : std::initializer_list<QWidget*>{preset_, topping_, ribWidth_, ribSpacing_, way_, filler_, solid_, camber_, continuous_}) form_->setRowVisible(w, ribbed);
    form_->setRowVisible(bearing_, !ribbed);
    form_->setRowVisible(truss_, joist);
    if (auto* label = qobject_cast<QLabel*>(form_->labelForField(thickness_))) label->setText(ribbed ? tr("Altura total h (cm)") : tr("Espessura h (cm)"));
    const auto way = way_->currentData();
    way_->clear();
    way_->addItem(tr("No menor vão"), 0);
    way_->addItem(tr("Paralelas a X"), 1);
    way_->addItem(tr("Paralelas a Y"), 2);
    if (!joist) way_->addItem(tr("Nas duas"), 3);
    way_->setCurrentIndex(std::max(0, way_->findData(way)));
    // Altura; capa; largura; entre eixos; enchimento.
    preset_->clear();
    preset_->addItem(tr("Escolher..."));
    if (joist)
        for (const auto& [name, values] : {std::pair{"H12 (8+4), EPS", "12;4;10;50;0"}, {"H16 (12+4), EPS", "16;4;10;50;0"}, {"H20 (16+4), EPS", "20;4;10;50;0"},
                                           {"H25 (20+5), EPS", "25;5;10;50;0"}, {"H30 (25+5), EPS", "30;5;10;50;0"}, {"H12 (8+4), lajota", "12;4;10;42;1"},
                                           {"H16 (12+4), lajota", "16;4;10;42;1"}, {"H20 (16+4), lajota", "20;4;10;42;1"}})
            preset_->addItem(QString::fromUtf8(name), QString(values));
    else
        for (const auto& [name, values] : {std::pair{"21+5, nervura de 12 a cada 60", "26;5;12;60;2"}, {"26+5, nervura de 12 a cada 60", "31;5;12;60;2"},
                                           {"20+5 com EPS, 10 a cada 60", "25;5;10;60;0"}, {"25+5 com EPS, 12 a cada 60", "30;5;12;60;0"}})
            preset_->addItem(QString::fromUtf8(name), QString(values));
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
    kind_->setCurrentIndex(kind_->findData(static_cast<int>(slab.kind)));
    showKind();
    bearing_->setCurrentIndex(std::max(0, bearing_->findData(slab.way)));
    if (slab.ribbed()) {
        const auto& r = slab.ribs;
        topping_->setText(plain(r.topping * 100)), ribWidth_->setText(plain(r.width * 100)), ribSpacing_->setText(plain(r.spacing * 100));
        solid_->setText(plain(r.solid * 100)), camber_->setText(plain(r.camber * 100));
        way_->setCurrentIndex(std::max(0, way_->findData(r.way)));
        // Um peso que não está na lista (vindo de outro arquivo) não se perde.
        pick(filler_, r.filler);
        if (std::abs(filler_->currentData().toDouble() - r.filler) > 1e-6)
            filler_->addItem(QString::fromStdString(slabs::fillerName(r.filler)), r.filler), filler_->setCurrentIndex(filler_->count() - 1);
        truss_->setCurrentIndex(std::max(0, truss_->findData(QString::fromStdString(r.truss))));
        continuous_->setChecked(r.continuous);
    }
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
        const QSignalBlocker other(edges_);
        edges_->setChecked(document_->analysisOptions().slabEdgeSteel);
    }
    filling_ = true;
    // Um concreto pronto que entrou no projeto passa a ter o número dele.
    const QString concreteName = material_->currentText();
    material_->clear();
    addConcretes(material_, document_->model());
    if (const int i = material_->findText(concreteName); i >= 0) material_->setCurrentIndex(i);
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
            decimal(d.h * 100, 0) + (d.ribbed() ? " " + slabKindName(d.kind) : QString()),
            solved ? decimal(d.load / 1000, 2) : QString("—"),
            solved ? decimal(d.net() * 1000, 1) + " / " + decimal(d.limit * 1000, 1) : QString("—"),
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
