#include "ui/ColumnDialog.h"

#include "core/concrete/Formulas.h"
#include "core/solver/Spatial.h"
#include "core/units/Number.h"
#include "core/drawing/Nodes.h"
#include "ui/ColumnViews.h"
#include "ui/NodeDialog.h"
#include "ui/Scroll.h"

#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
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
QString phi(double diameter) {
    const double mm = units::toMilli(diameter);
    return QString::fromUtf8("φ") + decimal(mm, std::abs(mm - std::round(mm)) < 1e-6 ? 0 : 1);
}
QString share(double ratio) {
    return ratio >= concrete::kBeyond ? QString("> 999%") : decimal(100 * ratio, 0) + "%";
}
QString kilo(double value, int places = 1) { return decimal(value / 1000, places); }

QTableWidget* plainTable(const char* name, const QStringList& head) {
    auto* out = new QTableWidget(0, head.size());
    out->setObjectName(name);
    out->setHorizontalHeaderLabels(head);
    out->verticalHeader()->hide();
    out->setSelectionBehavior(QAbstractItemView::SelectRows);
    out->setSelectionMode(QAbstractItemView::SingleSelection);
    out->setEditTriggers(QAbstractItemView::NoEditTriggers);
    out->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    out->horizontalHeader()->setStretchLastSection(true);
    return out;
}

void addRow(QTableWidget* table, const QStringList& cells, const QString& tip = {}, bool muted = false) {
    const int r = table->rowCount();
    table->insertRow(r);
    for (int c = 0; c < table->columnCount(); ++c) {
        auto* item = new QTableWidgetItem(c < cells.size() ? cells[c] : QString());
        item->setToolTip(tip);
        if (muted) item->setForeground(QColor(150, 150, 150));
        table->setItem(r, c, item);
    }
}
}

ColumnDialog::ColumnDialog(Document* document, std::vector<int> elements, QWidget* parent)
    : QDialog(parent), document_(document) {
    const auto& model = document->model();
    concrete::checkColumn(model, elements);
    draft_.elements = elements;
    draft_.column = true;
    // Reabre o detalhamento gravado destas barras, se houver.
    for (const auto& [id, detail] : model.details()) {
        if (!detail.column) continue;
        auto sorted = detail.elements;
        concrete::checkColumn(model, sorted);
        if (sorted == elements) {
            draft_ = detail;
            draft_.elements = elements;
            stored_ = true;
        }
    }
    if (!stored_) {
        const auto& material = model.materials().at(model.elements().at(elements.front()).material);
        const double fck = material.strengthCompression;
        if (fck >= 20e6 && fck <= 50e6) draft_.params.fck = fck;
    }

    QStringList names;
    for (int id : elements) names << QString::fromStdString(model.elementName(id));
    setWindowTitle(tr("Detalhamento — pilar %1").arg(names.join(", ")));
    QSize size(1240, 760);
    if (const auto* display = screen()) size = size.boundedTo(display->availableGeometry().size() - QSize(40, 60));
    resize(size);
    setWindowFlag(Qt::WindowMaximizeButtonHint);

    const auto& p = draft_.params;
    auto* form = new QFormLayout;
    const auto field = [&](QLineEdit*& edit, const char* name, const QString& label, double value) {
        edit = new QLineEdit(plain(value));
        edit->setObjectName(name);
        edit->setMaximumWidth(80);
        form->addRow(label, edit);
        connect(edit, &QLineEdit::editingFinished, this, [this] { readParams(); });
    };
    field(fck_, "columnFck", tr("fck do concreto (MPa)"), units::toMega(p.fck));
    field(fyk_, "columnFyk", tr("fyk das barras (MPa)"), units::toMega(p.fyk));
    field(cover_, "columnCover", tr("Cobrimento (cm)"), p.cover * 100);
    field(gammaF_, "columnGammaF", tr("γf (cargas)"), p.gammaF);
    if (document_->analysisOptions().combinations.enabled) {
        gammaF_->setEnabled(false);
        gammaF_->setToolTip(tr("Não vale aqui: os coeficientes são os de Analisar > Ações e combinações."));
    }
    field(gammaC_, "columnGammaC", tr("γc (concreto)"), p.gammaC);
    field(gammaS_, "columnGammaS", tr("γs (aço)"), p.gammaS);
    field(aggregate_, "columnAggregate", tr("Agregado máximo (mm)"), units::toMilli(p.aggregate));

    const auto combo = [&](QComboBox*& box, const char* name, const QString& label) {
        box = new QComboBox;
        box->setObjectName(name);
        box->addItem(tr("Automático"), 0.0);
        form->addRow(label, box);
    };
    combo(phi_, "columnPhi", tr("Bitola das barras"));
    for (double d : concrete::barDiameters())
        if (d >= 0.010 - 1e-9) phi_->addItem(phi(d) + " mm", d);
    combo(stirrup_, "columnPhiStirrup", tr("Bitola do estribo"));
    for (double d : concrete::stirrupDiameters()) stirrup_->addItem(phi(d) + " mm", d);
    // As opções seguem a seção: em anel no circular, por aba no L, e mais barras na parede.
    const auto& section = model.sections().at(model.elements().at(draft_.elements.front()).section);
    const bool round = section.shape == "circle", angle = section.shape == "l";
    combo(barsB_, "columnBarsB", round ? tr("Número de barras") : angle ? tr("Barras na aba b") : tr("Barras na face b"));
    combo(barsH_, "columnBarsH", angle ? tr("Barras na aba h") : tr("Barras na face h"));
    double wide = 0, tall = 0;
    if (section.shape == "rectangle") wide = section.dimensions.at(0), tall = section.dimensions.at(1);
    const auto fill = [](QComboBox* box, int from, int to) {
        for (int n = from; n <= to; ++n) box->addItem(QString::number(n), static_cast<double>(n));
    };
    fill(barsB_, round ? 6 : angle ? 3 : 2, round ? 24 : wide > 5 * tall ? 40 : 12);
    fill(barsH_, angle ? 3 : 2, tall > 5 * wide ? 40 : 12);
    if (round) form->setRowVisible(barsH_, false);
    // Onde a seção muda ao longo do pilar: centralizada ou com uma face no mesmo prumo.
    bool stepped = false;
    for (int id : draft_.elements) {
        const auto& other = model.sections().at(model.elements().at(id).section);
        stepped = stepped || other.dimensions != section.dimensions;
        if (other.shape == "l") stepped = false;
    }
    const auto axes = solver::localAxes(model, draft_.elements.front());
    for (int k = 0; k < 2; ++k) {
        const auto way = k ? axes.y : axes.z;
        const auto side = [&](int sign) {
            const double x = way.x * sign, y = way.y * sign;
            if (model.spatial() && std::abs(x) > 0.99) return x > 0 ? tr("Face +X alinhada") : tr("Face −X alinhada");
            if (model.spatial() && std::abs(y) > 0.99) return y > 0 ? tr("Face +Y alinhada") : tr("Face −Y alinhada");
            return k ? (sign > 0 ? tr("Face de cima alinhada") : tr("Face de baixo alinhada"))
                     : (sign > 0 ? tr("Face direita alinhada") : tr("Face esquerda alinhada"));
        };
        auto* box = align_[k] = new QComboBox;
        box->setObjectName(k ? "columnAlignH" : "columnAlignB");
        box->addItem(tr("Centralizada"), 0);
        for (int sign : {-1, 1}) box->addItem(side(sign), sign);
        box->setCurrentIndex(std::max(0, box->findData(k ? draft_.alignH : draft_.alignB)));
        box->setToolTip(tr("Como a seção de cima fica sobre a de baixo onde ela muda. Com uma face alinhada, os eixos se afastam e "
                           "o cálculo passa a ter o momento desse desvio. Direita, esquerda, cima e baixo: como no corte ao lado."));
        box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        box->setMinimumContentsLength(12);
        form->addRow(k ? tr("Mudança de h") : tr("Mudança de b"), box);
        form->setRowVisible(box, stepped);
        connect(box, &QComboBox::currentIndexChanged, this, [this, box, k] {
            (k ? draft_.alignH : draft_.alignB) = box->currentData().toInt();
            recompute();
        });
    }
    // Um número gravado para outra seção não serve mais: volta a ser automático.
    if (barsB_->findData(static_cast<double>(draft_.barsB)) < 0) draft_.barsB = 0;
    if (round || barsH_->findData(static_cast<double>(draft_.barsH)) < 0) draft_.barsH = 0;
    const auto select = [](QComboBox* box, double value) {
        for (int i = 0; i < box->count(); ++i)
            if (std::abs(box->itemData(i).toDouble() - value) < 1e-9) box->setCurrentIndex(i);
    };
    select(phi_, p.phiBottom);
    select(stirrup_, p.phiStirrup);
    select(barsB_, draft_.barsB);
    select(barsH_, draft_.barsH);
    for (auto* box : {phi_, stirrup_, barsB_, barsH_})
        connect(box, &QComboBox::currentIndexChanged, this, [this] {
            draft_.params.phiBottom = phi_->currentData().toDouble();
            draft_.params.phiStirrup = stirrup_->currentData().toDouble();
            draft_.barsB = static_cast<int>(barsB_->currentData().toDouble());
            draft_.barsH = static_cast<int>(barsH_->currentData().toDouble());
            recompute();
        });

    auto* left = new QWidget;
    auto* leftLayout = new QVBoxLayout(left);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->addLayout(form);
    leftLayout->addWidget(new QLabel(tr("Opções de bitola (clique para escolher):")));
    options_ = plainTable("columnOptions", {tr("Bitola"), tr("Aço (kg)"), tr("Aprov.")});
    leftLayout->addWidget(options_, 1);
    options_->setMinimumHeight(180);
    auto* side = scrollable(left, false);
    side->setFixedWidth(330);
    connect(options_, &QTableWidget::cellClicked, this, [this](int row, int) {
        const double value = row == 0 ? 0 : design_.options.at(static_cast<std::size_t>(row - 1)).diameter;
        for (int i = 0; i < phi_->count(); ++i)
            if (std::abs(phi_->itemData(i).toDouble() - value) < 1e-9) phi_->setCurrentIndex(i);
    });

    lances_ = plainTable("columnLances", {tr("Lance"), tr("Cotas (m)"), tr("Armadura"), tr("λ h / b"),
                                          tr("Nd (kN)"), tr("Aprov.")});
    connect(lances_, &QTableWidget::cellClicked, this, [this](int row, int) {
        // De cima para baixo na tabela, como o pilar.
        showLance(static_cast<int>(design_.lances.size()) - 1 - row);
    });
    section_ = new ColumnSectionDrawing;
    interaction_ = new InteractionDrawing;
    report_ = new QTextEdit;
    report_->setObjectName("columnReport");
    report_->setReadOnly(true);

    auto* drawings = new QSplitter(Qt::Horizontal);
    drawings->addWidget(scrollable(section_, true, {250, 220}));
    drawings->addWidget(scrollable(interaction_, true, {250, 220}));
    drawings->setStretchFactor(0, 1);
    drawings->setStretchFactor(1, 1);
    auto* right = new QSplitter(Qt::Vertical);
    right->addWidget(lances_);
    right->addWidget(drawings);
    right->addWidget(report_);
    right->setStretchFactor(0, 1);
    right->setStretchFactor(1, 4);
    right->setStretchFactor(2, 2);
    right->setSizes({130, 390, 180});

    auto* top = new QHBoxLayout;
    top->addWidget(side);
    top->addWidget(right, 1);

    status_ = new QLabel;
    status_->setObjectName("columnStatus");
    status_->setWordWrap(true);
    auto* saveButton = new QPushButton(tr("Salvar detalhamento"));
    saveButton->setObjectName("columnSave");
    remove_ = new QPushButton(tr("Remover detalhamento"));
    remove_->setObjectName("columnRemove");
    auto* close = new QPushButton(tr("Fechar"));
    passages_ = new QPushButton(tr("Passagens..."));
    passages_->setObjectName("columnPassages");
    passages_->setToolTip(tr("O que cada barra faz onde a seção ou a armadura muda: segue, desvia, para com gancho ou entra como arranque."));
    connect(passages_, &QPushButton::clicked, this, [this] {
        QStringList names;
        for (const auto& t : design_.transitions)
            names << tr("Cota %1 m: %2 → %3").arg(decimal(t.z, 2), QString::fromStdString(concrete::sizeText(design_.lances.at(t.lower))),
                                                  QString::fromStdString(concrete::sizeText(design_.lances.at(t.lower + 1))));
        if (names.isEmpty()) return;
        auto* dialog = new NodeDialog(tr("Passagens do pilar"), names, [design = design_](int index) {
            return drawing::transitionDrawing(design, design.transitions.at(static_cast<std::size_t>(index)));
        }, this);
        dialog->open();
    });
    for (auto* button : {passages_, saveButton, remove_, close}) button->setAutoDefault(false);
    connect(saveButton, &QPushButton::clicked, this, [this] { save(); });
    connect(remove_, &QPushButton::clicked, this, [this] { remove(); });
    connect(close, &QPushButton::clicked, this, &QDialog::reject);
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(status_, 1);
    buttons->addWidget(passages_);
    buttons->addWidget(saveButton);
    buttons->addWidget(remove_);
    buttons->addWidget(close);

    auto* layout = new QVBoxLayout(this);
    layout->addLayout(top, 1);
    layout->addLayout(buttons);
    recompute();
    // Começa no lance mais solicitado.
    if (!design_.lances.empty()) {
        const auto worst = std::max_element(design_.lances.begin(), design_.lances.end(),
                                            [](const auto& a, const auto& b) { return a.worst < b.worst; });
        showLance(static_cast<int>(worst - design_.lances.begin()));
    }
}

void ColumnDialog::readParams() {
    auto next = draft_.params;
    const std::tuple<QLineEdit*, double concrete::Params::*, double> fields[] = {
        {fck_, &concrete::Params::fck, 1e6},       {fyk_, &concrete::Params::fyk, 1e6},
        {cover_, &concrete::Params::cover, 1e-2},  {gammaF_, &concrete::Params::gammaF, 1},
        {gammaC_, &concrete::Params::gammaC, 1},   {gammaS_, &concrete::Params::gammaS, 1},
        {aggregate_, &concrete::Params::aggregate, 1e-3}};
    for (const auto& [edit, member, factor] : fields) {
        // Texto não alterado mantém o valor exato; texto inválido vira zero e é recusado.
        if (edit->text() == plain(next.*member / factor)) continue;
        next.*member = units::parseDecimal(edit->text().toStdString()).value_or(0) * factor;
    }
    if (next == draft_.params) return;
    draft_.params = next;
    recompute();
}

void ColumnDialog::recompute() {
    if (!document_->solved()) return;
    design_ = document_->columnFor(draft_);

    options_->setRowCount(0);
    addRow(options_, {tr("Automático"), design_.lances.empty() ? QString() : decimal(design_.steelMass + design_.stirrupMass, 1)},
           tr("Em cada lance, a opção que passa com menos aço."));
    int chosen = 0;
    for (const auto& o : design_.options) {
        if (o.feasible) addRow(options_, {phi(o.diameter), decimal(o.mass, 1), share(o.worst)});
        else addRow(options_, {phi(o.diameter), tr("não"), "—"}, QString::fromStdString(o.reason), true);
        if (std::abs(o.diameter - draft_.params.phiBottom) < 1e-9) chosen = options_->rowCount() - 1;
    }
    options_->selectRow(chosen);

    lances_->setRowCount(0);
    const int count = static_cast<int>(design_.lances.size());
    for (int i = count - 1; i >= 0; --i) {
        const auto& l = design_.lances[static_cast<std::size_t>(i)];
        addRow(lances_, {QString::number(i + 1), decimal(l.z0, 2) + " → " + decimal(l.z1, 2),
                         l.bars() ? QString("%1 %2 · %3 c/%4")
                                        .arg(l.bars())
                                        .arg(phi(l.phi), phi(l.phiStirrup), decimal(l.spacing * 100, 1))
                                  : QString("—"),
                         l.shape == concrete::ColumnShape::Circle
                             ? decimal(l.direction[0].lambda, 0)
                             : decimal(l.direction[0].lambda, 0) + " / " + decimal(l.direction[1].lambda, 0),
                         kilo(l.nMax, 0), l.bars() ? share(l.worst) : QString("—")});
    }
    remove_->setEnabled(stored_);
    passages_->setEnabled(!design_.transitions.empty());
    showLance(std::clamp(lance_, 0, std::max(0, count - 1)));

    QStringList problems;
    for (const auto& text : design_.errors) problems << QString::fromStdString(text);
    for (const auto& text : design_.failures) problems << QString::fromStdString(text);
    if (problems.isEmpty())
        status_->setText(tr("<b style='color:#288c46'>Atende</b>: flexo-compressão até %1 do permitido.")
                             .arg(share(design_.worst)));
    else
        status_->setText("<b style='color:#c81e1e'>" + tr("Não atende: ") + "</b>" +
                         problems.join(" ").toHtmlEscaped());
    const int id = document_->model().detailOf(draft_.elements.front());
    const auto now = id ? document_->model().details().at(id) : concrete::BeamDetail{};
    if (now.alignB != draft_.alignB || now.alignH != draft_.alignH)
        status_->setText(status_->text() + " " + tr("O momento do desvio entre os eixos entra quando você salvar: a estrutura é recalculada."));
}

void ColumnDialog::showLance(int index) {
    if (index < 0 || index >= static_cast<int>(design_.lances.size())) {
        section_->clear();
        interaction_->clear();
        showReport();
        return;
    }
    lance_ = index;
    const auto& l = design_.lances[static_cast<std::size_t>(index)];
    // Para onde a altura h aponta na planta, com o giro da seção.
    QString direction = tr("no plano do desenho");
    if (document_->model().spatial()) {
        const auto axis = solver::localAxes(document_->model(), l.elements.front()).y;
        direction = std::abs(axis.x) > 1 - 1e-6 ? tr("eixo X") : std::abs(axis.y) > 1 - 1e-6 ? tr("eixo Y") : tr("inclinada");
    }
    section_->setLance(l, design_.cover, direction);
    interaction_->setLance(draft_.params, l, design_.cover);
    lances_->selectRow(static_cast<int>(design_.lances.size()) - 1 - index);
    showReport();
}

void ColumnDialog::showReport() {
    QString html;
    const auto caseName = [this](int index) {
        const auto i = static_cast<std::size_t>(index);
        return i < design_.combinations.size() ? QString::fromStdString(design_.combinations[i]) : QString();
    };
    if (lance_ >= 0 && lance_ < static_cast<int>(design_.lances.size())) {
        const auto& l = design_.lances[static_cast<std::size_t>(lance_)];
        html += "<p><b>" +
                tr("Lance %1: %2 cm, comprimento de flambagem %3 m%4")
                    .arg(lance_ + 1)
                    .arg(QString::fromStdString(concrete::sizeText(l)), decimal(l.le, 2),
                         l.cantilever ? tr(" (em balanço)") : QString()) +
                (l.wall ? tr(" — pilar-parede") +
                              (l.strips ? tr(", verificado também em %1 faixas").arg(l.strips)
                                        : tr(", faixas dispensadas (λi < 35)"))
                        : QString()) +
                "</b><br>" +
                tr("Nd: base %1 kN, topo %2 kN%5. As: %3 cm² (mínimo %4 cm²).")
                    .arg(kilo(l.nBase), kilo(l.nTop), decimal(l.steelArea * 1e4, 2),
                         decimal(l.minimumArea * 1e4, 2),
                         caseName(l.combination).isEmpty() ? QString() : tr(" (manda %1)").arg(caseName(l.combination))) +
                "</p>";
        html += "<table cellspacing='0' cellpadding='3'><tr>";
        for (const auto& head : {tr("Direção"), tr("λ"), tr("λ1"), tr("αb"), tr("M base"), tr("M topo"),
                                 tr("M mín."), tr("M 2ª ordem")})
            html += "<th align='left'>" + head + "</th>";
        html += "</tr>";
        const bool circular = l.shape == concrete::ColumnShape::Circle;
        for (int axis = 0; axis < (circular ? 1 : 2); ++axis) {
            const auto& d = l.direction[static_cast<std::size_t>(axis)];
            html += QString("<tr><td>%1</td><td>%2</td><td>%3</td><td>%4</td><td>%5</td><td>%6</td><td>%7</td>"
                            "<td>%8</td></tr>")
                        .arg(circular ? tr("resultante") : QString(axis == 0 ? "h" : "b"))
                        .arg(decimal(d.lambda, 1), decimal(d.lambda1, 1), decimal(d.alphaB, 2), kilo(d.base),
                             kilo(d.top), kilo(d.minimum), kilo(d.second));
        }
        html += "</table><table cellspacing='0' cellpadding='3'><tr>";
        for (const auto& head : {tr("Caso"), tr("Combinação"), tr("Nd (kN)"), tr("Md h"), tr("Md b"), tr("Aproveitamento")})
            html += "<th align='left'>" + head + "</th>";
        html += "</tr>";
        QString previous;
        auto cases = l.cases;
        // Muitas combinações: os mais solicitados primeiro, e só os que importam.
        const bool many = design_.combinations.size() > 1;
        if (many)
            std::stable_sort(cases.begin(), cases.end(), [](const auto& a, const auto& b) { return a.ratio > b.ratio; });
        const std::size_t listed = many ? std::min<std::size_t>(cases.size(), 12) : cases.size();
        for (std::size_t i = 0; i < listed; ++i) {
            const auto& c = cases[i];
            const QString line = QString("<tr><td>%1</td><td>%2</td><td>%3</td><td>%4</td><td>%5</td><td>%6</td></tr>")
                                     .arg(QString::fromStdString(c.name), caseName(c.combination).section(" (", 0, 0),
                                          kilo(c.n), kilo(c.mh), kilo(c.mb),
                                          l.bars() ? share(c.ratio) : QString("—"));
            if (line != previous) html += line;
            previous = line;
        }
        html += "</table><p><i>" + tr("Momentos de cálculo em kN·m.") +
                (listed < cases.size() ? tr(" Os %1 casos mais solicitados de %2.").arg(listed).arg(cases.size()) : QString()) +
                "</i></p>";
        if (const auto* t = design_.transitionAbove(static_cast<std::size_t>(lance_))) {
            QStringList what;
            if (const int n = t->count(concrete::BarFate::Straight)) what << tr("%1 seguem retas (traspasse %2 cm)").arg(n).arg(decimal(t->lap * 100, 0));
            if (const int n = t->count(concrete::BarFate::Crank)) what << tr("%1 desviam").arg(n);
            if (const int n = t->count(concrete::BarFate::Stop)) what << tr("%1 param com gancho").arg(n);
            if (t->starters) what << tr("%1 arranques %2 de %3 cm").arg(t->starters).arg(phi(t->starterDiameter), decimal(t->starterLength() * 100, 0));
            html += "<p>" + tr("No topo deste lance, das %1 barras: %2.").arg(l.bars()).arg(what.join("; ")) +
                    (l.closeSpacing > 0 ? tr(" Estribos c/ %1 cm junto à passagem.").arg(decimal(l.closeSpacing * 100, 0)) : QString()) + "</p>";
        }
        html += "<p>" +
                tr("Pilar todo: barras %1 kg, estribos %2 kg, total %3 kg (sem perdas).")
                    .arg(decimal(design_.steelMass, 1), decimal(design_.stirrupMass, 1),
                         decimal(design_.steelMass + design_.stirrupMass, 1)) +
                "</p>";
    }
    for (const auto& note : design_.notes) html += "<p><i>" + QString::fromStdString(note).toHtmlEscaped() + "</i></p>";
    report_->setHtml(html);
}

void ColumnDialog::save() {
    readParams();
    if (!design_.errors.empty()) return;
    if (!document_->setDetail(draft_)) return;
    draft_.id = document_->model().detailOf(draft_.elements.front());
    stored_ = true;
    recompute();
    status_->setText(status_->text() + " " + tr("Gravado no projeto."));
}

void ColumnDialog::remove() {
    if (!stored_ || !document_->removeDetail(draft_.id)) return;
    stored_ = false;
    draft_.id = 0;
    accept();
}
}
