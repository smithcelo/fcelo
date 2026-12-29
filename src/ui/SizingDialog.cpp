#include "ui/SizingDialog.h"
#include "core/concrete/Reference.h"

#include "core/units/Number.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QProgressDialog>
#include <QPushButton>
#include <QScreen>
#include <QTableWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <set>

namespace viga::ui {
namespace {
enum Column { Apply, Piece, Current, State, CurrentUse, Chosen, NewUse, Change, kColumns };

QString decimal(double value, int places) { return QString::number(value, 'f', places).replace('.', ','); }
QString plain(double value) { return QString::fromStdString(units::formatDecimal(value)); }
QString centimetres(double v) { return plain(std::round(v * 1000) / 10); }
QString shapeText(const sizing::Shape& s) { return centimetres(s.b) + " × " + centimetres(s.h); }
QString footingText(const model::Footing& f) {
    return centimetres(f.a) + " × " + centimetres(f.b) + " × " + centimetres(f.h);
}
QString useText(const sizing::Consumption& u) {
    return QObject::tr("%1 m³ · %2 kg · %3 m²").arg(decimal(u.concrete, 2), decimal(u.steel, 0), decimal(u.form, 1));
}
QString changeText(double before, double after) {
    if (!(before > 0)) return "—";
    const double percent = 100 * (after / before - 1);
    return std::abs(percent) < 0.5 ? QString("0%") : (percent > 0 ? "+" : "−") + decimal(std::abs(percent), 0) + "%";
}
}

sizing::StartingPrices& sessionPrices(const Document& document) {
    static sizing::StartingPrices start, now;
    const auto fresh = sizing::startingPrices(document.model(), document.purchase(), document.takeoff());
    if (!(fresh == start)) start = now = fresh;
    return now;
}

QString pricesOrigin(const sizing::StartingPrices& p) {
    if (!p.region.empty())
        return QObject::tr("Preços: %1, %2%3. O concreto e o aço já incluem a mão de obra; o aço é a média das bitolas do projeto.")
            .arg(QString::fromUtf8(concrete::kReferenceName), QString::fromUtf8(concrete::regionName(p.region)),
                 p.own ? QObject::tr(", com os que você informou") : QString());
    if (p.own) return QObject::tr("Preços: os que você informou em Analisar > Preços; o que falta são valores de partida.");
    return QObject::tr("Valores de partida, sem tabela: escolha o estado em Analisar > Preços, ou troque pelos da sua obra.");
}

SizingDialog::SizingDialog(Document* document, QWidget* parent)
    : QDialog(parent), document_(document), bars_(document->selectedElements()),
      footings_(document->selectedFootings()) {
    setObjectName("sizingDialog");
    setWindowTitle(tr("Sugerir seções e padronizar"));
    QSize size(1180, 720);
    if (const auto* display = screen()) size = size.boundedTo(display->availableGeometry().size() - QSize(40, 60));
    resize(size);
    setWindowFlag(Qt::WindowMaximizeButtonHint);

    kind_ = new QComboBox;
    kind_->setObjectName("sizingKind");
    kind_->addItems({tr("Vigas"), tr("Pilares"), tr("Sapatas")});
    types_ = new QComboBox;
    types_->setObjectName("sizingTypes");
    types_->addItem(tr("Livre: a melhor de cada uma"), 0);
    for (int i = 1; i <= 4; ++i) types_->addItem(i == 1 ? tr("1 só tipo") : tr("Até %1 tipos").arg(i), i);
    keepWidth_ = new QCheckBox(tr("Manter a largura (b)"));
    keepWidth_->setObjectName("sizingKeepWidth");
    keepWidth_->setChecked(true);
    keepWidth_->setToolTip(tr("Muda só a altura: a largura costuma vir da parede ou da arquitetura."));
    selected_ = new QCheckBox(tr("Só as selecionadas no desenho"));
    selected_->setObjectName("sizingSelected");
    detail_ = new QCheckBox(tr("Gravar também o detalhamento"));
    detail_->setObjectName("sizingDetail");
    detail_->setChecked(true);
    detail_->setToolTip(tr("As peças ainda sem detalhamento passam a ter um, que mostra se atendem depois da troca."));

    prices_ = sessionPrices(*document).prices;
    const auto price = [&](QLineEdit*& edit, const char* name, double value) {
        edit = new QLineEdit(plain(value));
        edit->setObjectName(name);
        edit->setMaximumWidth(80);
        edit->setToolTip(pricesOrigin(sessionPrices(*document_)) + "\n" +
                         tr("Troque pelo preço da sua obra. Só a proporção entre os três muda a escolha."));
        connect(edit, &QLineEdit::editingFinished, this, [this] {
            if (!members_.empty() && readPrices()) arrange();
        });
    };
    price(concrete_, "sizingConcrete", prices_.concrete);
    price(steel_, "sizingSteel", prices_.steel);
    price(form_, "sizingForm", prices_.form);
    formLabel_ = new QLabel;

    run_ = new QPushButton(tr("Sugerir"));
    run_->setObjectName("sizingRun");
    run_->setDefault(true);
    apply_ = new QPushButton(tr("Aplicar as marcadas"));
    apply_->setObjectName("sizingApply");
    apply_->setAutoDefault(false);
    apply_->setEnabled(false);
    auto* close = new QPushButton(tr("Fechar"));
    close->setAutoDefault(false);

    auto* choices = new QFormLayout;
    choices->addRow(tr("O quê"), kind_);
    choices->addRow(tr("Padronizar"), types_);
    auto* options = new QVBoxLayout;
    options->addWidget(selected_);
    options->addWidget(keepWidth_);
    options->addWidget(detail_);
    auto* prices = new QFormLayout;
    prices->addRow(tr("Concreto (R$/m³)"), concrete_);
    prices->addRow(tr("Aço (R$/kg)"), steel_);
    prices->addRow(formLabel_, form_);
    showForm();
    auto* top = new QHBoxLayout;
    top->addLayout(choices);
    top->addSpacing(16);
    top->addLayout(options);
    top->addSpacing(16);
    top->addLayout(prices);
    top->addStretch(1);
    top->addWidget(run_, 0, Qt::AlignBottom);

    table_ = new QTableWidget(0, kColumns);
    table_->setObjectName("sizingTable");
    table_->verticalHeader()->hide();
    table_->setSelectionMode(QAbstractItemView::NoSelection);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setHorizontalHeaderLabels({tr("Aplicar"), tr("Peça"), tr("Atual (cm)"), tr("Situação"),
                                       tr("Consumo atual"), tr("Sugerida (cm)"), tr("Consumo novo"), tr("Custo")});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setStretchLastSection(true);
    totals_ = new QLabel;
    totals_->setObjectName("sizingTotals");
    totals_->setWordWrap(true);
    status_ = new QLabel;
    status_->setObjectName("sizingStatus");
    status_->setWordWrap(true);
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(status_, 1);
    buttons->addWidget(apply_);
    buttons->addWidget(close);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(top);
    layout->addWidget(table_, 1);
    layout->addWidget(totals_);
    layout->addLayout(buttons);

    const auto refresh = [this] {
        const bool footings = kind() == Footings;
        const bool some = footings ? !footings_.isEmpty() : !bars_.isEmpty();
        selected_->setEnabled(some);
        selected_->setChecked(some);
        keepWidth_->setEnabled(!footings);
        keepWidth_->setChecked(kind() == Beams);
        detail_->setEnabled(!footings);
        for (auto* edit : {concrete_, steel_, form_}) edit->setEnabled(!footings);
        clear();
        status_->setText(footings
                             ? tr("Sapatas em poucos tamanhos: cada tipo fica com a medida da maior do seu grupo.")
                             : tr("Experimenta seções usuais com os esforços do último cálculo e mostra a mais barata que "
                                  "atende. Nada muda até você aplicar."));
    };
    connect(kind_, &QComboBox::currentIndexChanged, this, [this] { showForm(); });
    connect(kind_, &QComboBox::currentIndexChanged, this, refresh);
    connect(types_, &QComboBox::currentIndexChanged, this, [this] {
        if (!members_.empty()) arrange();
        else if (!standard_.empty()) suggest();
    });
    for (auto* box : {keepWidth_, selected_}) connect(box, &QCheckBox::clicked, this, [this] { clear(); });
    connect(run_, &QPushButton::clicked, this, [this] { suggest(); });
    connect(apply_, &QPushButton::clicked, this, [this] { apply(); });
    connect(close, &QPushButton::clicked, this, [this] { reject(); });
    connect(table_, &QTableWidget::itemChanged, this, [this] {
        if (!filling_) updateTotals();
    });
    // Abre no tipo do que está selecionado.
    const auto& m = document->model();
    if (!footings_.isEmpty()) kind_->setCurrentIndex(Footings);
    else if (std::any_of(bars_.begin(), bars_.end(), [&](int id) { return m.vertical(id); }) &&
             std::none_of(bars_.begin(), bars_.end(), [&](int id) { return m.level(id); }))
        kind_->setCurrentIndex(Columns);
    refresh();
}

SizingDialog::Kind SizingDialog::kind() const { return static_cast<Kind>(kind_->currentIndex()); }

void SizingDialog::clear() {
    members_.clear();
    standard_.clear();
    clearTable();
    totals_->clear();
    apply_->setEnabled(false);
}

void SizingDialog::clearTable() {
    // A tabela só apaga as listas mais tarde: até lá não podem ficar sobre as linhas novas.
    for (int r = 0; r < table_->rowCount(); ++r)
        if (auto* box = table_->cellWidget(r, Chosen)) box->hide();
    table_->setRowCount(0);
}

double& SizingDialog::formPrice() {
    double& own = kind() == Columns ? prices_.columnForm : kind() == Footings ? prices_.footingForm : prices_.form;
    if (own < 0) own = prices_.form;
    return own;
}

void SizingDialog::showForm() {
    formLabel_->setText(kind() == Columns ? tr("Fôrma de pilar (R$/m²)") : kind() == Footings ? tr("Fôrma de fundação (R$/m²)") : tr("Fôrma de viga (R$/m²)"));
    form_->setText(plain(formPrice()));
}

bool SizingDialog::readPrices() {
    for (const auto& [edit, target] : {std::pair{concrete_, &prices_.concrete}, std::pair{steel_, &prices_.steel},
                                       std::pair{form_, &formPrice()}}) {
        const auto value = units::parseDecimal(edit->text().toStdString());
        if (!value || *value < 0 || *value > 1e6) {
            status_->setText(tr("\"%1\" não é um preço válido.").arg(edit->text()));
            return false;
        }
        *target = *value;
    }
    if (prices_.concrete + prices_.steel + formPrice() <= 0) {
        status_->setText(tr("Informe pelo menos um preço."));
        return false;
    }
    sessionPrices(*document_).prices = prices_;
    return true;
}

void SizingDialog::suggest() {
    clear();
    if (!readPrices()) return;
    const auto only = [&](const QSet<int>& chosen) { return selected_->isChecked() ? chosen : QSet<int>{}; };
    if (kind() == Footings) {
        if (document_->model().footings().empty()) {
            status_->setText(tr("Ainda não há sapatas: crie em Sapatas (B)."));
            return;
        }
        standard_ = document_->standardFootings(only(footings_), types_->currentData().toInt());
        if (standard_.empty()) status_->setText(tr("Não foi possível padronizar: veja o motivo na aba Mensagens."));
        else fillFootings();
        return;
    }
    QProgressDialog progress(tr("Experimentando seções..."), tr("Parar"), 0, 0, this);
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(600);
    members_ = document_->trySections(kind() == Columns, only(bars_), keepWidth_->isChecked(), [&](int done, int total) {
        progress.setMaximum(total);
        progress.setValue(std::min(done, total - 1));
        QApplication::processEvents();
        return !progress.wasCanceled();
    });
    const bool stopped = progress.wasCanceled();
    progress.reset();
    if (members_.empty()) {
        status_->setText(stopped ? tr("Parado.") : tr("Nenhuma peça para experimentar: veja a aba Mensagens."));
        return;
    }
    arrange();
}

void SizingDialog::arrange() {
    const auto chosen = sizing::choose(members_, prices_.withForm(formPrice()), types_->currentData().toInt());
    const auto& m = document_->model();
    filling_ = true;
    clearTable();
    table_->setRowCount(static_cast<int>(members_.size()));
    int without = 0;
    for (std::size_t i = 0; i < members_.size(); ++i) {
        const auto& member = members_[i];
        const auto& now = member.trials.front();
        const int row = static_cast<int>(i);
        const auto cell = [&](int column, const QString& text) {
            auto* item = new QTableWidgetItem(text);
            table_->setItem(row, column, item);
            return item;
        };
        cell(Piece, QString::fromStdString(m.elementNames(member.detail.elements)));
        cell(Current, member.mixed ? tr("varia (%1 na base)").arg(shapeText(member.current)) : shapeText(member.current));
        auto* state = cell(State, now.ok ? tr("atende") : tr("não atende"));
        state->setForeground(now.ok ? QColor(40, 140, 70) : QColor(200, 30, 30));
        state->setToolTip(QString::fromStdString(now.reason));
        cell(CurrentUse, now.ok ? useText(now.use) : QString("—"));
        cell(NewUse, {});
        cell(Change, {});
        // Todas as que atendem, da mais barata à mais cara: o usuário pode escolher outra.
        auto* box = new QComboBox;
        box->setObjectName(QString("sizingChoice%1").arg(row));
        std::vector<int> passing;
        for (std::size_t t = 0; t < member.trials.size(); ++t)
            if (member.trials[t].ok) passing.push_back(static_cast<int>(t));
        std::stable_sort(passing.begin(), passing.end(), [&](int a, int b) {
            return member.trials[static_cast<std::size_t>(a)].use.cost(prices_.withForm(formPrice())) <
                   member.trials[static_cast<std::size_t>(b)].use.cost(prices_.withForm(formPrice()));
        });
        for (int t : passing) {
            const auto& trial = member.trials[static_cast<std::size_t>(t)];
            box->addItem((t == 0 && member.mixed ? tr("como está") : shapeText(trial.shape)) + " · R$ " + decimal(trial.use.cost(prices_.withForm(formPrice())), 0), t);
        }
        if (passing.empty()) box->addItem(tr("nenhuma atende"), -1), box->setEnabled(false), ++without;
        else if (chosen[i] >= 0) box->setCurrentIndex(box->findData(chosen[i]));
        table_->setCellWidget(row, Chosen, box);
        auto* mark = cell(Apply, {});
        const int pick = box->currentData().toInt();
        const bool changes = pick > 0 && chosen[i] >= 0;
        mark->setFlags(pick >= 0 ? Qt::ItemIsEnabled | Qt::ItemIsUserCheckable : Qt::NoItemFlags);
        mark->setCheckState(changes ? Qt::Checked : Qt::Unchecked);
        connect(box, &QComboBox::currentIndexChanged, this, [this, row, box] {
            table_->item(row, Apply)->setCheckState(box->currentData().toInt() > 0 ? Qt::Checked : Qt::Unchecked);
            updateTotals();
        });
    }
    filling_ = false;
    updateTotals();
    status_->setText(without ? tr("<b style='color:#c81e1e'>%1 peça(s) sem seção usual que atenda.</b> Passe o mouse na "
                                  "situação para ver o motivo; experimente liberar a largura.").arg(without)
                             : tr("Mude a escolha em \"Sugerida\" se quiser. Ao aplicar, a estrutura é recalculada: "
                                  "seções novas mudam os esforços."));
}

void SizingDialog::fillFootings() {
    const auto& m = document_->model();
    filling_ = true;
    table_->setRowCount(static_cast<int>(standard_.size()));
    int row = 0;
    std::set<std::tuple<double, double, double>> kinds;
    for (const auto& [id, f] : standard_) {
        const auto& old = m.footings().at(id);
        const auto& design = document_->footingDesigns().at(id);
        const double before = old.a * old.b * old.h, after = f.a * f.b * f.h;
        kinds.insert({std::max(f.a, f.b), std::min(f.a, f.b), f.h});
        const QStringList cells{{},
                                QString::fromStdString(foundations::nameOf(old)),
                                footingText(old),
                                design.ok() ? tr("atende") : tr("não atende"),
                                decimal(before, 2) + " m³",
                                footingText(f),
                                decimal(after, 2) + " m³",
                                changeText(before, after)};
        for (int c = 0; c < cells.size(); ++c) table_->setItem(row, c, new QTableWidgetItem(cells[c]));
        table_->item(row, State)->setForeground(design.ok() ? QColor(40, 140, 70) : QColor(200, 30, 30));
        table_->item(row, Apply)->setData(Qt::UserRole, id);
        table_->item(row, Apply)->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
        table_->item(row, Apply)->setCheckState(f == old ? Qt::Unchecked : Qt::Checked);
        ++row;
    }
    filling_ = false;
    updateTotals();
    status_->setText(tr("%1 tamanho(s) diferente(s). O custo aqui é só o volume de concreto; girar 90° conta como o "
                        "mesmo tipo.").arg(kinds.size()));
}

void SizingDialog::updateTotals() {
    int marked = 0;
    if (kind() == Footings) {
        double before = 0, after = 0;
        for (int r = 0; r < table_->rowCount(); ++r) {
            const int id = table_->item(r, Apply)->data(Qt::UserRole).toInt();
            const auto& old = document_->model().footings().at(id);
            const auto& next = standard_.at(id);
            const bool on = table_->item(r, Apply)->checkState() == Qt::Checked;
            marked += on;
            before += old.a * old.b * old.h;
            after += on ? next.a * next.b * next.h : old.a * old.b * old.h;
        }
        totals_->setText(tr("<b>Concreto das sapatas:</b> %1 m³ agora, %2 m³ com as marcadas (%3).")
                             .arg(decimal(before, 2), decimal(after, 2), changeText(before, after)));
        apply_->setEnabled(marked > 0);
        return;
    }
    // O total compara as mesmas peças: só as que atendem hoje entram no "agora".
    sizing::Consumption before, after;
    double costBefore = 0, costAfter = 0;
    int failing = 0;
    std::set<std::pair<int, int>> kinds;
    filling_ = true;
    for (int r = 0; r < table_->rowCount(); ++r) {
        const auto& member = members_[static_cast<std::size_t>(r)];
        const auto* box = qobject_cast<QComboBox*>(table_->cellWidget(r, Chosen));
        const int pick = box->currentData().toInt();
        const bool on = table_->item(r, Apply)->checkState() == Qt::Checked;
        marked += on;
        const auto& now = member.trials.front();
        const auto& next = pick >= 0 ? member.trials[static_cast<std::size_t>(pick)] : now;
        table_->item(r, NewUse)->setText(pick >= 0 ? useText(next.use) : QString("—"));
        table_->item(r, Change)->setText(pick < 0    ? QString("—")
                                         : !now.ok   ? tr("R$ %1").arg(decimal(next.use.cost(prices_.withForm(formPrice())), 0))
                                                     : changeText(now.use.cost(prices_.withForm(formPrice())), next.use.cost(prices_.withForm(formPrice()))));
        const auto& used = on ? next : now;
        kinds.insert({static_cast<int>(std::lround(used.shape.b * 1000)), static_cast<int>(std::lround(used.shape.h * 1000))});
        if (!now.ok) {
            ++failing;
            continue;
        }
        const auto add = [](sizing::Consumption& sum, const sizing::Consumption& u) {
            sum.concrete += u.concrete, sum.steel += u.steel, sum.form += u.form;
        };
        add(before, now.use), add(after, used.use);
        costBefore += now.use.cost(prices_.withForm(formPrice())), costAfter += used.use.cost(prices_.withForm(formPrice()));
    }
    filling_ = false;
    QString text = tr("<b>Agora:</b> %1 · R$ %2.  <b>Com as marcadas:</b> %3 · R$ %4 (%5), %6 seção(ões) diferente(s).")
                       .arg(useText(before), decimal(costBefore, 0), useText(after), decimal(costAfter, 0),
                            changeText(costBefore, costAfter)).arg(kinds.size());
    if (failing) text += " " + tr("Sem contar %1 peça(s) que hoje não atendem.").arg(failing);
    totals_->setText(text);
    apply_->setEnabled(marked > 0);
}

void SizingDialog::apply() {
    if (kind() == Footings) {
        std::map<int, model::Footing> chosen;
        for (int r = 0; r < table_->rowCount(); ++r)
            if (table_->item(r, Apply)->checkState() == Qt::Checked) {
                const int id = table_->item(r, Apply)->data(Qt::UserRole).toInt();
                chosen[id] = standard_.at(id);
            }
        if (!document_->putFootings(chosen)) return;
        int failing = 0;
        for (const auto& [id, f] : chosen) failing += !document_->footingDesigns().at(id).ok();
        clear();
        status_->setText(failing ? tr("<b style='color:#c81e1e'>Aplicado, mas %1 sapata(s) não atendem com os esforços "
                                      "novos.</b> Sugira de novo.").arg(failing)
                                 : tr("<b style='color:#288c46'>%1 sapata(s) alteradas, todas atendem.</b> Ctrl+Z desfaz.")
                                       .arg(chosen.size()));
        return;
    }
    std::vector<std::pair<concrete::BeamDetail, sizing::Shape>> chosen;
    for (int r = 0; r < table_->rowCount(); ++r) {
        if (table_->item(r, Apply)->checkState() != Qt::Checked) continue;
        const auto& member = members_[static_cast<std::size_t>(r)];
        const int pick = qobject_cast<QComboBox*>(table_->cellWidget(r, Chosen))->currentData().toInt();
        // Sem mudar de seção só há o que fazer se for para gravar o detalhamento; um pilar
        // que varia fica como está.
        if (pick == 0 && (member.mixed || !detail_->isChecked())) continue;
        if (pick >= 0) chosen.emplace_back(member.detail, member.trials[static_cast<std::size_t>(pick)].shape);
    }
    if (chosen.empty()) {
        status_->setText(tr("As marcadas já estão com a seção escolhida: não há o que trocar."));
        return;
    }
    const bool columns = kind() == Columns, detail = detail_->isChecked();
    if (!document_->applySections(chosen, detail)) {
        status_->setText(tr("Não foi possível aplicar ou recalcular: veja a aba Mensagens."));
        return;
    }
    // Com as seções novas os esforços mudam: diz quem deixou de atender.
    std::vector<int> failing;
    int checked = 0;
    for (const auto& [own, shape] : chosen) {
        const int id = document_->model().detailOf(own.elements.front());
        if (!id) continue;
        ++checked;
        const bool ok = columns ? document_->columnDesigns().count(id) && document_->columnDesigns().at(id).ok()
                                : document_->designs().count(id) && document_->designs().at(id).ok();
        if (!ok) failing.insert(failing.end(), own.elements.begin(), own.elements.end());
    }
    clear();
    if (!failing.empty())
        status_->setText(tr("<b style='color:#c81e1e'>Aplicado e recalculado, mas não atendem com os esforços novos: "
                            "%1.</b> Clique em Sugerir de novo.")
                             .arg(QString::fromStdString(document_->model().elementNames(failing))));
    else
        status_->setText((checked ? tr("<b style='color:#288c46'>%1 peça(s) alteradas e recalculadas; todas atendem.</b>")
                                  : tr("<b>%1 peça(s) alteradas e recalculadas.</b> Detalhe para ver se atendem."))
                             .arg(chosen.size()) + " " + tr("Ctrl+Z desfaz."));
}
}
