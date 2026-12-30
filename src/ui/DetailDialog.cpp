#include "ui/DetailDialog.h"

#include "core/drawing/Nodes.h"
#include "core/solver/Joints.h"
#include "core/units/Number.h"
#include "ui/ActionDialogs.h"
#include "ui/DetailViews.h"
#include "ui/NodeDialog.h"
#include "ui/ResultsText.h"
#include "ui/Scroll.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScreen>
#include <QSplitter>
#include <QTabWidget>
#include <QTableWidget>
#include <QTextEdit>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <memory>

namespace viga::ui {
namespace {
QString decimal(double value, int places) { return QString::number(value, 'f', places).replace('.', ','); }
QString plain(double value) { return QString::fromStdString(units::formatDecimal(value)); }
QString phi(double diameter) {
    const double mm = units::toMilli(diameter);
    return QString::fromUtf8("φ") + decimal(mm, std::abs(mm - std::round(mm)) < 1e-6 ? 0 : 1);
}
}

DetailDialog::DetailDialog(Document* document, std::vector<int> elements, QWidget* parent)
    : QDialog(parent), document_(document) {
    const auto& model = document->model();
    concrete::checkBeam(model, elements);
    draft_.elements = elements;
    // Reabre o detalhamento gravado destas barras, se houver.
    for (const auto& [id, detail] : model.details()) {
        auto sorted = detail.elements;
        concrete::checkBeam(model, sorted);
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
    setWindowTitle(tr("Detalhamento — viga %1").arg(names.join(", ")));
    // Cabe também em telas pequenas; a janela pode ser ampliada.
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
    field(fck_, "detailFck", tr("fck do concreto (MPa)"), units::toMega(p.fck));
    field(fyk_, "detailFyk", tr("fyk das barras (MPa)"), units::toMega(p.fyk));
    field(cover_, "detailCover", tr("Cobrimento (cm)"), p.cover * 100);
    field(gammaF_, "detailGammaF", tr("γf (cargas)"), p.gammaF);
    if (document_->analysisOptions().combinations.enabled) {
        gammaF_->setEnabled(false);
        gammaF_->setToolTip(tr("Não vale aqui: os coeficientes são os de Analisar > Ações e combinações."));
    }
    field(gammaC_, "detailGammaC", tr("γc (concreto)"), p.gammaC);
    field(gammaS_, "detailGammaS", tr("γs (aço)"), p.gammaS);
    field(aggregate_, "detailAggregate", tr("Agregado máximo (mm)"), units::toMilli(p.aggregate));

    field(vibrator_, "detailVibrator", tr("Vibrador (mm)"), units::toMilli(p.vibrator));
    vibrator_->setToolTip(tr("Diâmetro da agulha. Entre as barras de cima sobra ao menos um vão para ela passar; quando não "
                             "sobra, o programa vai para a 2ª camada. 0 = não verificar."));
    field(drop_, "detailDrop", tr("Topo abaixo do piso (cm)"), p.drop * 100);
    drop_->setToolTip(tr("Viga rebaixada (positivo) ou invertida (negativo). Entra nos estribos de suspensão das vigas que "
                         "se cruzam e nos desenhos; o cálculo dos esforços não muda."));

    // Como cortar as barras e os estribos.
    const auto choice = [&](QComboBox*& box, const char* name, const QString& label, const QStringList& items,
                            bool concrete::Params::* target) {
        box = new QComboBox;
        box->setObjectName(name);
        box->addItems(items);
        box->setCurrentIndex(draft_.params.*target ? 1 : 0);
        form->addRow(label, box);
        connect(box, &QComboBox::currentIndexChanged, this, [this, target](int index) {
            draft_.params.*target = index == 1;
            recompute();
        });
    };
    choice(bars_, "detailBars", tr("Barras"), {tr("Escalonadas"), tr("Corridas (viga toda)")},
           &concrete::Params::straightBars);
    choice(spacing_, "detailStirrups", tr("Estribos"), {tr("Por trecho"), tr("Espaçamento único")},
           &concrete::Params::uniformStirrups);
    choice(mixed_, "detailMixed", tr("Duas bitolas"), {tr("Não misturar"), tr("Quando compensar")}, &concrete::Params::mixed);
    mixed_->setToolTip(tr("No máximo duas bitolas vizinhas por face, com a mais grossa nos cantos do estribo. O programa só "
                          "mistura se poupar 5% do aço longitudinal da viga ou uma camada."));
    for (int face = 0; face < 2; ++face) {
        auto* box = second_[face] = new QComboBox;
        box->setObjectName(face ? "detailSecondTop" : "detailSecondBottom");
        box->setToolTip(tr("Escolha antes a bitola principal na tabela ao lado; aqui aparecem as vizinhas."));
        form->addRow(face ? tr("2ª bitola em cima") : tr("2ª bitola embaixo"), box);
        connect(box, &QComboBox::activated, this, [this, box, face](int) {
            (face ? draft_.params.phiTop2 : draft_.params.phiBottom2) = box->currentData().toDouble();
            recompute();
        });
    }
    QComboBox* doubled = nullptr;
    choice(doubled, "detailDouble", tr("Armadura dupla"), {tr("Não usar"), tr("Se precisar")},
           &concrete::Params::doubleSteel);
    doubled->setToolTip(tr("Onde o momento passa do que a armadura simples aguenta (x/d = 0,45), o programa põe aço "
                           "também no lado comprimido. Sem isso, a viga não atende e é preciso aumentar a seção."));
    field(camber_, "detailCamber", tr("Contraflecha (cm)"), p.camber * 100);
    camber_->setToolTip(tr("Descontada da flecha nos vãos que passam do limite, até vão/350 (NBR 6118, 13.3)."));
    auto* exposure = new QComboBox;
    exposure->setObjectName("detailCrackLimit");
    exposure->addItem(tr("Classe I: 0,4 mm"), 0.0004);
    exposure->addItem(tr("Classe II ou III: 0,3 mm"), 0.0003);
    exposure->addItem(tr("Classe IV: 0,2 mm"), 0.0002);
    exposure->addItem(tr("Não verificar"), 0.0);
    exposure->setToolTip(tr("Abertura máxima pela classe de agressividade (NBR 6118, tabela 13.4). Se passar, o programa "
                            "põe mais aço."));
    for (int i = 0; i < exposure->count(); ++i)
        if (std::abs(exposure->itemData(i).toDouble() - draft_.params.crackLimit) < 1e-9) exposure->setCurrentIndex(i);
    form->addRow(tr("Fissuras"), exposure);
    connect(exposure, &QComboBox::currentIndexChanged, this, [this, exposure](int index) {
        draft_.params.crackLimit = exposure->itemData(index).toDouble();
        recompute();
    });
    const auto& shape = model.sections().at(model.elements().at(elements.front()).section).shape;
    {
        const auto check = [&](const char* name, const QString& label, bool concrete::Params::* target,
                               const QString& tip) {
            auto* box = new QCheckBox(label);
            box->setObjectName(name);
            box->setChecked(draft_.params.*target);
            box->setToolTip(tip);
            form->addRow(box);
            connect(box, &QCheckBox::toggled, this, [this, target](bool on) {
                draft_.params.*target = on;
                recompute();
            });
        };
        if (shape != "t" && shape != "t_inverted") {
            const auto& dims = model.sections().at(model.elements().at(elements.front()).section).dimensions;
            if (!dims.empty() && slabs::beside(model, draft_.elements, dims.front(), false).some)
                check("detailSlabFlange", tr("Laje trabalha como mesa (viga T)"), &concrete::Params::slabFlange,
                      tr("A laje de cima ajuda na compressão e na flecha, na largura da NBR 6118, 14.6.2.2. A armadura dela que cruza a viga é conferida em \"O que falta\"."));
        } else {
        check("detailEffectiveFlange", tr("Largura colaborante (NBR 6118)"), &concrete::Params::effectiveFlange,
              tr("Limita a largura da mesa que ajuda na compressão a 10% da distância entre momentos nulos "
                 "para cada lado da alma."));
        check("detailFlangeBars", tr("Barras tracionadas também na mesa"), &concrete::Params::flangeBars,
              tr("Quando a mesa está tracionada, espalha parte das barras fora da alma: menos camadas."));
        }
    }

    auto* tabs = new QTabWidget;
    const auto table = [&](QTableWidget*& out, const char* name, const QString& title, const QStringList& head,
                           double concrete::Params::* target, double concrete::Params::* second) {
        out = new QTableWidget(0, head.size());
        out->setObjectName(name);
        out->setHorizontalHeaderLabels(head);
        out->verticalHeader()->hide();
        out->setSelectionBehavior(QAbstractItemView::SelectRows);
        out->setSelectionMode(QAbstractItemView::SingleSelection);
        out->setEditTriggers(QAbstractItemView::NoEditTriggers);
        out->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        out->horizontalHeader()->setMinimumSectionSize(40);
        out->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
        tabs->addTab(out, title);
        connect(out, &QTableWidget::cellClicked, this, [this, out, target, second](int row, int) {
            draft_.params.*target = out->item(row, 0)->data(Qt::UserRole).toDouble();
            if (second) draft_.params.*second = out->item(row, 0)->data(Qt::UserRole + 1).toDouble();
            recompute();
        });
    };
    table(bottom_, "optionsBottom", tr("Baixo"), {tr("Bitola"), tr("Barras"), tr("Cam."), tr("kg")},
          &concrete::Params::phiBottom, &concrete::Params::phiBottom2);
    table(top_, "optionsTop", tr("Cima"), {tr("Bitola"), tr("Barras"), tr("Cam."), tr("kg")},
          &concrete::Params::phiTop, &concrete::Params::phiTop2);
    table(stirrups_, "optionsStirrup", tr("Estribos"), {tr("Bitola"), tr("Esp. (cm)"), tr("Aço (kg)")},
          &concrete::Params::phiStirrup, nullptr);

    auto* left = new QWidget;
    auto* leftLayout = new QVBoxLayout(left);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->addLayout(form);
    leftLayout->addWidget(new QLabel(tr("Opções de bitola (clique para escolher):")));
    leftLayout->addWidget(tabs, 1);
    tabs->setMinimumHeight(180);
    auto* side = scrollable(left, false);
    side->setFixedWidth(330);

    elevation_ = new BeamElevation;
    section_ = new SectionDrawing;
    report_ = new QTextEdit;
    report_->setObjectName("detailReport");
    report_->setReadOnly(true);
    connect(elevation_, &BeamElevation::picked, this, [this](double x) { section_->setDesign(design_, x); });

    auto* drawings = new QSplitter(Qt::Horizontal);
    drawings->addWidget(scrollable(elevation_, true, {340, 260}));
    drawings->addWidget(scrollable(section_, false, {270, 260}));
    drawings->setStretchFactor(0, 1);
    auto* right = new QSplitter(Qt::Vertical);
    right->addWidget(drawings);
    right->addWidget(report_);
    right->setStretchFactor(0, 4);
    right->setStretchFactor(1, 1);
    // Os desenhos ficam com o espaço; o texto rola.
    right->setChildrenCollapsible(false);
    right->setSizes({560, 160});
    drawings->setChildrenCollapsible(false);
    drawings->setSizes({620, 270});

    auto* top = new QHBoxLayout;
    top->addWidget(side);
    top->addWidget(right, 1);

    status_ = new QLabel;
    status_->setObjectName("detailStatus");
    status_->setWordWrap(true);
    auto* saveButton = new QPushButton(tr("Salvar detalhamento"));
    saveButton->setObjectName("detailSave");
    remove_ = new QPushButton(tr("Remover detalhamento"));
    remove_->setObjectName("detailRemove");
    auto* close = new QPushButton(tr("Fechar"));
    torsion_ = new QPushButton(tr("Reduzir a torção..."));
    torsion_->setObjectName("detailTorsion");
    torsion_->setToolTip(tr("Confere se a torção é só de compatibilidade e, se for, reduz a rigidez e recalcula."));
    connect(torsion_, &QPushButton::clicked, this,
            [this] { offerTorsionReduction(document_, this, [this] { recompute(); }); });
    nodes_ = new QPushButton(tr("Nós..."));
    nodes_->setObjectName("detailNodes");
    nodes_->setToolTip(tr("Desenho de cada apoio da viga, em corte e em planta: ancoragem, ganchos e as barras do pilar."));
    connect(nodes_, &QPushButton::clicked, this, [this] { showNodes(); });
    for (auto* button : {torsion_, nodes_, saveButton, remove_, close}) button->setAutoDefault(false);
    connect(saveButton, &QPushButton::clicked, this, [this] { save(); });
    connect(remove_, &QPushButton::clicked, this, [this] { remove(); });
    connect(close, &QPushButton::clicked, this, &QDialog::reject);
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(status_, 1);
    buttons->addWidget(torsion_);
    buttons->addWidget(nodes_);
    buttons->addWidget(saveButton);
    buttons->addWidget(remove_);
    buttons->addWidget(close);

    auto* layout = new QVBoxLayout(this);
    layout->addLayout(top, 1);
    layout->addLayout(buttons);
    recompute();
    if (!design_.stations.empty()) {
        // Começa no ponto de maior momento.
        const auto worst = std::max_element(design_.stations.begin(), design_.stations.end(),
                                            [](const auto& a, const auto& b) { return std::abs(a.md) < std::abs(b.md); });
        elevation_->setCursorX(worst->x);
        section_->setDesign(design_, elevation_->cursorX());
    }
}

void DetailDialog::readParams() {
    auto next = draft_.params;
    const std::tuple<QLineEdit*, double concrete::Params::*, double> fields[] = {
        {fck_, &concrete::Params::fck, 1e6},       {fyk_, &concrete::Params::fyk, 1e6},
        {cover_, &concrete::Params::cover, 1e-2},  {gammaF_, &concrete::Params::gammaF, 1},
        {gammaC_, &concrete::Params::gammaC, 1},   {gammaS_, &concrete::Params::gammaS, 1},
        {aggregate_, &concrete::Params::aggregate, 1e-3}, {camber_, &concrete::Params::camber, 1e-2},
        {vibrator_, &concrete::Params::vibrator, 1e-3},   {drop_, &concrete::Params::drop, 1e-2}};
    for (const auto& [edit, member, factor] : fields) {
        // Texto não alterado mantém o valor exato; texto inválido vira zero e é recusado.
        if (edit->text() == plain(next.*member / factor)) continue;
        next.*member = units::parseDecimal(edit->text().toStdString()).value_or(0) * factor;
    }
    if (next == draft_.params) return;
    draft_.params = next;
    recompute();
}

void DetailDialog::recompute() {
    if (!document_->solved()) return;
    design_ = document_->designFor(draft_);
    const auto& p = draft_.params;
    fillOptions(bottom_, design_.bottomOptions, {p.phiBottom, p.phiBottom2}, {design_.phiBottom, design_.phiBottom2}, false);
    fillOptions(top_, design_.topOptions, {p.phiTop, p.phiTop2}, {design_.phiTop, design_.phiTop2}, false);
    fillOptions(stirrups_, design_.stirrupOptions, {p.phiStirrup, 0}, {design_.phiStirrup, 0}, true);
    fillSeconds();
    nodes_->setEnabled(std::any_of(design_.holders.begin(), design_.holders.end(),
                                   [](const auto& s) { return s.kind != concrete::SupportKind::Point; }));
    elevation_->setDesign(design_);
    section_->setDesign(design_, elevation_->cursorX());
    remove_->setEnabled(stored_);
    torsion_->setVisible(design_.torsionFails() && document_->spatialResults() &&
                         document_->analysisOptions().torsionStiffness > solver::kNeglectedTorsion);
    showReport();
}

void DetailDialog::fillSeconds() {
    const auto& all = concrete::barDiameters();
    for (int face = 0; face < 2; ++face) {
        QComboBox* box = second_[face];
        const double main = face ? draft_.params.phiTop : draft_.params.phiBottom;
        double& second = face ? draft_.params.phiTop2 : draft_.params.phiBottom2;
        box->clear();
        box->addItem(main > 0 ? tr("Nenhuma") : tr("Automática"), 0.0);
        const auto at = std::find_if(all.begin(), all.end(), [&](double d) { return std::abs(d - main) < 1e-9; });
        if (at != all.end())
            for (std::ptrdiff_t step : {-1, 1}) {
                const auto i = at - all.begin() + step;
                if (i >= 0 && i < static_cast<std::ptrdiff_t>(all.size())) box->addItem(phi(all[static_cast<std::size_t>(i)]) + " mm", all[static_cast<std::size_t>(i)]);
            }
        box->setEnabled(main > 0);
        for (int i = 0; i < box->count(); ++i)
            if (std::abs(box->itemData(i).toDouble() - second) < 1e-9) box->setCurrentIndex(i);
    }
}

void DetailDialog::showNodes() {
    // O rascunho entra no lugar do que está gravado.
    auto model = std::make_shared<model::StructuralModel>(document_->model());
    if (model->setDetail(draft_)) return;
    const int id = model->detailOf(draft_.elements.front());
    auto beams = std::make_shared<std::map<int, concrete::Design>>(document_->designs());
    (*beams)[id] = design_;
    const drawing::NodeData data{model.get(), beams.get(), &document_->columnDesigns()};
    QStringList names;
    std::vector<std::size_t> which;
    for (std::size_t i = 0; i < design_.holders.size(); ++i) {
        const auto& s = design_.holders[i];
        if (s.kind == concrete::SupportKind::Point) continue;
        names << QString::fromStdString(model->elementNames({s.element})) + tr(", em x = %1 m").arg(decimal(s.x, 2));
        which.push_back(i);
    }
    if (names.isEmpty()) return;
    auto* dialog = new NodeDialog(tr("Nós da viga"), names, [model, beams, data, which, id](int index) {
        return drawing::nodeDrawing(data, id, which.at(static_cast<std::size_t>(index)));
    }, this);
    dialog->setCages([model, beams, data, which, id](int index) {
        const auto& design = beams->at(id);
        const double x = design.holders.at(which.at(static_cast<std::size_t>(index))).x;
        double at = 0;
        int node = model->elements().at(design.elements.front()).start;
        for (int bar : design.elements) {
            if (x < at + 1e-6) break;
            at += model->length(bar), node = model->elements().at(bar).end;
        }
        return concrete::nodeCage(*model, node, *beams, *data.columns);
    });
    dialog->open();
}

void DetailDialog::fillOptions(QTableWidget* table, const std::vector<concrete::Option>& options, Pair chosen, Pair used,
                               bool stirrups) {
    table->setRowCount(0);
    const auto both = [](Pair pair) {
        if (!(pair.second > 0)) return phi(pair.first);
        return phi(std::max(pair.first, pair.second)) + " + " + phi(std::min(pair.first, pair.second)).mid(1);
    };
    const auto same = [](Pair a, Pair b) {
        const auto sorted = [](Pair q) { return q.first < q.second ? Pair{q.second, q.first} : q; };
        return std::abs(sorted(a).first - sorted(b).first) < 1e-9 && std::abs(sorted(a).second - sorted(b).second) < 1e-9;
    };
    const auto row = [&](Pair value, const QStringList& cells, bool feasible, const QString& tip) {
        const int r = table->rowCount();
        table->insertRow(r);
        for (int c = 0; c < table->columnCount(); ++c) {
            auto* item = new QTableWidgetItem(c < cells.size() ? cells[c] : QString());
            item->setData(Qt::UserRole, value.first);
            item->setData(Qt::UserRole + 1, value.second);
            item->setToolTip(tip);
            if (!feasible) item->setForeground(QColor(150, 150, 150));
            table->setItem(r, c, item);
        }
        if (same(value, chosen)) table->selectRow(r);
    };
    row({0, 0}, {chosen.first == 0 && used.first > 0 ? tr("Auto (%1)").arg(both(used)) : tr("Auto")}, true,
        tr("O programa escolhe a opção com menos aço, evitando muitas barras."));
    for (const auto& o : options) {
        const Pair pair{o.diameter, o.thin};
        const QString name = both(pair);
        const QString why = QString::fromStdString(o.reason);
        if (!o.feasible) row(pair, {name, tr("não")}, false, why);
        else if (stirrups) row(pair, {name, decimal(o.spacing * 100, 1), decimal(o.mass, 1)}, true, QString());
        else
            row(pair, {name, QString::number(o.bars), QString::number(o.layers), decimal(o.mass, 1)}, true,
                tr("%1 cm² no ponto mais armado").arg(decimal(o.area * 1e4, 2)));
    }
}

namespace {
QString serviceSummary(const concrete::Design& d) {
    double sag = 0;
    for (const auto& s : d.spans) sag = std::max(sag, s.net() / s.limit);
    QString out;
    if (sag > 0) out += DetailDialog::tr(" Flecha até %1% do limite.").arg(decimal(100 * sag, 0));
    if (d.crackLimit > 0)
        out += DetailDialog::tr(" Fissura até %1 mm.")
                   .arg(decimal(1000 * std::max(d.cracks[0].width, d.cracks[1].width), 2));
    return out;
}
}

void DetailDialog::showReport() {
    QStringList problems;
    for (const auto& text : design_.errors) problems << QString::fromStdString(text);
    for (const auto& text : design_.failures) problems << QString::fromStdString(text);
    if (problems.isEmpty())
        status_->setText(tr("<b style='color:#288c46'>Atende</b>: momento até %1% e cortante até %2% do permitido.")
                             .arg(decimal(100 * design_.momentRatio, 0), decimal(100 * design_.shearRatio, 0)) +
                         (design_.torsionRatio > 0
                              ? tr(" Torção até %1%.").arg(decimal(100 * design_.torsionRatio, 0))
                              : QString()) + serviceSummary(design_));
    else
        status_->setText("<b style='color:#c81e1e'>" + tr("Não atende: ") + "</b>" + problems.join(" ").toHtmlEscaped());

    QString html = "<b>" + tr("Relação de aço") + "</b><table cellspacing='0' cellpadding='3'><tr>";
    for (const auto& head : {tr("Posição"), tr("Face"), tr("Quant."), tr("Bitola"), tr("Comprimento (cm)"), tr("kg")})
        html += "<th align='left'>" + head + "</th>";
    html += "</tr>";
    for (const auto& pos : design_.positions) {
        const QString face = pos.hanger                           ? tr("porta-estribo")
                             : pos.face == concrete::Face::Bottom ? tr("baixo")
                             : pos.face == concrete::Face::Top    ? tr("cima")
                             : pos.face == concrete::Face::Flange ? tr("mesa")
                             : design_.torsionSteel > 0           ? tr("lateral")
                                                                  : tr("pele");
        html += QString("<tr><td>N%1</td><td>%2</td><td>%3</td><td>%4</td><td>%5</td><td>%6</td></tr>")
                    .arg(pos.number)
                    .arg(face)
                    .arg(pos.quantity)
                    .arg(phi(pos.diameter), decimal(pos.length * 100, 0), decimal(pos.mass, 1));
    }
    html += "</table>";
    if (const auto& f = design_.flange; f.count)
        html += "<p>" + tr("Ligação mesa-alma: %1 barras retas %2 c/ %3 cm, atravessando a mesa, c = %4 cm, %5 kg.")
                            .arg(f.count)
                            .arg(phi(f.diameter), decimal(f.spacing * 100, 1), decimal(f.length * 100, 0),
                                 decimal(f.mass, 1)) + "</p>";
    const QString bars = design_.flange.count ? tr("Barras longitudinais e da mesa") : tr("Longitudinal");
    html += "<p>" + bars + tr(": %1 kg. Estribos: %2 × %3, %4 kg. Total: %5 kg (sem perdas).")
                        .arg(decimal(design_.steelMass, 1))
                        .arg(design_.stirrupCount * std::max(1, design_.legs / 2))
                        .arg(phi(design_.phiStirrup), decimal(design_.stirrupMass, 1),
                             decimal(design_.steelMass + design_.stirrupMass, 1)) + "</p>";
    if (design_.splices > 0)
        html += "<p>" + tr("Mais %1 kg de traspasse em %2 emenda(s), nas barras com mais de 12 m. O quantitativo já soma "
                           "esse aço; o lugar da emenda é decisão do projetista.")
                            .arg(decimal(design_.lapMass, 1)).arg(design_.splices) + "</p>";
    // Quanto custa a outra forma de cortar, para decidir.
    if (design_.ok() && document_->solved()) {
        const auto total = [&](bool straight) {
            auto other = draft_;
            other.params.straightBars = other.params.uniformStirrups = straight;
            const auto d = document_->designFor(other);
            return d.ok() ? d.steelMass + d.stirrupMass : 0.0;
        };
        const double staggered = total(false), straight = total(true);
        if (staggered > 0 && straight > 0)
            html += "<p>" +
                    tr("Comparação do aço total: escalonado e por trecho %1 kg; tudo corrido e com um só "
                       "espaçamento %2 kg.")
                        .arg(decimal(staggered, 1), decimal(straight, 1)) +
                    "</p>";
    }
    for (const auto& a : design_.anchors) {
        const QString where = a.support == concrete::SupportKind::Beam ? tr("viga") : tr("pilar");
        html += "<p>" + tr("Ancoragem no %1 %2 (x = %3 m), barras de %4: %5 pede %6 cm da face à ponta do gancho e tem %7 cm%8.")
                            .arg(where, QString::fromStdString(document_->model().elementNames({a.element})), decimal(a.x, 2),
                                 a.top ? tr("cima") : tr("baixo"), phi(a.diameter), decimal(std::ceil(a.needed * 100 - 1e-6), 0),
                                 decimal(a.available * 100, 0) + (a.longBend ? tr(", com dobra de 35φ") : QString()),
                                 a.hairpins ? tr("; %1 grampo(s) %2 completam").arg(a.hairpins).arg(phi(a.hairpinDiameter))
                                 : a.ok     ? QString()
                                            : tr(" — <b>não ancora</b>")) + "</p>";
    }
    html += jointShearHtml(document_->model(), draft_, design_);
    html += "<p>" + tr("Alturas úteis: %1 cm (baixo) e %2 cm (cima). Decalagem al = %3 cm.")
                        .arg(decimal(design_.d * 100, 1), decimal(design_.dTop * 100, 1),
                             decimal(design_.shift * 100, 1)) + "</p>";
    html += hangingsHtml(document_->model(), design_) + serviceHtml(document_->model(), design_);
    for (const auto& note : design_.notes) html += "<p><i>" + QString::fromStdString(note).toHtmlEscaped() + "</i></p>";
    html += "<p><i>" +
            tr("Baseado na NBR 6118:2023 (flexão simples, cortante pelo modelo I e torção). A Emenda 1:2026 "
               "não foi incorporada. Não verifica emendas. Confira antes de executar.") +
            "</i></p>";
    report_->setHtml(html);
}

void DetailDialog::save() {
    readParams();
    if (!design_.errors.empty()) return;
    if (!document_->setDetail(draft_)) return;
    const int id = document_->model().detailOf(draft_.elements.front());
    draft_.id = id;
    stored_ = true;
    recompute();
    status_->setText(status_->text() + " " + tr("Gravado no projeto."));
}

void DetailDialog::remove() {
    if (!stored_ || !document_->removeDetail(draft_.id)) return;
    stored_ = false;
    draft_.id = 0;
    accept();
}
}
