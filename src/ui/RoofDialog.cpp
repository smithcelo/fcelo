#include "ui/RoofDialog.h"

#include "core/units/Number.h"
#include "ui/Document.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QProgressDialog>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace viga::ui {
namespace {
using Plan = building::TrussRoofPlan;
QString plain(double v) { return QString::fromStdString(units::formatDecimal(v)); }
QString fixed(double v, int places) { return QString::number(v, 'f', places).replace('.', ','); }
}

RoofPreview::RoofPreview(QWidget* parent) : QWidget(parent) {
    setObjectName("roofPreview");
    setMinimumSize(420, 380);
}

void RoofPreview::show(const Plan& plan, bool valid) {
    plan_ = plan, valid_ = valid;
    if (valid) sketch_ = building::trussRoofSketch(plan);
    update();
}

void RoofPreview::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), Qt::white);
    using Ink = building::TrussRoofSketch::Ink;
    const auto penOf = [&](Ink ink) {
        const QColor grey(150, 150, 150);
        switch (ink) {
        case Ink::Chord: return QPen(valid_ ? QColor(30, 60, 110) : grey, 2.4);
        case Ink::Web: return QPen(valid_ ? QColor(70, 110, 170) : grey, 1.4);
        case Ink::Purlin: return QPen(valid_ ? QColor(40, 130, 70) : grey, 1.3);
        case Ink::Knee: return QPen(valid_ ? QColor(200, 110, 20) : grey, 2.6);
        case Ink::Tie: return QPen(valid_ ? QColor(170, 60, 60) : grey, 1, Qt::DashLine);
        case Ink::Column: return QPen(QColor(150, 150, 150), 7, Qt::SolidLine, Qt::FlatCap);
        case Ink::Gable: return QPen(QColor(185, 185, 185), 5, Qt::SolidLine, Qt::FlatCap);
        case Ink::Girt: return QPen(valid_ ? QColor(40, 130, 70) : grey, 1.3);
        case Ink::Gate: return QPen(valid_ ? QColor(200, 110, 20) : grey, 2.2);
        }
        return QPen();
    };
    const auto draw = [&](const std::vector<building::TrussRoofSketch::Line>& lines, const QRectF& box, bool up) {
        if (lines.empty()) return 1.0;
        double x0 = 1e30, x1 = -1e30, y0 = 1e30, y1 = -1e30;
        for (const auto& l : lines) x0 = std::min({x0, l.x0, l.x1}), x1 = std::max({x1, l.x0, l.x1}), y0 = std::min({y0, l.y0, l.y1}), y1 = std::max({y1, l.y0, l.y1});
        const double scale = std::min(box.width() / std::max(x1 - x0, 0.1), box.height() / std::max(y1 - y0, 0.1));
        const auto at = [&](double x, double y) { return QPointF(box.center().x() + (x - (x0 + x1) / 2) * scale, box.center().y() + (up ? -1 : 1) * (y - (y0 + y1) / 2) * scale); };
        for (const auto ink : {Ink::Girt, Ink::Gable, Ink::Column, Ink::Gate, Ink::Tie, Ink::Purlin, Ink::Web, Ink::Chord, Ink::Knee}) {
            p.setPen(penOf(ink));
            for (const auto& l : lines)
                if (l.ink == ink) p.drawLine(at(l.x0, l.y0), at(l.x1, l.y1));
        }
        return scale;
    };
    const QFont font = p.font();
    const double row = QFontMetricsF(font).height(), half = height() * 0.42;
    draw(sketch_.truss, QRectF(20, 2.6 * row, width() - 40, half - 3.4 * row), true);
    draw(sketch_.plan, QRectF(20, half + 1.8 * row, width() - 40, height() - half - 3.4 * row), true);
    p.setPen(QColor(40, 40, 40));
    p.drawText(QPointF(8, row), (plan_.shape == Plan::Shape::Single ? tr("Tesoura: vão de %1 m, %2 m de altura no lado baixo e %3 m no alto").arg(fixed(plan_.span, 2), fixed(plan_.end, 2), fixed(plan_.end + plan_.slope * plan_.span, 2))
                                                                     : tr("Tesoura: vão de %1 m, %2 m de altura no apoio e %3 m no meio").arg(fixed(plan_.span, 2), fixed(plan_.end, 2), fixed(plan_.middle(), 2))));
    p.drawText(QPointF(8, half + row), tr("Telhado visto de cima: %1 tesouras a cada %2 m, terças a cada %3 m").arg(plan_.bays + 1).arg(fixed(plan_.bay, 2), fixed(plan_.panel(), 2)));
    // Legenda.
    double x = 8;
    const double y = height() - 0.5 * row;
    for (const auto& [ink, text] : {std::pair{Ink::Chord, tr("banzos")}, std::pair{Ink::Web, tr("diagonais")}, std::pair{Ink::Purlin, plan_.cladding ? tr("terças e longarinas") : tr("terças")}, std::pair{Ink::Knee, tr("mãos-francesas")}, std::pair{Ink::Tie, tr("X")}}) {
        p.setPen(penOf(ink));
        p.drawLine(QPointF(x, y - row / 3), QPointF(x + 18, y - row / 3));
        p.setPen(QColor(40, 40, 40));
        p.drawText(QPointF(x + 22, y), text);
        x += 30 + QFontMetricsF(font).horizontalAdvance(text);
    }
}

RoofDialog::RoofDialog(Document* document, QWidget* parent) : QDialog(parent), document_(document) {
    setObjectName("roofDialog");
    setWindowTitle(tr("Montar cobertura com tesouras"));
    const Plan usual;
    auto* layout = new QVBoxLayout(this);
    auto* text = new QLabel(tr("Dê as medidas gerais. O programa monta tesouras de chapa dobrada, terças e travamentos, põe as cargas e o vento, escolhe os perfis e cria "
                               "as ligações. Tudo fica editável depois, e Ctrl+Z desfaz de uma vez."));
    text->setWordWrap(true);
    layout->addWidget(text);
    auto* middle = new QHBoxLayout;
    layout->addLayout(middle, 1);
    auto* page = new QWidget;
    auto* form = form_ = new QFormLayout(page);
    auto* scroll = new QScrollArea;
    scroll->setWidget(page);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    middle->addWidget(scroll);
    preview_ = new RoofPreview;
    middle->addWidget(preview_, 1);

    const auto heading = [&](const QString& title) {
        auto* label = new QLabel("<b>" + title + "</b>");
        form->addRow(label);
    };
    const auto field = [&](const char* name, const QString& label, double value, const QString& tip = {}) {
        auto* edit = new QLineEdit(plain(value));
        edit->setObjectName(name);
        edit->setMaximumWidth(110);
        edit->setToolTip(tip);
        form->addRow(label, edit);
        connect(edit, &QLineEdit::textEdited, this, [this] { refresh(); });
        return edit;
    };
    const auto choice = [&](const char* name, const QString& label, const QStringList& items, const QString& tip = {}) {
        auto* box = new QComboBox;
        box->setObjectName(name);
        box->addItems(items);
        box->setToolTip(tip);
        form->addRow(label, box);
        connect(box, &QComboBox::currentIndexChanged, this, [this] { refresh(); });
        return box;
    };
    const auto count = [&](const char* name, const QString& label, int low, int high, int step, int value, const QString& tip = {}) {
        auto* spin = new QSpinBox;
        spin->setObjectName(name);
        spin->setRange(low, high), spin->setSingleStep(step), spin->setValue(value);
        spin->setToolTip(tip);
        spin->setMaximumWidth(110);
        form->addRow(label, spin);
        return spin;
    };
    heading(tr("Tesoura"));
    shape_ = choice("roofShape", tr("Forma"), {tr("Duas águas, banzo de baixo reto"), tr("Duas águas, banzos paralelos"), tr("Plana"), tr("Uma água, banzo de baixo reto")});
    span_ = field("roofSpan", tr("Vão (m)"), usual.span, tr("De apoio a apoio, na direção X."));
    slope_ = field("roofSlope", tr("Inclinação do telhado (%)"), usual.slope * 100, tr("O usual com telha trapezoidal é 10%."));
    end_ = field("roofEnd", tr("Altura no apoio (m)"), usual.end, tr("Entre os eixos dos dois banzos, na ponta; numa água só, no lado baixo, que fica em −X. Tesoura mais alta usa perfis mais leves."));
    panels_ = count("roofPanels", tr("Divisões do vão"), 4, 40, 2, building::usualPanels(usual.span), tr("Uma terça em cada nó de cima. Entre 1,2 e 1,8 m costuma servir para a telha."));
    web_ = choice("roofWeb", tr("Diagonais"), {tr("Descem para o meio (Pratt)"), tr("Sobem para o meio (Howe)")}, tr("Na Pratt, as diagonais ficam tracionadas com o peso do telhado."));
    heading(tr("Telhado"));
    bay_ = field("roofBay", tr("Distância entre tesouras (m)"), usual.bay);
    bays_ = count("roofBays", tr("Vãos entre tesouras"), 1, 40, 1, usual.bays, tr("O número de tesouras é um a mais."));
    eave_ = field("roofEave", tr("Beiral além dos pilares (m)"), usual.eave, tr("Em planta, dos dois lados do vão. O banzo de cima segue até a ponta, com uma escora por baixo. Zero: sem beiral."));
    verge_ = field("roofVerge", tr("Beiral além dos oitões (m)"), usual.verge, tr("Em planta, nas duas pontas. As terças seguem em balanço além da última tesoura. Zero: sem beiral."));
    knees_ = new QCheckBox(tr("mãos-francesas"));
    knees_->setObjectName("roofKnees");
    knees_->setChecked(true);
    knees_->setToolTip(tr("Seguram o banzo de baixo de lado quando o vento para cima o comprime."));
    form->addRow(QString(), knees_);
    connect(knees_, &QCheckBox::toggled, this, [this] { refresh(); });
    heading(tr("Apoio"));
    under_ = choice("roofUnder", tr("A tesoura apoia em"), {tr("Só os apoios"), tr("Pilares de concreto engastados"), tr("Pilares de aço, com a tesoura presa neles")});
    level_ = field("roofLevel", tr("Altura do chão ao apoio (m)"), usual.level, tr("Conta na pressão do vento, mesmo sem os pilares."));
    columnB_ = field("roofColumnB", tr("Pilar: largura, em Y (cm)"), usual.columnB * 100);
    columnH_ = field("roofColumnH", tr("Pilar: altura da seção, em X (cm)"), usual.columnH * 100);
    feet_ = choice("roofFeet", tr("Pé dos pilares de aço"), {tr("Rotulado"), tr("Engastado no pedestal")}, tr("Rotulado: sapatas menores e pilares mais pesados, porque o vento desloca mais o topo. Engastado: o contrário."));
    stays_ = new QCheckBox(tr("escora no meio dos pilares dos lados"));
    stays_->setObjectName("roofStays");
    stays_->setToolTip(tr("Perfil deitado de pilar a pilar, a meia altura, preso onde os contraventos da parede se cruzam. Serve ao pilar que flamba para o lado fraco. Onde quem manda é o vento, só soma peso: compare com e sem."));
    form->addRow(QString(), stays_);
    connect(stays_, &QCheckBox::toggled, this, [this] { refresh(); });
    gables_ = count("roofGables", tr("Pilares de oitão em cada ponta"), 0, 12, 1, building::usualGablePosts(usual.span), tr("Os de concreto têm a mesma seção, girada para o vento do oitão; os de aço têm perfil próprio. Levam a parede da ponta e apoiam a última tesoura."));
    gate_ = choice("roofGate", tr("Portão no oitão"), {tr("Nenhum"), tr("Na ponta −Y"), tr("Na ponta +Y"), tr("Nas duas pontas")}, tr("No meio da parede da ponta, entre dois pilares que ficam sob os nós da tesoura."));
    gateWidth_ = field("roofGateWidth", tr("Portão: largura livre (m)"), usual.gateWidth, tr("Os pilares vão para os nós mais próximos que deixam pelo menos esta largura."));
    gateHeight_ = field("roofGateHeight", tr("Portão: altura (m)"), usual.gateHeight);
    cladding_ = new QCheckBox(tr("fechar as paredes com telha em longarinas"));
    cladding_->setObjectName("roofCladding");
    cladding_->setChecked(true);
    cladding_->setToolTip(tr("Perfis deitados por fora dos pilares, nas quatro paredes, com o suporte chumbado no concreto ou soldado no aço."));
    form->addRow(QString(), cladding_);
    connect(cladding_, &QCheckBox::toggled, this, [this] { refresh(); });
    girtGap_ = field("roofGirtGap", tr("Distância entre longarinas, até (m)"), usual.girtGap, tr("É o vão da telha da parede: veja o catálogo dela."));
    wall_ = field("roofWall", tr("Peso da telha da parede (kN/m²)"), usual.wall / 1000, tr("Telha simples: 0,05; com isolamento, 0,10 a 0,15."));
    footings_ = new QCheckBox(tr("criar as sapatas dos pilares"));
    footings_->setObjectName("roofFootings");
    footings_->setChecked(true);
    form->addRow(QString(), footings_);
    connect(footings_, &QCheckBox::toggled, this, [this] { refresh(); });
    const auto& known = document_->model().footings();  // o solo que o projeto já usa
    soil_ = field("roofSoil", tr("Tensão admissível do solo (kPa)"), (known.empty() ? RoofRequest{}.soil : known.begin()->second.soil) / 1000, tr("Do relatório de sondagem."));
    depth_ = field("roofDepth", tr("Profundidade da base (m)"), known.empty() ? RoofRequest{}.depth : known.begin()->second.depth, tr("Do nível do chão à base da sapata. Base mais funda ajuda contra o vento, que puxa a cobertura para cima."));
    x_ = field("roofX", tr("Canto da cobertura, X (m)"), 0), y_ = field("roofY", tr("Canto da cobertura, Y (m)"), 0);
    heading(tr("Cargas"));
    dead_ = field("roofDead", tr("Telha, forro e instalações (kN/m²)"), usual.dead / 1000, tr("Sem o peso do aço, que o programa soma. Telha simples: 0,05 a 0,10; com forro e luminárias, 0,15 ou mais."));
    live_ = field("roofLive", tr("Sobrecarga (kN/m²)"), usual.live / 1000, tr("A NBR 8800 pede pelo menos 0,25 em cobertura comum."));
    wind_ = new QCheckBox(tr("vento da NBR 6123, em todos os sentidos"));
    wind_->setObjectName("roofWind");
    wind_->setChecked(true);
    form->addRow(tr("Vento"), wind_);
    connect(wind_, &QCheckBox::toggled, this, [this] { refresh(); });
    const auto& w = document_->windSettings();
    v0_ = field("roofV0", tr("Velocidade básica V0 (m/s)"), w.v0, tr("Do mapa da norma, para a sua cidade."));
    category_ = choice("roofCategory", tr("Terreno"), {tr("I: mar calmo, lagos"), tr("II: campo aberto"), tr("III: casas baixas e esparsas"), tr("IV: cidade pequena, subúrbio, indústria"), tr("V: centro de cidade grande")});
    category_->setCurrentIndex(std::clamp(w.category, 1, 5) - 1);
    openings_ = choice("roofOpenings", tr("Aberturas nas paredes"), {tr("Nas quatro faces, parecidas"), tr("Só nas faces −X e +X"), tr("Só nas faces −Y e +Y"), tr("Portão grande no lado −X"), tr("Portão grande no oitão −Y"), tr("Portão grande no oitão +Y"), tr("Nenhuma: fechado")},
                       tr("Definem a pressão por dentro. Para outros casos, ajuste depois em Analisar > Vento."));
    heading(tr("Ligações"));
    joints_ = new QCheckBox(tr("criar todas as ligações"));
    joints_->setObjectName("roofJoints");
    joints_->setChecked(true);
    form->addRow(QString(), joints_);

    status_ = new QLabel;
    status_->setObjectName("roofStatus");
    status_->setWordWrap(true);
    status_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(status_);
    auto* buttons = new QHBoxLayout;
    make_ = new QPushButton(tr("Montar"));
    make_->setObjectName("roofMake");
    auto* close = new QPushButton(tr("Fechar"));
    close->setObjectName("roofClose");
    make_->setDefault(true), close->setAutoDefault(false);
    buttons->addStretch(1), buttons->addWidget(make_), buttons->addWidget(close);
    layout->addLayout(buttons);
    connect(make_, &QPushButton::clicked, this, [this] { build(); });
    connect(close, &QPushButton::clicked, this, &QDialog::reject);
    connect(bays_, &QSpinBox::valueChanged, this, [this] { refresh(); });
    connect(panels_, &QSpinBox::valueChanged, this, [this] { ownPanels_ = true, refresh(); });
    connect(gables_, &QSpinBox::valueChanged, this, [this] { ownGables_ = true, refresh(); });
    connect(span_, &QLineEdit::textEdited, this, [this] {
        const auto span = units::parseDecimal(span_->text().trimmed().toStdString());
        if (!span || !(*span > 0) || *span > 60) return;
        const QSignalBlocker quiet(panels_), silent(gables_);
        if (!ownPanels_) panels_->setValue(building::usualPanels(*span));
        if (!ownGables_) gables_->setValue(building::usualGablePosts(*span));
        refresh();
    });
    page->adjustSize();
    scroll->setMinimumWidth(page->sizeHint().width() + 24);
    resize(1000, 720);
    refresh();
}

std::optional<RoofRequest> RoofDialog::read(QString* problem) const {
    RoofRequest out;
    auto& p = out.plan;
    QString wrong;
    const auto number = [&](const QLineEdit* edit, double& target, double unit, bool zero = false) {
        const auto value = units::parseDecimal(edit->text().trimmed().toStdString());
        if (!value || !std::isfinite(*value) || (!zero && !(*value > 0))) {
            if (wrong.isEmpty())
                if (const auto* label = qobject_cast<QLabel*>(form_->labelForField(const_cast<QLineEdit*>(edit)))) wrong = tr("Valor inválido em \"%1\".").arg(label->text());
            return;
        }
        target = *value * unit;
    };
    p.shape = static_cast<Plan::Shape>(shape_->currentIndex()), p.web = static_cast<Plan::Web>(web_->currentIndex()), p.under = static_cast<Plan::Under>(under_->currentIndex());
    number(span_, p.span, 1), number(bay_, p.bay, 1), number(end_, p.end, 1), number(level_, p.level, 1);
    if (p.shape != Plan::Shape::Flat) number(slope_, p.slope, 0.01);
    if (p.under == Plan::Under::Concrete) number(columnB_, p.columnB, 0.01), number(columnH_, p.columnH, 0.01);
    number(dead_, p.dead, 1000, true), number(live_, p.live, 1000, true), number(x_, p.x, 1, true), number(y_, p.y, 1, true), number(eave_, p.eave, 1, true), number(verge_, p.verge, 1, true);
    out.footings = p.stands() && footings_->isChecked();
    if (out.footings) number(soil_, out.soil, 1000), number(depth_, out.depth, 1);
    p.feet = static_cast<Plan::Feet>(feet_->currentIndex()), p.stays = p.under == Plan::Under::Steel && stays_->isChecked();
    p.gablePosts = p.stands() ? gables_->value() : 0;
    p.gates = p.stands() ? static_cast<Plan::Gates>(gate_->currentIndex()) : Plan::Gates::None;
    if (p.gates != Plan::Gates::None) number(gateWidth_, p.gateWidth, 1), number(gateHeight_, p.gateHeight, 1);
    p.cladding = p.stands() && cladding_->isChecked();
    if (p.cladding) number(girtGap_, p.girtGap, 1), number(wall_, p.wall, 1000, true);
    p.bays = bays_->value(), p.panels = panels_->value(), p.knees = knees_->isChecked();
    out.wind = wind_->isChecked(), out.joints = joints_->isChecked();
    out.windSettings = document_->windSettings();
    if (out.wind) {
        number(v0_, out.windSettings.v0, 1);
        out.windSettings.category = category_->currentIndex() + 1;
        using Openings = actions::ShedSettings::Openings;
        constexpr Openings kinds[] = {Openings::AllFaces, Openings::TwoFacesX, Openings::TwoFacesY, Openings::Dominant, Openings::Dominant, Openings::Dominant, Openings::Sealed};
        const int at = openings_->currentIndex();
        out.windSettings.shed.openings = kinds[at], out.windSettings.shed.face = at == 4 ? 2 : at == 5 ? 3 : 0;
        out.windSettings.directions = {true, true, true, true};
    }
    if (wrong.isEmpty())
        if (const auto list = building::trussRoofProblems(p); !list.empty()) wrong = QString::fromStdString(list.front());
    if (problem) *problem = wrong;
    return wrong.isEmpty() ? std::optional(out) : std::nullopt;
}

void RoofDialog::refresh() {
    if (!make_) return;  // a janela ainda está sendo montada
    const bool flat = shape_->currentIndex() == static_cast<int>(Plan::Shape::Flat), concrete = under_->currentIndex() == static_cast<int>(Plan::Under::Concrete), metallic = under_->currentIndex() == static_cast<int>(Plan::Under::Steel), stands = concrete || metallic;
    form_->setRowVisible(feet_, metallic), form_->setRowVisible(stays_, metallic);
    form_->setRowVisible(slope_, !flat);
    form_->setRowVisible(columnB_, concrete), form_->setRowVisible(columnH_, concrete), form_->setRowVisible(footings_, stands), form_->setRowVisible(gables_, stands);
    form_->setRowVisible(gate_, stands), form_->setRowVisible(cladding_, stands);
    for (QWidget* row : {gateWidth_, gateHeight_}) form_->setRowVisible(row, stands && gate_->currentIndex() > 0);
    for (QWidget* row : {girtGap_, wall_}) form_->setRowVisible(row, stands && cladding_->isChecked());
    for (QWidget* row : {soil_, depth_}) form_->setRowVisible(row, stands && footings_->isChecked());
    for (QWidget* row : std::initializer_list<QWidget*>{v0_, category_, openings_}) form_->setRowVisible(row, wind_->isChecked());
    QString problem;
    const auto request = read(&problem);
    make_->setEnabled(request.has_value());
    if (request) preview_->show(request->plan, true);
    else preview_->show(Plan{}, false);
    status_->setStyleSheet(problem.isEmpty() ? QString() : QString("color: #b00020;"));
    status_->setText(problem);
}

void RoofDialog::build() {
    QString problem;
    const auto request = read(&problem);
    if (!request) return refresh();
    QProgressDialog progress(tr("Montando a cobertura..."), tr("Parar"), 0, 0, this);
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(0);
    progress.setMinimumWidth(360);
    progress.show();
    QApplication::processEvents();
    std::string last;
    outcome_ = makeRoof(document_->project(), *request, [&](const std::string& step) {
        if (step != last) progress.setLabelText(QString::fromStdString(last = step) + "...");
        QApplication::processEvents();
        return !progress.wasCanceled();
    });
    progress.reset();
    const auto said = [&](const QString& text, bool good) {
        status_->setStyleSheet(good ? "color: #1b7a2f;" : "color: #b00020;");
        status_->setText(text);
    };
    if (!outcome_->error.empty()) return said(QString::fromStdString(outcome_->error), false);
    if (!document_->adoptRoof(outcome_->project)) return said(tr("Não foi possível pôr a cobertura no projeto: veja as Mensagens."), false);
    const auto& o = *outcome_;
    const double area = request->plan.covered();
    QStringList lines{tr("Pronta: %1 barras de aço verificadas e %2 ligações, com %3 kg de aço (%4 kg/m² de telhado).").arg(o.steelBars).arg(o.joints).arg(fixed(o.steelMass + o.jointMass, 0), fixed((o.steelMass + o.jointMass) / area, 1))};
    QStringList names;
    for (const auto& [part, name] : o.sections) names << QString::fromStdString(part) + ": " + QString::fromStdString(name);
    lines << names.join(". ") + ".";
    if (o.footings) lines << tr("%1 sapatas: %2.").arg(o.footings).arg(QString::fromStdString(o.footingSize));
    for (const auto& note : o.notes) lines << QString::fromStdString(note);
    if (!o.failing) lines << tr("Tudo o que foi verificado passa, com uso de até %1%.").arg(fixed(100 * o.worst, 0));
    said(lines.join("\n"), !o.failing);
    emit created();
}
}
