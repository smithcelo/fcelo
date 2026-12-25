#include "ui/StairDialog.h"

#include "core/drawing/Sheets.h"
#include "core/units/Number.h"
#include "ui/PresetItems.h"
#include "ui/ResultsText.h"
#include "ui/SheetExport.h"

#include <QCheckBox>
#include <QFormLayout>
#include <QGroupBox>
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
#include <QTabWidget>
#include <QTableWidget>
#include <QTextEdit>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

namespace viga::ui {
namespace {
QString decimal(double value, int places) { return QString::number(value, 'f', places).replace('.', ','); }
QString plain(double value) { return QString::fromStdString(units::formatDecimal(value)); }
// Arredonda ao décimo de milímetro só para mostrar.
QString centimetres(double v) { return plain(std::round(v * 1e5) / 1e3); }

QTableWidget* table(const char* name, const QStringList& columns) {
    auto* t = new QTableWidget(0, static_cast<int>(columns.size()));
    t->setObjectName(name);
    t->setHorizontalHeaderLabels(columns);
    t->verticalHeader()->hide();
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    t->setSelectionMode(QAbstractItemView::ExtendedSelection);
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    t->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    t->horizontalHeader()->setStretchLastSection(true);
    return t;
}
QSet<int> marked(const QTableWidget* t) {
    QSet<int> out;
    for (const auto& index : t->selectionModel()->selectedRows()) out.insert(t->item(index.row(), 0)->data(Qt::UserRole).toInt());
    return out;
}
void mark(QTableWidget* t, const QSet<int>& ids) {
    t->clearSelection();
    t->setSelectionMode(QAbstractItemView::MultiSelection);
    for (int r = 0; r < t->rowCount(); ++r)
        if (ids.contains(t->item(r, 0)->data(Qt::UserRole).toInt())) t->selectRow(r);
    t->setSelectionMode(QAbstractItemView::ExtendedSelection);
}
int currentOf(const QTableWidget* t) {
    const auto rows = t->selectionModel()->selectedRows();
    if (rows.isEmpty()) return 0;
    const int now = t->currentRow();
    const int row = now >= 0 && t->item(now, 0)->isSelected() ? now : rows.front().row();
    return t->item(row, 0)->data(Qt::UserRole).toInt();
}
QScrollArea* column(QWidget* inside) {
    auto* scroll = new QScrollArea;  // telas baixas
    scroll->setWidget(inside);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setFixedWidth(std::clamp(inside->sizeHint().width() + 24, 350, 430));
    return scroll;
}
QString span(double a, double b) { return decimal(a, 2) + "–" + decimal(b, 2); }
}

StairView::StairView(QWidget* parent) : QWidget(parent) {
    setObjectName("stairView");
    setMinimumSize(320, 220);
    setToolTip(tr("Roda do mouse: aproxima. Arrastar: move. Duplo clique: mostra tudo."));
}
void StairView::show(const drawing::Drawing& drawing) {
    const auto a = drawing_.bounds(), b = drawing.bounds();
    // Outra escada: volta a caber inteira.
    if (std::abs(a.width() - b.width()) + std::abs(a.height() - b.height()) > 1) zoom_ = 1, shift_ = {};
    drawing_ = drawing, why_.clear();
    update();
}
void StairView::clear(const QString& why) {
    drawing_ = {}, why_ = why;
    update();
}
void StairView::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), Qt::white);
    p.setRenderHint(QPainter::Antialiasing);
    const auto box = drawing_.bounds();
    if (box.empty()) {
        p.setPen(Qt::gray);
        p.drawText(rect().adjusted(20, 20, -20, -20), Qt::AlignCenter | Qt::TextWordWrap, why_);
        return;
    }
    drawing::Sheet sheet;
    sheet.width = box.width(), sheet.height = box.height();
    sheet.drawing.add(drawing_, {-box.x0, -box.y0});
    constexpr double kPaper = 5;  // unidades do desenho por milímetro
    const double pixels = std::min((width() - 16) / (box.width() / kPaper), (height() - 16) / (box.height() / kPaper));
    p.translate(shift_ + QPointF(width(), height()) / 2);
    p.scale(zoom_, zoom_);
    p.translate(-box.width() / kPaper * pixels / 2, -box.height() / kPaper * pixels / 2);
    paintSheet(p, sheet, pixels);
}
void StairView::wheelEvent(QWheelEvent* event) {
    const double before = zoom_;
    zoom_ = std::clamp(zoom_ * std::pow(1.0015, event->angleDelta().y()), 1.0, 12.0);
    // O ponto sob o mouse fica parado.
    const QPointF from = event->position() - QPointF(width(), height()) / 2 - shift_;
    shift_ = zoom_ > 1 ? shift_ - from * (zoom_ / before - 1) : QPointF();
    event->accept();
    update();
}
void StairView::mousePressEvent(QMouseEvent* event) { held_ = event->position(); }
void StairView::mouseMoveEvent(QMouseEvent* event) {
    if (zoom_ > 1) shift_ += event->position() - held_;
    held_ = event->position();
    update();
}
void StairView::mouseDoubleClickEvent(QMouseEvent*) {
    zoom_ = 1, shift_ = {};
    update();
}

StairDialog::StairDialog(Document* document, QWidget* parent) : QDialog(parent), document_(document) {
    setObjectName("stairDialog");
    setWindowTitle(tr("Escadas e elevadores"));
    QSize size(1340, 800);
    if (const auto* display = screen()) size = size.boundedTo(display->availableGeometry().size() - QSize(40, 60));
    resize(size);
    setWindowFlag(Qt::WindowMaximizeButtonHint);
    tabs_ = new QTabWidget;
    tabs_->setObjectName("stairTabs");
    tabs_->addTab(stairPage(), tr("Escadas"));
    tabs_->addTab(elevatorPage(), tr("Elevadores"));
    status_ = new QLabel;
    status_->setObjectName("stairStatus");
    status_->setWordWrap(true);
    auto* close = new QPushButton(tr("Fechar"));
    close->setAutoDefault(false);
    connect(close, &QPushButton::clicked, this, [this] { reject(); });
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(status_, 1);
    buttons->addWidget(close);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(tabs_, 1);
    layout->addLayout(buttons);
    connect(document_, &Document::changed, this, [this] { refresh(); });
    connect(document_, &Document::analysisChanged, this, [this] { refresh(); });
    // O motivo de uma recusa aparece aqui também, e não só na aba Mensagens.
    connect(document_, &Document::message, this, [this](const QString& text) { say(text); });
    loadStair({});
    loadElevator({});
    refresh();
    // Abre no que está selecionado no desenho.
    QSet<int> stairs, elevators;
    for (int id : document_->selectedStairs()) id > 0 ? stairs.insert(id) : elevators.insert(-id);
    if (stairs.isEmpty() && !document_->model().stairs().empty()) stairs.insert(document_->model().stairs().begin()->first);
    mark(table_, stairs);
    if (elevators.isEmpty() && !document_->model().elevators().empty())
        elevators.insert(document_->model().elevators().begin()->first);
    mark(shaftTable_, elevators);
    if (!document_->selectedStairs().isEmpty() && *document_->selectedStairs().begin() < 0) tabs_->setCurrentIndex(1);
}

void StairDialog::say(const QString& text) const {
    if (status_) status_->setText(text);
}

QWidget* StairDialog::stairPage() {
    const auto edit = [](const char* name, const QString& tip = {}) {
        auto* e = new QLineEdit;
        e->setObjectName(name);
        e->setMaximumWidth(80);
        e->setToolTip(tip);
        return e;
    };
    const auto combo = [](const char* name, const QStringList& items) {
        auto* c = new QComboBox;
        c->setObjectName(name);
        c->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        c->addItems(items);
        return c;
    };
    const auto button = [this](const QString& text, const char* name, const QString& tip, const std::function<void()>& run) {
        auto* b = new QPushButton(text);
        b->setObjectName(name);
        b->setToolTip(tip);
        b->setAutoDefault(false);
        connect(b, &QPushButton::clicked, this, run);
        return b;
    };

    auto* left = new QWidget;
    auto* all = new QVBoxLayout(left);
    auto* type = new QFormLayout;
    shape_ = combo("stairShape", {tr("Reta"), tr("Em L, com patamar"), tr("Em U, com patamar")});
    turn_ = combo("stairTurn", {tr("À esquerda de quem sobe"), tr("À direita de quem sobe")});
    type->addRow(tr("Tipo"), shape_);
    type->addRow(tr("Vira"), turn_);
    all->addLayout(type);

    auto* fitBox = new QGroupBox(tr("Encaixar num vão entre vigas"));
    auto* fitForm = new QFormLayout(fitBox);
    bay_ = combo("stairBay", {});
    side_ = combo("stairSide", {tr("Y menor"), tr("X maior"), tr("Y maior"), tr("X menor")});
    everywhere_ = new QCheckBox(tr("Repetir em todos os pisos deste vão"));
    everywhere_->setObjectName("stairEverywhere");
    beams_ = new QCheckBox(tr("Criar a viga do patamar, se faltar"));
    beams_->setObjectName("stairBeams");
    beams_->setChecked(true);
    beams_->setToolTip(tr("De pilar a pilar, na cota do patamar, com a seção da viga de chegada. O pilar é dividido ali."));
    fit_ = button(tr("Encaixar e criar"), "stairFit",
                  tr("Propõe degraus, larguras, patamar e a menor espessura que atende. Depois, tudo pode ser alterado."), [this] {
        const int at = bay_->currentIndex();
        if (at < 0 || at >= static_cast<int>(bays_.size())) return say(tr("Não há vão livre: a escada precisa de um vão sem laje, com vigas em volta."));
        model::Stair data;
        if (!readStair(data, false)) return;
        std::vector<stairs::Bay> chosen;
        const auto& base = bays_[static_cast<std::size_t>(at)];
        for (const auto& b : bays_) {
            const bool same = std::abs(b.rect.x0 - base.rect.x0) < 1e-4 && std::abs(b.rect.x1 - base.rect.x1) < 1e-4 &&
                              std::abs(b.rect.y0 - base.rect.y0) < 1e-4 && std::abs(b.rect.y1 - base.rect.y1) < 1e-4;
            if (&b == &base || (same && everywhere_->isChecked())) chosen.push_back(b);
        }
        const int count = document_->createStairs(data, chosen, side_->currentIndex(), beams_->isChecked());
        if (!count) return;
        mark(table_, document_->selectedStairs());
        showCurrent();
    });
    fitForm->addRow(tr("Vão"), bay_);
    fitForm->addRow(tr("Parte do lado"), side_);
    fitForm->addRow(everywhere_);
    fitForm->addRow(beams_);
    fitForm->addRow(fit_);
    all->addWidget(fitBox);

    auto* sizes = new QGroupBox(tr("Medidas (cm), entre os eixos das vigas"));
    auto* form = new QFormLayout(sizes);
    rise_ = edit("stairRise", tr("Da viga de partida à de chegada."));
    risers1_ = edit("stairRisers1", tr("Número de espelhos: um a mais que o de pisos."));
    risers2_ = edit("stairRisers2", tr("Na escada reta, 0 deixa um lance só, sem patamar."));
    tread_ = edit("stairTread", tr("NBR 9050: de 28 a 32 cm."));
    start_ = edit("stairStart", tr("Do eixo da viga de partida ao primeiro espelho."));
    end_ = edit("stairEnd", tr("Do último espelho ao eixo da viga de chegada."));
    width1_ = edit("stairWidth1"), width2_ = edit("stairWidth2");
    landing_ = edit("stairLanding", tr("No sentido do 1º lance. Na escada em L, ele tem a largura do 2º lance."));
    gap_ = edit("stairGap");
    carrier_ = combo("stairCarrier", {tr("1º lance"), tr("2º lance")});
    carrier_->setToolTip(tr("Lance que atravessa o patamar e chega à viga dele. O outro lance se apoia no patamar."));
    ground_ = new QCheckBox(tr("Partida apoiada no solo"));
    ground_->setObjectName("stairGround");
    form->addRow(tr("Desnível total"), rise_);
    form->addRow(tr("Espelhos do 1º lance"), risers1_);
    form->addRow(tr("Espelhos do 2º lance"), risers2_);
    form->addRow(tr("Piso do degrau"), tread_);
    form->addRow(tr("Largura do 1º lance"), width1_);
    form->addRow(tr("Largura do 2º lance"), width2_);
    form->addRow(tr("Comprimento do patamar"), landing_);
    form->addRow(tr("Folga entre os lances"), gap_);
    form->addRow(tr("Trecho plano na partida"), start_);
    form->addRow(tr("Trecho plano na chegada"), end_);
    form->addRow(tr("Vai até a viga do patamar"), carrier_);
    form->addRow(ground_);
    all->addWidget(sizes);

    auto* data = new QGroupBox(tr("Laje e cargas"));
    auto* loads = new QFormLayout(data);
    material_ = combo("stairMaterial", {});
    thickness_ = edit("stairThickness");
    finishes_ = edit("stairFinishes", tr("Revestimento e guarda-corpo, por área em planta. Os degraus já entram no peso próprio."));
    live_ = edit("stairLive", tr("NBR 6120: depende do uso (com ou sem acesso ao público). Confira o valor."));
    psi2_ = edit("stairPsi2", tr("Parcela da sobrecarga na combinação quase permanente (flecha)."));
    cover_ = edit("stairCover");
    phi_ = combo("stairPhi", {});
    phi_->addItem(tr("Automática"), 0.0);
    for (double d : {0.0063, 0.008, 0.010, 0.0125, 0.016}) phi_->addItem(QString::fromUtf8("φ") + plain(units::toMilli(d)) + " mm", d);
    loads->addRow(tr("Concreto"), material_);
    loads->addRow(tr("Espessura h (cm)"), thickness_);
    loads->addRow(tr("Revestimento (kN/m²)"), finishes_);
    loads->addRow(tr("Sobrecarga (kN/m²)"), live_);
    loads->addRow(tr("ψ2"), psi2_);
    loads->addRow(tr("Cobrimento (cm)"), cover_);
    loads->addRow(tr("Bitola principal"), phi_);
    all->addWidget(data);

    auto* position = new QGroupBox(tr("Posição"));
    auto* where = new QFormLayout(position);
    node_ = edit("stairNode", tr("Nó na cota de saída. Se ele se mover, a escada vai junto."));
    dx_ = edit("stairDx", tr("Do nó ao canto direito do 1º lance (para quem sobe), no eixo da viga de partida."));
    dy_ = edit("stairDy", dx_->toolTip());
    direction_ = combo("stairDirection", {"+X", "+Y", QString::fromUtf8("−X"), QString::fromUtf8("−Y")});
    where->addRow(tr("Nó de referência"), node_);
    where->addRow(tr("Afastamento em X (cm)"), dx_);
    where->addRow(tr("Afastamento em Y (cm)"), dy_);
    where->addRow(tr("O 1º lance sobe para"), direction_);
    all->addWidget(position);

    const auto none = [this] { say(tr("Marque na tabela as escadas que devem mudar.")); };
    all->addWidget(button(tr("Aplicar às marcadas"), "stairApply",
                          tr("Com várias marcadas, cada uma fica no seu nó."), [this, none] {
        const auto ids = markedStairs();
        if (ids.isEmpty()) return none();
        model::Stair data;
        if (!readStair(data, ids.size() == 1)) return;
        say({});
        document_->changeStairs(ids, [&](model::Stair& s) {
            const auto old = s;
            s = data;
            s.id = old.id, s.group = old.group;
            if (ids.size() > 1) s.node = old.node;
        });
    }));
    all->addWidget(button(tr("Usar a menor espessura"), "stairLeast", tr("De 10 a 30 cm, a menor que atende em cada marcada sem aço a mais por causa da flecha."),
                          [this, none] {
        const auto ids = markedStairs();
        if (ids.isEmpty()) return none();
        const auto& c = document_->analysisOptions().combinations;
        int missed = 0;
        document_->changeStairs(ids, [&](model::Stair& s) {
            const auto least = stairs::leastThickness(document_->model(), s, document_->analysisOptions().selfWeight,
                                                      c.enabled ? c.gammaG : 1.4, c.enabled ? c.gammaQ : 1.4);
            if (least) s.thickness = *least;
            else ++missed;
        });
        if (missed) say(tr("Em %1 escada(s) nem 30 cm bastam, ou falta uma viga de apoio.").arg(missed));
    }));
    all->addWidget(beam_ = button(tr("Criar a viga do patamar"), "stairBeam", beams_->toolTip(), [this] {
        if (stair_) document_->addLandingBeam(stair_);
    }));
    all->addWidget(button(tr("Criar outra com estes dados"), "stairCreate", tr("Usa o nó e o afastamento digitados em Posição."), [this] {
        model::Stair data;
        if (!readStair(data, true)) return;
        int id = 0;
        if (document_->putStair(data, &id)) mark(table_, {id});
    }));
    all->addWidget(button(tr("Excluir marcadas"), "stairDelete", {}, [this] {
        if (const auto ids = markedStairs(); !ids.isEmpty()) document_->removeStairs(ids);
    }));
    auto* hint = new QLabel(tr("Escada de laje maciça, armada no sentido do lance, com degraus retos. Não há degraus em leque nem "
                               "escada helicoidal. As cargas vão para as vigas quando a estrutura é calculada (F5)."));
    hint->setWordWrap(true);
    all->addWidget(hint);
    all->addStretch(1);

    table_ = table("stairTable", {tr("Escada"), tr("Tipo"), tr("Cotas (m)"), tr("Degrau (cm)"), tr("h (cm)"), tr("Armadura principal"),
                                  tr("Flecha / limite (mm)"), tr("Aço (kg)"), tr("Situação")});
    view_ = new StairView;
    report_ = new QTextEdit;
    report_->setObjectName("stairReport");
    report_->setReadOnly(true);
    auto* right = new QSplitter(Qt::Vertical);
    right->addWidget(table_), right->addWidget(view_), right->addWidget(report_);
    right->setSizes({150, 370, 220});
    auto* page = new QWidget;
    auto* row = new QHBoxLayout(page);
    row->addWidget(column(left));
    row->addWidget(right, 1);
    connect(shape_, &QComboBox::currentIndexChanged, this, [this] { enableFields(); });
    connect(table_, &QTableWidget::itemSelectionChanged, this, [this] {
        if (filling_) return;
        stair_ = currentOf(table_);
        if (const auto found = document_->model().stairs().find(stair_); found != document_->model().stairs().end())
            loadStair(found->second);
        showCurrent();
    });
    return page;
}

QWidget* StairDialog::elevatorPage() {
    auto* left = new QWidget;
    auto* all = new QVBoxLayout(left);
    auto* form = new QFormLayout;
    shaft_ = new QComboBox;
    shaft_->setObjectName("elevatorBay");
    shaft_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    form->addRow(tr("Vão e piso das cargas"), shaft_);
    bearing_ = new QComboBox;
    bearing_->setObjectName("elevatorBearing");
    bearing_->addItems({tr("Nas quatro vigas"), tr("Nas duas paralelas a X"), tr("Nas duas paralelas a Y")});
    form->addRow(tr("Cargas"), bearing_);
    const auto field = [&](QLineEdit*& edit, const char* name, const QString& label, const QString& tip) {
        edit = new QLineEdit;
        edit->setObjectName(name);
        edit->setMaximumWidth(80);
        edit->setToolTip(tip);
        form->addRow(label, edit);
    };
    field(machine_, "elevatorMachine", tr("Máquina e quadro (kN)"), tr("Permanente, sem impacto."));
    field(suspended_, "elevatorSuspended", tr("Cabina, contrapeso e cabos (kN)"), tr("Permanente, multiplicada pelo impacto."));
    field(capacity_, "elevatorCapacity", tr("Passageiros ou carga (kN)"), tr("Acidental, multiplicada pelo impacto. 8 pessoas de 75 kg ≈ 6 kN."));
    field(impact_, "elevatorImpact", tr("Coeficiente de impacto"),
          tr("Valor de partida: o de projeto vem do fabricante. Se as reações dele já incluem o impacto, use 1."));
    field(height_, "elevatorHeight", tr("Altura do poço para baixo (m)"), tr("0 = até a cota mais baixa da estrutura."));
    all->addLayout(form);
    const auto button = [&](const QString& text, const char* name, const std::function<void()>& run) {
        auto* b = new QPushButton(text);
        b->setObjectName(name);
        b->setAutoDefault(false);
        connect(b, &QPushButton::clicked, this, run);
        all->addWidget(b);
    };
    button(tr("Criar neste vão"), "elevatorCreate", [this] {
        const int at = shaft_->currentIndex();
        if (at < 0 || at >= static_cast<int>(shafts_.size())) return say(tr("Não há vão cercado por vigas nos quatro lados."));
        model::Elevator data;
        if (!readElevator(data)) return;
        data.corners = shafts_[static_cast<std::size_t>(at)];
        int id = 0;
        if (document_->putElevator(data, &id)) mark(shaftTable_, {id});
    });
    button(tr("Aplicar aos marcados"), "elevatorApply", [this] {
        const auto ids = markedElevators();
        if (ids.isEmpty()) return say(tr("Marque na tabela os elevadores que devem mudar."));
        model::Elevator data;
        if (!readElevator(data)) return;
        say({});
        document_->changeElevators(ids, [&](model::Elevator& e) {
            const auto old = e;
            e = data;
            e.id = old.id, e.group = old.group, e.corners = old.corners;
        });
    });
    button(tr("Excluir marcados"), "elevatorDelete", [this] {
        QSet<int> ids;
        for (int id : markedElevators()) ids.insert(-id);
        if (!ids.isEmpty()) document_->removeStairs(ids);
    });
    auto* hint = new QLabel(tr("O poço é um vão sem laje do piso escolhido para baixo, e as cargas do equipamento ficam no meio das vigas "
                               "desse piso. Os valores são os do fabricante. Paredes de concreto do poço (em U) não são "
                               "calculadas."));
    hint->setWordWrap(true);
    all->addWidget(hint);
    all->addStretch(1);
    shaftTable_ = table("elevatorTable", {tr("Elevador"), tr("Vão (m)"), tr("Cotas do poço (m)"), tr("Permanente (kN)"), tr("Acidental (kN)"),
                                          tr("Situação")});
    shaftReport_ = new QTextEdit;
    shaftReport_->setObjectName("elevatorReport");
    shaftReport_->setReadOnly(true);
    auto* right = new QSplitter(Qt::Vertical);
    right->addWidget(shaftTable_), right->addWidget(shaftReport_);
    auto* page = new QWidget;
    auto* row = new QHBoxLayout(page);
    row->addWidget(column(left));
    row->addWidget(right, 1);
    connect(shaftTable_, &QTableWidget::itemSelectionChanged, this, [this] {
        if (filling_) return;
        elevator_ = currentOf(shaftTable_);
        if (const auto found = document_->model().elevators().find(elevator_); found != document_->model().elevators().end())
            loadElevator(found->second);
        showCurrent();
    });
    return page;
}

void StairDialog::enableFields() {
    const auto shape = static_cast<model::StairShape>(shape_->currentIndex());
    const bool straight = shape == model::StairShape::Straight, corner = shape == model::StairShape::LShape;
    turn_->setEnabled(!straight);
    width2_->setEnabled(!straight);
    landing_->setEnabled(!corner);
    gap_->setEnabled(shape == model::StairShape::UShape);
    carrier_->setEnabled(corner);
    beams_->setEnabled(!straight);
    const auto found = document_->model().stairs().find(stair_);
    beam_->setEnabled(found != document_->model().stairs().end() && stairs::needsLandingBeam(document_->model(), found->second));
}

bool StairDialog::number(QLineEdit* edit, double factor, double& out) {
    const auto value = units::parseDecimal(edit->text().toStdString());
    if (!value) {
        say(tr("\"%1\" não é um número.").arg(edit->text()));
        edit->setFocus();
        return false;
    }
    out = *value * factor;
    return true;
}

bool StairDialog::readStair(model::Stair& s, bool place) {
    if (material_->currentIndex() < 0) return say(tr("Escolha o concreto.")), false;
    s.material = material_->currentData().toInt();
    s.shape = static_cast<model::StairShape>(shape_->currentIndex());
    s.left = turn_->currentIndex() == 0;
    s.carrier = carrier_->currentIndex() + 1;
    s.ground = ground_->isChecked();
    s.direction = direction_->currentIndex();
    s.phi = phi_->currentData().toDouble();
    double n1 = 0, n2 = 0;
    const std::tuple<QLineEdit*, double, double*> fields[] = {
        {rise_, 1e-2, &s.rise}, {risers1_, 1, &n1}, {risers2_, 1, &n2}, {tread_, 1e-2, &s.tread}, {width1_, 1e-2, &s.width1},
        {width2_, 1e-2, &s.width2}, {landing_, 1e-2, &s.landing}, {gap_, 1e-2, &s.gap}, {start_, 1e-2, &s.start}, {end_, 1e-2, &s.end},
        {thickness_, 1e-2, &s.thickness}, {finishes_, 1e3, &s.finishes}, {live_, 1e3, &s.live}, {psi2_, 1, &s.psi2},
        {cover_, 1e-2, &s.cover}, {dx_, 1e-2, &s.dx}, {dy_, 1e-2, &s.dy}};
    for (const auto& [edit, factor, target] : fields)
        if (!number(edit, factor, *target)) return false;
    if (n1 != std::floor(n1) || n2 != std::floor(n2)) return say(tr("O número de espelhos tem de ser inteiro.")), false;
    s.risers1 = static_cast<int>(std::clamp(n1, -1.0, 1000.0)), s.risers2 = static_cast<int>(std::clamp(n2, -1.0, 1000.0));
    if (!place) return true;
    QString text = node_->text().trimmed();
    if (text.startsWith('N', Qt::CaseInsensitive)) text.remove(0, 1);
    bool ok = false;
    s.node = text.toInt(&ok);
    if (!ok || !document_->model().nodes().count(s.node)) return say(tr("Informe um nó que existe no desenho, como N12.")), false;
    return true;
}

void StairDialog::loadStair(const model::Stair& s) {
    if (const int i = material_->findData(s.material); i >= 0) material_->setCurrentIndex(i);
    shape_->setCurrentIndex(static_cast<int>(s.shape));
    turn_->setCurrentIndex(s.left ? 0 : 1);
    carrier_->setCurrentIndex(s.carrier - 1);
    direction_->setCurrentIndex(s.direction);
    ground_->setChecked(s.ground);
    for (int i = 0; i < phi_->count(); ++i)
        if (std::abs(phi_->itemData(i).toDouble() - s.phi) < 1e-9) phi_->setCurrentIndex(i);
    const std::pair<QLineEdit*, double> lengths[] = {{rise_, s.rise}, {tread_, s.tread}, {width1_, s.width1}, {width2_, s.width2},
                                                     {landing_, s.landing}, {gap_, s.gap}, {start_, s.start}, {end_, s.end},
                                                     {thickness_, s.thickness}, {cover_, s.cover}, {dx_, s.dx}, {dy_, s.dy}};
    for (const auto& [edit, value] : lengths) edit->setText(centimetres(value));
    risers1_->setText(QString::number(s.risers1)), risers2_->setText(QString::number(s.risers2));
    finishes_->setText(plain(s.finishes / 1000)), live_->setText(plain(s.live / 1000)), psi2_->setText(plain(s.psi2));
    node_->setText(s.node ? QString("N%1").arg(s.node) : QString());
    enableFields();
}

bool StairDialog::readElevator(model::Elevator& e) {
    e.bearing = bearing_->currentIndex();
    return number(machine_, 1e3, e.machine) && number(suspended_, 1e3, e.suspended) && number(capacity_, 1e3, e.capacity) &&
           number(impact_, 1, e.impact) && number(height_, 1, e.height);
}

void StairDialog::loadElevator(const model::Elevator& e) {
    bearing_->setCurrentIndex(e.bearing);
    machine_->setText(plain(e.machine / 1000)), suspended_->setText(plain(e.suspended / 1000));
    capacity_->setText(plain(e.capacity / 1000)), impact_->setText(plain(e.impact)), height_->setText(plain(e.height));
}

QSet<int> StairDialog::markedStairs() const { return marked(table_); }
QSet<int> StairDialog::markedElevators() const { return marked(shaftTable_); }

void StairDialog::fillBays() {
    const auto& m = document_->model();
    const QString kept = bay_->currentText(), keptShaft = shaft_->currentText();
    bay_->clear(), shaft_->clear(), shafts_.clear();
    bays_ = stairs::bays(m);
    for (const auto& b : bays_)
        bay_->addItem(QString("X %1 · Y %2 · de %3 a %4 m").arg(span(b.rect.x0, b.rect.x1), span(b.rect.y0, b.rect.y1),
                                                                decimal(b.z0, 2), decimal(b.z1, 2)));
    bay_->setCurrentIndex(std::max(0, bay_->findText(kept)));
    bay_->setToolTip(bay_->currentText());
    // Sobre o poço pode haver laje: os vãos contam também com ela, do piso mais alto ao mais baixo.
    auto open = m;
    for (const auto& [id, slab] : m.slabs()) open.removeSlab(id);
    shafts_ = slabs::bays(open);
    std::stable_sort(shafts_.begin(), shafts_.end(), [&](const auto& a, const auto& b) { return m.point3d(a[0]).z > m.point3d(b[0]).z; });
    for (const auto& corners : shafts_) {
        const auto r = slabs::rectangle(m, corners);
        shaft_->addItem(QString("X %1 · Y %2 · cota %3 m").arg(span(r->x0, r->x1), span(r->y0, r->y1), decimal(r->z, 2)));
    }
    shaft_->setCurrentIndex(std::max(0, shaft_->findText(keptShaft)));
}

void StairDialog::refresh() {
    const auto stairsKept = markedStairs(), shaftsKept = markedElevators();
    filling_ = true;
    const QString concrete = material_->currentText();
    material_->clear();
    addConcretes(material_, document_->model());
    // O separador da lista tem texto vazio: sem escolha anterior, fica a da lista.
    if (!concrete.isEmpty())
        if (const int i = material_->findText(concrete); i >= 0) material_->setCurrentIndex(i);
    fillBays();
    const auto& m = document_->model();
    const auto put = [](QTableWidget* t, int id, const QStringList& cells, bool ok) {
        const int r = t->rowCount();
        t->insertRow(r);
        for (int c = 0; c < cells.size(); ++c) {
            auto* item = new QTableWidgetItem(cells[c]);
            item->setData(Qt::UserRole, id);
            if (c + 1 == cells.size()) {
                item->setToolTip(cells[c]);
                item->setForeground(ok ? QColor(40, 140, 70) : QColor(200, 30, 30));
            }
            t->setItem(r, c, item);
        }
    };
    table_->setRowCount(0);
    int failing = 0;
    for (const auto& d : document_->stairDesigns()) {
        failing += !d.ok();
        put(table_, d.id, stairCells(m, d), d.ok());
    }
    shaftTable_->setRowCount(0);
    for (const auto& c : document_->elevatorChecks())
        put(shaftTable_, c.id,
            {QString("EL%1").arg(c.id), decimal(c.rect.lx(), 2) + QString::fromUtf8(" × ") + decimal(c.rect.ly(), 2),
             span(c.bottom, c.rect.z), decimal(c.dead / 1000, 1), decimal(c.live / 1000, 1),
             c.ok() ? tr("certo") : QString::fromStdString(c.errors.front())}, c.ok());
    mark(table_, stairsKept), mark(shaftTable_, shaftsKept);
    filling_ = false;
    stair_ = currentOf(table_), elevator_ = currentOf(shaftTable_);
    if (const auto found = m.stairs().find(stair_); found != m.stairs().end()) loadStair(found->second);
    if (failing) say(tr("<b style='color:#c81e1e'>%1 de %2 escada(s) não atendem.</b>").arg(failing).arg(m.stairs().size()));
    else if (!m.stairs().empty()) say(tr("<b style='color:#288c46'>%1 escada(s), todas atendem.</b>").arg(m.stairs().size()));
    else say(tr("Ainda não há escadas."));
    showCurrent();
}

void StairDialog::showCurrent() {
    const auto& m = document_->model();
    enableFields();
    const auto& designs = document_->stairDesigns();
    const auto found = std::find_if(designs.begin(), designs.end(), [this](const auto& d) { return d.id == stair_; });
    if (found == designs.end()) {
        view_->clear(tr("Nenhuma escada escolhida."));
        report_->clear();
    } else {
        report_->setHtml(stairReportHtml(m, *found));
        if (!found->errors.empty()) view_->clear(QString::fromStdString(found->errors.front()));
        else view_->show(drawing::stairDrawing(*found, concrete::stairPieces(*found), document_->purchase().stock));
    }
    const auto& checks = document_->elevatorChecks();
    const auto shaft = std::find_if(checks.begin(), checks.end(), [this](const auto& c) { return c.id == elevator_; });
    shaftReport_->setHtml(shaft == checks.end() ? QString() : elevatorHtml(m, *shaft));
}
}
