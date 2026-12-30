#include "ui/SteelDialog.h"

#include "core/units/Number.h"
#include "ui/PresetItems.h"
#include "ui/ResultsText.h"
#include "ui/StairDialog.h"

#include "core/drawing/CompositeSheet.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QProgressDialog>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSplitter>
#include <QTableWidget>
#include <QTextEdit>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <utility>

namespace viga::ui {
namespace {
enum Column { Piece, Profile, Length, Use, Ruling, Mass, State, kColumns };
QString text(const std::string& s) { return QString::fromStdString(s); }
QString decimal(double v, int places) { return QString::number(v, 'f', places).replace('.', ','); }
QString plain(double v) { return text(units::formatDecimal(std::round(v * 1e4) / 1e4)); }
// Ao clicar no título da coluna: números pelo valor, nomes como a pessoa lê (V2 antes de V10).
struct Cell : QTableWidgetItem {
    Cell(const QString& shown, double value) : QTableWidgetItem(shown), value(value), key(sortKey(shown)) {}
    bool operator<(const QTableWidgetItem& other) const override {
        const auto* o = dynamic_cast<const Cell*>(&other);
        return o && (value < o->value || (value == o->value && key < o->key));
    }
    double value;
    QString key;
};
}

SteelDialog::SteelDialog(Document* document, QWidget* parent) : QDialog(parent), document_(document) {
    setObjectName("steelDialog");
    setWindowTitle(tr("Barras de aço (NBR 8800)"));
    QSize size(1280, 800);
    if (const auto* display = screen()) size = size.boundedTo(display->availableGeometry().size() - QSize(40, 60));
    resize(size);
    setWindowFlag(Qt::WindowMaximizeButtonHint);

    const auto button = [this](const QString& label, const char* name, const QString& tip, const std::function<void()>& run) {
        auto* b = new QPushButton(label);
        b->setObjectName(name);
        b->setToolTip(tip);
        b->setAutoDefault(false);
        connect(b, &QPushButton::clicked, this, run);
        return b;
    };
    const auto edit = [](const char* name, const QString& tip) {
        auto* e = new QLineEdit;
        e->setObjectName(name);
        e->setMaximumWidth(110);
        e->setPlaceholderText(tr("automático"));
        e->setToolTip(tip);
        return e;
    };

    filter_ = new QComboBox;
    filter_->setObjectName("steelFilter");
    filter_->addItems({tr("Todas as barras de aço"), tr("Vigas"), tr("Pilares"), tr("Inclinadas"), tr("Só as que não atendem")});
    selected_ = new QCheckBox(tr("Só as selecionadas no desenho"));
    selected_->setObjectName("steelSelected");
    selected_->setChecked(std::any_of(document->selectedElements().begin(), document->selectedElements().end(), [&](int id) { return metal::isSteel(document->model(), id); }));
    selected_->setEnabled(selected_->isChecked());
    summary_ = new QLabel;
    summary_->setObjectName("steelSummary");
    calculate_ = button(tr("Calcular (F5)"), "steelCalculate", tr("Calcula a estrutura; as barras de aço são verificadas junto."), [this] { document_->analyze(); });
    auto* top = new QHBoxLayout;
    top->addWidget(filter_), top->addWidget(selected_), top->addSpacing(12), top->addWidget(summary_, 1), top->addWidget(calculate_);

    // Dados das marcadas.
    auto* left = new QWidget;
    auto* side = new QVBoxLayout(left);
    auto* bracing = new QGroupBox(tr("Travamento das marcadas"));
    auto* form = new QFormLayout(bracing);
    lx_ = edit("steelLx", tr("Comprimento de flambagem em torno do eixo forte, já com o K. Vazio: a distância entre os nós que seguram a barra na direção da altura dela, com o dobro nas pontas soltas."));
    ly_ = edit("steelLy", tr("Comprimento de flambagem em torno do eixo fraco e na torção, já com o K. Vazio: a distância entre os nós que seguram a barra de lado."));
    lb_ = edit("steelLb", tr("Distância entre os pontos em que a mesa comprimida está presa de lado. Vazio: a mesma medida entre nós. Digitada, o diagrama do trecho não é aproveitado (Cb = 1)."));
    form->addRow(tr("Flambagem em x, Lx (m)"), lx_);
    form->addRow(tr("Flambagem em y, Ly (m)"), ly_);
    form->addRow(tr("Travamento da mesa, Lb (m)"), lb_);
    braced_ = new QCheckBox(tr("Mesa comprimida presa em toda a extensão"));
    braced_->setObjectName("steelBraced");
    braced_->setToolTip(tr("A viga não tomba de lado. Use só se algo contínuo a prende também onde a mesa de baixo está comprimida."));
    connect(braced_, &QCheckBox::toggled, this, [this](bool on) { lb_->setEnabled(!on); });
    form->addRow(braced_);
    sheeted_ = new QCheckBox(tr("Terça com telha de aço aparafusada em cima"));
    sheeted_->setObjectName("steelSheeted");
    sheeted_->setToolTip(tr("A telha segura a mesa de cima. No vento para cima, a mesa de baixo fica comprimida: no U enrijecido de chapa dobrada, a telha ainda ajuda (fator R da NBR 14762); nos outros perfis, vale a distância entre travamentos."));
    form->addRow(sheeted_);
    auto* joint = new QGroupBox(tr("Ligação das marcadas"));
    auto* joints = new QFormLayout(joint);
    net_ = edit("steelNet", tr("Tração: quanto sobra da seção na ligação, por causa dos furos e de só parte do perfil estar presa (Ct · An / Ag). 100% se for toda soldada."));
    net_->setPlaceholderText("75");
    joints->addRow(tr("Área líquida efetiva (%)"), net_);
    centred_ = new QCheckBox(tr("Cantoneira com a força no centro"));
    centred_->setObjectName("steelCentred");
    centred_->setToolTip(tr("Desmarcado: a cantoneira está presa por uma aba só, o caso comum, e a flambagem já conta com essa excentricidade."));
    joints->addRow(centred_);
    tie_ = new QCheckBox(tr("Contravento em X: só tração"));
    tie_->setObjectName("steelTie");
    tie_->setToolTip(tr("A diagonal comprimida é esbelta e sai de cena; a tracionada leva a força das duas. Para barras em X, com as duas diagonais desenhadas."));
    joints->addRow(tie_);
    auto* slab = new QGroupBox(tr("Viga mista: a laje ajuda o aço"));
    auto* mix = mixedForm_ = new QFormLayout(slab);
    mixed_ = new QCheckBox(tr("Ligar à laje de cima com conectores"));
    mixed_->setObjectName("steelMixed");
    mixed_->setToolTip(tr("Pinos soldados na mesa de cima fazem a laje e a viga trabalharem juntas. Para viga com o momento liberado nas duas pontas e laje maciça ou com fôrma de aço."));
    mix->addRow(mixed_);
    deck_ = edit("steelDeck", tr("Altura das nervuras da fôrma de aço incorporada (steel deck), até 75 mm. Vazio: laje maciça."));
    deck_->setPlaceholderText(tr("laje maciça"));
    pitch_ = edit("steelPitch", tr("Distância entre as nervuras da fôrma: os pinos só cabem nelas."));
    alongDeck_ = new QCheckBox(tr("Nervuras paralelas à viga"));
    alongDeck_->setObjectName("steelAlongDeck");
    stud_ = new QComboBox;
    stud_->setObjectName("steelStud");
    for (int size : {16, 19, 22}) stud_->addItem(tr("%1 mm").arg(size), size);
    studs_ = edit("steelStuds", tr("Total de pinos na viga. Vazio: o menor número que atende."));
    camber_ = edit("steelCamber", tr("Curvatura para cima que a viga já traz da fábrica e desconta da flecha."));
    camber_->setPlaceholderText(tr("sem"));
    shored_ = new QCheckBox(tr("Escorada até o concreto curar"));
    shored_->setObjectName("steelShored");
    shored_->setToolTip(tr("Desmarcado: o aço sozinho segura o concreto fresco e a obra, e isso é verificado."));
    mix->addRow(tr("Nervura da fôrma de aço (mm)"), deck_), mix->addRow(tr("Entre nervuras (mm)"), pitch_), mix->addRow(alongDeck_);
    mix->addRow(tr("Conector"), stud_), mix->addRow(tr("Quantidade"), studs_), mix->addRow(tr("Contraflecha (mm)"), camber_), mix->addRow(shored_);
    const auto arrange = [this] {
        const bool on = mixed_->isChecked(), ribs = on && !deck_->text().trimmed().isEmpty();
        for (QWidget* w : std::initializer_list<QWidget*>{deck_, stud_, studs_, camber_, shored_}) mixedForm_->setRowVisible(w, on);
        mixedForm_->setRowVisible(pitch_, ribs), mixedForm_->setRowVisible(alongDeck_, ribs);
    };
    connect(mixed_, &QCheckBox::toggled, this, arrange);
    connect(deck_, &QLineEdit::textChanged, this, arrange);
    auto* rules = new QHBoxLayout;
    rules->addWidget(button(tr("Aplicar"), "steelApplyRules", tr("Grava estes dados em todas as barras marcadas na lista."), [this] { applyRules(false); }));
    rules->addWidget(button(tr("Voltar ao automático"), "steelAutoRules", tr("Apaga o que foi digitado nas marcadas."), [this] { applyRules(true); }));
    auto* section = new QGroupBox(tr("Perfil das marcadas"));
    auto* sections = new QVBoxLayout(section);
    profile_ = new QComboBox;
    profile_->setObjectName("steelProfile");
    profile_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    profile_->setMinimumContentsLength(14);
    auto* row = new QHBoxLayout;
    row->addWidget(profile_, 1);
    row->addWidget(button(tr("Trocar"), "steelSwap", tr("Põe este perfil nas marcadas e recalcula a estrutura."), [this] { swap(); }));
    sections->addLayout(row);
    sections->addWidget(new QLabel(tr("Sugerir o mais leve que atende:")));
    sections->addWidget(button(tr("Mantendo iguais as de hoje"), "steelSuggest", tr("As barras que hoje têm o mesmo perfil continuam iguais entre si. Nenhuma marcada: todas da lista. A estrutura é recalculada a cada volta."), [this] { suggest(Document::Grouping::Alike); }));
    sections->addWidget(button(tr("Um para cada barra"), "steelSuggestEach", tr("Menos aço, com mais tipos de perfil na obra."), [this] { suggest(Document::Grouping::Each); }));
    sections->addWidget(button(tr("Um só para todas"), "steelSuggestSame", tr("O perfil mais leve que serve para todas as marcadas: menos tipos na obra."), [this] { suggest(Document::Grouping::One); }));
    apply_ = button(tr("Aplicar a sugestão"), "steelApply", tr("Troca os perfis e recalcula. Ctrl+Z desfaz."), [this] { applySuggestion(); });
    apply_->setEnabled(false);
    sections->addWidget(apply_);
    side->addWidget(slab), side->addWidget(bracing), side->addWidget(joint), side->addLayout(rules), side->addWidget(section), side->addStretch(1);
    auto* scroll = new QScrollArea;
    scroll->setWidget(left);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setFixedWidth(std::clamp(left->sizeHint().width() + scroll->verticalScrollBar()->sizeHint().width() + 8, 320, 460));

    table_ = new QTableWidget(0, kColumns);
    table_->setObjectName("steelTable");
    table_->setHorizontalHeaderLabels({tr("Barra"), tr("Perfil"), tr("Comprimento (m)"), tr("Uso"), tr("O que manda"), tr("Massa (kg)"), tr("Situação")});
    table_->verticalHeader()->hide();
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setStretchLastSection(true);
    table_->horizontalHeader()->setSortIndicator(-1, Qt::AscendingOrder);  // até clicar num título, na ordem do desenho
    table_->horizontalHeaderItem(Use)->setToolTip(tr("O esforço de cálculo dividido pela resistência, na verificação mais apertada. Até 100% atende."));
    report_ = new QTextEdit;
    report_->setObjectName("steelReport");
    report_->setReadOnly(true);
    auto* right = new QSplitter(Qt::Vertical);
    view_ = new StairView;
    view_->setObjectName("steelView");
    view_->hide();
    right->addWidget(table_), right->addWidget(view_), right->addWidget(report_);
    right->setStretchFactor(0, 3), right->setStretchFactor(1, 3), right->setStretchFactor(2, 4);
    auto* body = new QHBoxLayout;
    body->addWidget(scroll), body->addWidget(right, 1);
    status_ = new QLabel;
    status_->setObjectName("steelStatus");
    status_->setWordWrap(true);
    auto* bottom = new QHBoxLayout;
    bottom->addWidget(status_, 1);
    bottom->addWidget(button(tr("Fechar"), "steelClose", {}, [this] { accept(); }));
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(top), layout->addLayout(body, 1), layout->addLayout(bottom);

    connect(filter_, &QComboBox::currentIndexChanged, this, [this] { refresh(); });
    connect(selected_, &QCheckBox::toggled, this, [this] { refresh(); });
    connect(table_, &QTableWidget::itemSelectionChanged, this, [this] {
        if (!filling_) sizing_.reset(), apply_->setEnabled(false), showCurrent();
    });
    // O modelo e os resultados avisam em separado: atualizar depois dos dois.
    connect(document_, &Document::resultsChanged, this, [this] { refresh(); }, Qt::QueuedConnection);
    connect(document_, &Document::changed, this, [this] { refresh(); }, Qt::QueuedConnection);
    refresh();
}

void SteelDialog::said(const QString& what, int tone) {
    status_->setText(tone > 0 ? "<b style='color:#288c46'>" + what + "</b>" : tone < 0 ? "<b style='color:#c81e1e'>" + what + "</b>" : what);
}

QSet<int> SteelDialog::marked() const {
    QSet<int> out;
    for (const auto& index : table_->selectionModel()->selectedRows()) out << table_->item(index.row(), Piece)->data(Qt::UserRole).toInt();
    return out;
}

void SteelDialog::refresh() {
    const bool before = std::exchange(filling_, true);
    sizing_.reset(), apply_->setEnabled(false);
    const auto& m = document_->model();
    const auto kept = marked();
    const QString profile = profile_->currentText();
    profile_->clear();
    addWithPresets(profile_, m.sections(), model::presetSections(), [](const model::Section& s) {
        return metal::profileOf(s) && (s.shape != "l" || s.dimensions[2] < 0.05);  // sem os pilares em L de concreto
    });
    if (const int at = profile_->findText(profile); at >= 0) profile_->setCurrentIndex(at);
    const auto blocked = document_->steelBlocked();
    calculate_->setVisible(!document_->solved());
    table_->setSortingEnabled(false);
    table_->setRowCount(0);
    int failing = 0, shown = 0;
    double mass = 0;
    QSet<int> chosen(document_->selectedElements());
    for (const auto& d : document_->steelDesigns()) {
        const int first = d.elements.front();
        const bool upright = m.vertical(first), level = m.level(first);
        const int kind = filter_->currentIndex();
        if ((kind == 1 && !level) || (kind == 2 && !upright) || (kind == 3 && (upright || level)) || (kind == 4 && d.ok())) continue;
        if (selected_->isChecked() && std::none_of(d.elements.begin(), d.elements.end(), [&](int id) { return chosen.contains(id); })) continue;
        ++shown, failing += !d.ok(), mass += d.mass;
        const int r = table_->rowCount();
        table_->insertRow(r);
        const auto cells = steelCells(d);
        const double values[] = {0, 0, d.length, d.verified() ? d.ratio : -1, 0, d.mass, 0};
        for (int c = 0; c < kColumns; ++c) {
            auto* item = new Cell(cells[c], values[c]);
            item->setData(Qt::UserRole, first);
            item->setToolTip(cells[c]);
            if (c == Use || c == State) item->setForeground(!d.verified() ? QColor(160, 90, 0) : d.ok() ? QColor(40, 140, 70) : QColor(200, 30, 30));
            table_->setItem(r, c, item);
        }
    }
    table_->setSortingEnabled(true);
    const auto mode = table_->selectionMode();
    table_->setSelectionMode(QAbstractItemView::MultiSelection);
    for (int r = 0; r < table_->rowCount(); ++r)
        if (kept.contains(table_->item(r, Piece)->data(Qt::UserRole).toInt())) table_->selectRow(r);
    if (marked().isEmpty() && table_->rowCount()) table_->selectRow(0);
    table_->setSelectionMode(mode);
    const auto members = metal::steelMembers(m);
    if (members.empty()) summary_->setText(tr("Nenhuma barra com material de aço no projeto."));
    else if (!blocked.empty()) summary_->setText(text(blocked));
    else summary_->setText(tr("<b>%1 barra(s)</b>, %2 kg. %3").arg(shown).arg(decimal(mass, 0), failing ? "<b style='color:#c81e1e'>" + tr("%1 não atende(m).").arg(failing) + "</b>"
                                                                                                        : "<b style='color:#288c46'>" + tr("Todas atendem.") + "</b>"));
    filling_ = before;
    showCurrent();
}

void SteelDialog::showCurrent() {
    const auto bars = marked();
    const auto rows = table_->selectionModel()->selectedRows();
    const auto* d = rows.isEmpty() ? nullptr : document_->steelAt(table_->item(rows.back().row(), Piece)->data(Qt::UserRole).toInt());
    view_->setVisible(d && d->composite);
    if (d && d->composite) view_->show(drawing::compositeDrawing(*d, false));
    if (!d) {
        report_->setHtml(metal::steelMembers(document_->model()).empty()
                             ? tr("<p>Para verificar uma barra de aço, dê a ela um material de aço (A36 ou A572 grau 50) e um perfil W, HP, U, tubo, cantoneira ou U de chapa dobrada, no painel Propriedades. "
                                  "Os perfis laminados estão no fim da lista de seções.</p>")
                             : QString());
        return;
    }
    const auto rules = metal::rulesOf(document_->model(), d->elements);
    const auto put = [](QLineEdit* e, double v) { e->setText(v > 0 ? plain(v) : QString()); };
    put(lx_, rules.lx), put(ly_, rules.ly), put(lb_, rules.lb);
    lx_->setPlaceholderText(tr("automático: %1").arg(decimal(d->lx, 2)));
    ly_->setPlaceholderText(tr("automático: %1").arg(decimal(d->ly, 2)));
    lb_->setPlaceholderText(tr("automático: %1").arg(decimal(d->lb, 2)));
    braced_->setChecked(rules.lb < 0);
    lb_->setEnabled(rules.lb >= 0);
    net_->setText(rules.net == metal::Rules{}.net ? QString() : plain(rules.net * 100));
    centred_->setChecked(rules.centred), tie_->setChecked(rules.tie), sheeted_->setChecked(rules.sheeted);
    const auto& mix = rules.composite;
    const metal::Composite usual;
    mixed_->setChecked(mix.on), alongDeck_->setChecked(mix.alongDeck), shored_->setChecked(mix.shored);
    deck_->setText(mix.deck > 0 ? plain(mix.deck * 1000) : QString()), pitch_->setText(plain((mix.on ? mix.pitch : usual.pitch) * 1000));
    studs_->setText(mix.studs > 0 ? QString::number(mix.studs) : QString()), camber_->setText(mix.camber > 0 ? plain(mix.camber * 1000) : QString());
    stud_->setCurrentIndex(std::max(0, stud_->findData(static_cast<int>(std::lround((mix.on ? mix.stud : usual.stud) * 1000)))));
    emit mixed_->toggled(mix.on);
    if (const int at = profile_->findData(d->sectionId); at >= 0) profile_->setCurrentIndex(at);
    report_->setHtml((bars.size() > 1 ? "<p><i>" + tr("%1 barras marcadas; o cálculo abaixo é o de %2.").arg(bars.size()).arg(text(d->name)) + "</i></p>" : QString()) + steelReportHtml(*d));
    if (!sizing_) said(d->ok() ? tr("%1 atende.").arg(text(d->name)) : tr("%1: %2").arg(text(d->name), text(d->verified() ? d->failures.front() : d->skipped)), d->ok() ? 1 : -1);
}

void SteelDialog::applyRules(bool automatic) {
    metal::Rules rules;
    if (!automatic) {
        for (const auto& [field, to, scale] : {std::tuple{lx_, &rules.lx, 1.0}, std::tuple{ly_, &rules.ly, 1.0}, std::tuple{lb_, &rules.lb, 1.0}, std::tuple{net_, &rules.net, 100.0}}) {
            if (field->text().trimmed().isEmpty() || (field == lb_ && braced_->isChecked())) continue;
            const auto value = units::parseDecimal(field->text().toStdString());
            if (!value || !(*value > 0)) {
                field->setFocus();
                return said(tr("\"%1\" não é uma medida válida. Deixe vazio para o automático.").arg(field->text()), -1);
            }
            *to = *value / scale;
        }
        if (braced_->isChecked()) rules.lb = -1;
        rules.centred = centred_->isChecked(), rules.tie = tie_->isChecked(), rules.sheeted = sheeted_->isChecked();
    }
    if (mixed_->isChecked()) {
        auto& mix = rules.composite;
        mix.on = true, mix.alongDeck = alongDeck_->isChecked(), mix.shored = shored_->isChecked(), mix.stud = stud_->currentData().toInt() / 1000.0;
        for (const auto& [field, to] : {std::pair{deck_, &mix.deck}, std::pair{pitch_, &mix.pitch}, std::pair{camber_, &mix.camber}}) {
            if (field->text().trimmed().isEmpty() || (field == pitch_ && deck_->text().trimmed().isEmpty())) continue;
            const auto value = units::parseDecimal(field->text().toStdString());
            if (!value || !(*value >= 0)) {
                field->setFocus();
                return said(tr("\"%1\" não é uma medida válida.").arg(field->text()), -1);
            }
            *to = *value / 1000;
        }
        if (!studs_->text().trimmed().isEmpty()) {
            bool number = false;
            mix.studs = studs_->text().trimmed().toInt(&number);
            if (!number || mix.studs < 2) {
                studs_->setFocus();
                return said(tr("A quantidade de conectores é um número inteiro, de 2 em diante. Deixe vazio para o automático."), -1);
            }
        }
    }
    const auto bars = marked();
    if (bars.isEmpty()) return said(tr("Marque na lista as barras que devem mudar."), -1);
    if (!document_->setSteelRules(bars, rules)) said(tr("Não foi possível gravar: veja a aba Mensagens."), -1);
}

void SteelDialog::swap() {
    const auto bars = marked();
    if (bars.isEmpty() || profile_->currentIndex() < 0) return said(tr("Marque na lista as barras que devem mudar."), -1);
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const bool done = document_->setSteelSection(bars, profile_->currentData().toInt());
    QGuiApplication::restoreOverrideCursor();
    if (!done) said(tr("Não foi possível trocar ou recalcular: veja a aba Mensagens."), -1);
}

void SteelDialog::suggest(Document::Grouping grouping) {
    auto bars = marked();
    if (bars.isEmpty())
        for (int r = 0; r < table_->rowCount(); ++r) bars << table_->item(r, Piece)->data(Qt::UserRole).toInt();
    if (bars.isEmpty()) return said(tr("Não há barra de aço na lista."), -1);
    QProgressDialog progress(tr("Procurando os perfis e recalculando..."), tr("Parar"), 0, 10, this);
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(400);
    auto result = document_->sizeSteel(bars, grouping, [&](int round) {
        progress.setValue(round);
        QApplication::processEvents();
        return !progress.wasCanceled();
    });
    progress.reset();
    if (!result.error.empty()) return said(text(result.error), -1);
    double before = 0, after = 0;
    int moved = 0, without = 0;
    QString rows;
    for (const auto& c : result.changes) {
        before += c.massBefore, after += c.massAfter, moved += c.before != c.after && !c.after.empty(), without += c.after.empty();
        rows += "<tr><td>" + text(document_->model().elementNames(c.elements)).toHtmlEscaped() + "</td><td>" + text(c.before).toHtmlEscaped() + "</td><td><b>" +
                (c.after.empty() ? tr("nenhum atende") : text(c.after).toHtmlEscaped()) + "</b></td><td>" + (c.after.empty() ? QString("—") : decimal(c.ratio * 100, 0) + "%") + "</td><td>" + decimal(c.massBefore, 0) + "</td><td>" +
                decimal(c.massAfter, 0) + "</td></tr>";
    }
    sizing_ = std::move(result);
    apply_->setEnabled(moved > 0);
    report_->setHtml("<h3>" + tr("Sugestão, ainda não aplicada") + "</h3><table cellspacing='0' cellpadding='4'><tr><th>" + tr("Barra") + "</th><th>" + tr("Perfil de agora") + "</th><th>" + tr("Sugerido") + "</th><th>" + tr("Uso") +
                     "</th><th>" + tr("Massa de agora (kg)") + "</th><th>" + tr("Massa sugerida (kg)") + "</th></tr>" + rows + "</table><p>" + tr("Total: %1 kg agora, %2 kg com a sugestão. Os esforços já foram recalculados com os perfis novos.").arg(decimal(before, 0), decimal(after, 0)) +
                     "</p>");
    if (without) said(tr("%1 barra(s) sem perfil do catálogo que atenda. Trave em mais pontos ou use uma seção soldada (I) maior.").arg(without), -1);
    else if (!moved) said(tr("As marcadas já estão com o perfil mais leve do catálogo que atende."), 1);
    else said(sizing_->settled ? tr("%1 barra(s) mudam. Clique em Aplicar a sugestão para gravar.").arg(moved)
                               : tr("%1 barra(s) mudam, mas nem todas atendem com os esforços recalculados: aplique e peça de novo, ou trave mais.").arg(moved), sizing_->settled ? 1 : -1);
}

void SteelDialog::applySuggestion() {
    if (!sizing_) return;
    const auto sizing = std::move(*sizing_);
    sizing_.reset(), apply_->setEnabled(false);
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const bool done = document_->applySteel(sizing);
    QGuiApplication::restoreOverrideCursor();
    if (!done) said(tr("Não foi possível aplicar ou recalcular: veja a aba Mensagens."), -1);
}
}
