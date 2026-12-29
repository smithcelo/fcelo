#include "ui/StudyDialog.h"

#include "core/units/Number.h"
#include "ui/Document.h"
#include "ui/Report.h"
#include "ui/Scroll.h"
#include "ui/SizingDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QProgressBar>
#include <QPushButton>
#include <QScreen>
#include <QTableWidget>
#include <QTabWidget>
#include <QTimer>
#include <algorithm>
#include <cmath>

namespace viga::ui {
namespace {
const char* const kPartNames[] = {"Vigas", "Pilares", "Lajes", "Fundações", "Escadas"};

StudySettings& lastSettings() {
    static StudySettings settings;
    return settings;
}
QString number(double v, int places = 0) {
    static const QLocale br(QLocale::Portuguese, QLocale::Brazil);
    return br.toString(v, 'f', places);
}
QString plain(double v) { return QString::fromStdString(units::formatDecimal(v)); }
QString change(double before, double after) {
    if (!(before > 0)) return "—";
    const double percent = 100 * (after / before - 1);
    if (std::abs(percent) < 0.05) return "0%";
    return (percent > 0 ? "+" : "−") + number(std::abs(percent), std::abs(percent) < 10 ? 1 : 0) + "%";
}
QString size(const sizing::Shape& s) { return plain(std::round(s.b * 1000) / 10) + " × " + plain(std::round(s.h * 1000) / 10); }
QString before(const StudyChange& c) { return (c.varied ? "varia, " : "") + size(c.before); }
bool changed(const StudyChange& c) { return c.alters(); }
QString after(const StudyChange& c) {
    return c.upper.b > 0 ? QString("%1; %2 acima de %3 m").arg(size(c.after), size(c.upper), number(c.above, 2)) : size(c.after);
}
QString cell(const QString& text, const char* align = "right") { return QString("<td align=\"%1\">%2</td>").arg(align, text); }

QString headlineOf(const StudyResult& r) {
    const double a = r.before.bill.total(), b = r.after.bill.total();
    if (!r.improved())
        return "O estudo não encontrou solução melhor que a de hoje: " + reais(a) + ".";
    if (!r.before.ok())
        return QString("Solução de %1. Hoje o projeto dá %2, mas com %3 verificação(ões) que não atendem: a diferença de custo "
                       "não é comparável.").arg(reais(b), reais(a)).arg(r.before.failing.size());
    return QString("%1 → %2 (%3)").arg(reais(a), reais(b), change(a, b));
}

std::vector<StackedBars::Row> partRows(const StudyResult& r) {
    std::vector<StackedBars::Row> rows;
    for (int part = 0; part < StudyBill::kParts; ++part) {
        if (r.before.bill.of(part) + r.after.bill.of(part) < 1) continue;
        const auto row = [&](const StudyPoint& p, const char* when, bool faded) {
            const auto& m = p.bill.money[static_cast<std::size_t>(part)];
            rows.push_back({QString("%1, %2").arg(kPartNames[part], when), {m[0], m[1], m[2]}, reais(p.bill.of(part)), faded, faded});
        };
        row(r.before, "hoje", true), row(r.after, "otimizado", false);
    }
    return rows;
}

QTableWidget* table(const char* name, const QStringList& titles) {
    auto* out = new QTableWidget(0, static_cast<int>(titles.size()));
    out->setObjectName(name);
    out->setHorizontalHeaderLabels(titles);
    out->verticalHeader()->hide();
    out->setEditTriggers(QAbstractItemView::NoEditTriggers);
    out->setSelectionMode(QAbstractItemView::NoSelection);
    out->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    out->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    return out;
}
void fill(QTableWidget* t, const std::vector<QStringList>& rows) {
    t->setRowCount(0);
    t->setRowCount(static_cast<int>(rows.size()));
    for (int r = 0; r < t->rowCount(); ++r)
        for (int c = 0; c < rows[static_cast<std::size_t>(r)].size(); ++c) {
            auto* item = new QTableWidgetItem(rows[static_cast<std::size_t>(r)][c]);
            item->setTextAlignment((c ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter);
            t->setItem(r, c, item);
        }
}
// A tabela inteira, sem rolagem própria: quem rola é a aba.
void grow(QTableWidget* t) {
    int height = t->horizontalHeader()->sizeHint().height() + 2 * t->frameWidth() + 2;
    for (int r = 0; r < t->rowCount(); ++r) height += t->rowHeight(r);
    t->setMinimumHeight(height), t->setMaximumHeight(height);
}

std::vector<QStringList> amountRows(const StudyResult& r) {
    const auto a = r.before.bill.sum(), b = r.after.bill.sum();
    std::vector<QStringList> out;
    const auto row = [&](const QString& name, double x, double y, int places, const QString& unit) {
        out.push_back({name, number(x, places) + " " + unit, number(y, places) + " " + unit, change(x, y)});
    };
    row("Concreto", a.concrete, b.concrete, 1, "m³");
    row("Aço", a.steel, b.steel, 0, "kg");
    row("Fôrma", a.form, b.form, 0, "m²");
    if (a.concrete > 0 && b.concrete > 0) row("Taxa de aço", a.steel / a.concrete, b.steel / b.concrete, 0, "kg/m³");
    if (r.before.gammaZ > 0) out.push_back({"γz (maior)", number(r.before.gammaZ, 3), number(r.after.gammaZ, 3), ""});
    if (r.before.drift > 0) out.push_back({"Deslocamento do vento / limite", number(100 * r.before.drift) + "%", number(100 * r.after.drift) + "%", ""});
    for (const auto& s : r.slabs)
        if (std::abs(s.before - s.after) > 1e-6)
            out.push_back({QString(s.joist ? "Altura de %1 laje(s) treliçada(s)" : "Espessura de %1 laje(s)").arg(s.count), number(100 * s.before, 0) + " cm", number(100 * s.after, 0) + " cm", change(s.before, s.after)});
    if (r.classBefore != r.classAfter) out.push_back({"Concreto da estrutura", QString("C%1").arg(r.classBefore), QString("C%1").arg(r.classAfter), ""});
    out.push_back({"Verificações que não atendem", QString::number(r.before.failing.size()), QString::number(r.after.failing.size()), ""});
    return out;
}
std::vector<QStringList> scenarioRows(const StudyResult& r) {
    std::vector<QStringList> out;
    for (const auto& s : r.scenarios)
        out.push_back({QString::fromStdString(s.name), reais(s.kept), reais(s.best), change(s.kept, s.best), QString::number(s.changes)});
    return out;
}
std::vector<QStringList> pieceRows(const StudyResult& r) {
    std::vector<QStringList> out;
    for (const auto& c : r.changes)
        out.push_back({QString::fromStdString(c.name), before(c), after(c), reais(c.costBefore), reais(c.costAfter),
                       change(c.costBefore, c.costAfter), c.column ? number(100 * c.usage) + "%" : "—"});
    return out;
}
}

QString studyHtml(const StudyResult& r, const StudySettings& s, const QString& project, int width) {
    const auto rows = [](const std::vector<QStringList>& lines) {
        QString out;
        for (const auto& line : lines) {
            out += "<tr>";
            for (int c = 0; c < line.size(); ++c) out += cell(line[c].toHtmlEscaped(), c ? "right" : "left");
            out += "</tr>";
        }
        return out;
    };
    const auto head = [](const QStringList& titles) {
        QString out = "<table border=\"1\" cellspacing=\"0\" cellpadding=\"3\" width=\"100%\"><tr>";
        for (const auto& t : titles) out += "<th>" + t + "</th>";
        return out + "</tr>";
    };
    const auto figure = [&](int i) { return QString("<p><img src=\"figura%1\" width=\"%2\"></p>").arg(i).arg(width); };
    QString out = "<h1>Estudo de custo do prédio</h1><p>" + project.toHtmlEscaped() + "</p><p style=\"font-size:14pt\"><b>" + headlineOf(r) + "</b></p>";
    for (const auto& note : r.notes) out += "<p>" + QString::fromStdString(note).toHtmlEscaped() + "</p>";
    out += QString("<p>Preços: concreto C25 a R$ %1/m³, mais R$ %2/m³ a cada 5 MPa; aço a R$ %3/kg; fôrma a R$ %4/m² nas vigas, R$ %5/m² nos pilares, R$ %6/m² nas lajes e R$ %7/m² nas fundações.</p>")
               .arg(plain(s.prices.concrete), plain(s.classStep), plain(s.prices.steel), plain(s.prices.form), plain(s.prices.forColumns().form),
                    plain(s.prices.forSlabs().form), plain(s.prices.forFootings().form));
    out += "<h2>1. Onde está o dinheiro</h2>" + figure(0) + head({"", "Hoje", "Otimizado", "Diferença"}) + rows(amountRows(r)) + "</table>";
    if (!r.after.failing.empty()) {
        out += "<h2>Ainda não atendem</h2><ul>";
        for (const auto& f : r.after.failing) out += "<li>" + QString::fromStdString(f.text).toHtmlEscaped() + "</li>";
        out += "</ul>";
    }
    out += "<h2>2. Comparações</h2>";
    if (r.classes.size() > 1) out += "<p>Classe do concreto, cada uma com as suas seções (antes da busca fina):</p>" + figure(1);
    if (r.beamKinds.size() > 1) out += "<p>Custo das vigas pelo número de seções diferentes:</p>" + figure(2);
    if (r.columnKinds.size() > 1) out += "<p>Custo dos pilares pelo número de seções diferentes:</p>" + figure(3);
    if (!r.scenarios.empty())
        out += "<p>Se os preços mudarem (vigas e pilares, com os esforços da solução): custo mantendo as seções e escolhendo de novo.</p>" +
               head({"Preço", "Mantendo", "Escolhendo de novo", "Ganho", "Peças que mudam"}) + rows(scenarioRows(r)) + "</table>";
    out += "<h2>3. Peças</h2>" + head({"Peça", "Hoje (cm)", "Otimizada (cm)", "Custo hoje", "Custo novo", "Diferença", "Aproveitamento"}) +
           rows(pieceRows(r)) + "</table>";
    out += QString("<h2>4. Como foi feito</h2><p>O prédio foi recalculado por inteiro %1 vezes, com %2 dimensionamentos de peças. A cada troca "
                   "de seções, espessuras ou concreto valem as mesmas verificações do projeto; uma solução só substitui a anterior se "
                   "nada novo reprova e o custo total cai. %3</p>")
               .arg(r.analyses).arg(r.trials)
               .arg(r.local ? "A busca terminou: nenhuma troca testada, de uma peça ou de um grupo, melhora mais a solução. Isso não prova que "
                              "seja a mais barata possível."
                            : "A busca parou antes de testar todas as trocas: com mais tempo pode melhorar.");
    out += "<p>Este estudo é gerado por programa e precisa ser conferido por um engenheiro responsável.</p>";
    return out;
}

StudyDialog::StudyDialog(Document* document, QWidget* parent) : QDialog(parent), document_(document), settings_(lastSettings()) {
    setObjectName("studyDialog");
    setWindowTitle(tr("Otimizar o custo do prédio"));
    QSize want(1240, 780);
    if (const auto* display = screen()) want = want.boundedTo(display->availableGeometry().size() - QSize(40, 60));
    resize(want);
    setWindowFlag(Qt::WindowMaximizeButtonHint);
    const auto& m = document->model();
    const auto& opening = sessionPrices(*document);
    settings_.prices = opening.prices, settings_.classStep = opening.classStep, settings_.filler = opening.filler;
    const auto ownForm = [this](double v) { return v < 0 ? settings_.prices.form : v; };

    const auto box = [](const QString& text, const char* name, bool on) {
        auto* out = new QCheckBox(text);
        out->setObjectName(name);
        out->setChecked(on);
        return out;
    };
    const auto edit = [](const char* name, const QString& text, const QString& tip) {
        auto* out = new QLineEdit(text);
        out->setObjectName(name);
        out->setMaximumWidth(90);
        out->setToolTip(tip);
        return out;
    };
    const auto kinds = [](const char* name, int now) {
        auto* out = new QComboBox;
        out->setObjectName(name);
        out->addItem(tr("Livre"), 0);
        for (int i = 1; i <= 6; ++i) out->addItem(i == 1 ? tr("1 seção") : tr("Até %1").arg(i), i);
        out->setCurrentIndex(out->findData(now));
        return out;
    };
    beams_ = box(tr("Vigas"), "studyBeams", settings_.beams);
    columns_ = box(tr("Pilares"), "studyColumns", settings_.columns);
    slabs_ = box(tr("Altura das lajes maciças e treliçadas"), "studySlabs", settings_.slabs && !m.slabs().empty());
    slabs_->setEnabled(!m.slabs().empty());
    footings_ = box(tr("Fundações acompanham"), "studyFootings", settings_.footings && !m.footings().empty());
    footings_->setEnabled(!m.footings().empty());
    footings_->setToolTip(tr("As medidas são escolhidas de novo para as cargas de cada solução."));
    beamWidth_ = box(tr("Manter a largura das vigas"), "studyBeamWidth", settings_.keepBeamWidth);
    beamWidth_->setToolTip(tr("A largura costuma vir da parede ou da arquitetura."));
    columnWidth_ = box(tr("Manter a largura dos pilares"), "studyColumnWidth", settings_.keepColumnWidth);
    stepped_ = box(tr("Pilares menores nos andares de cima"), "studyStepColumns", settings_.stepColumns);
    stepped_->setToolTip(tr("Depois da busca principal, testa seções menores a partir de cada piso, já com arranques e emendas."));
    double tallest = 0;
    int fck = 0;
    for (const bool column : {false, true})
        for (const auto& member : sizing::members(m, column, {})) {
            if (!column) tallest = std::max(tallest, member.current.h);
            fck = std::max(fck, static_cast<int>(std::lround(member.detail.params.fck / 1e6)));
        }
    // Por padrão ninguém fica mais alto que a viga mais alta de hoje: porta e janela mandam.
    maxBeam_ = edit("studyMaxBeam", tallest > 0 ? plain(std::round(tallest * 1000) / 10) : QString(),
                    tr("Limite da arquitetura (portas, janelas, pé-direito). Começa na maior altura de hoje. Vazio: até 1 m."));
    minSlab_ = edit("studyMinSlab", plain(settings_.minSlab * 100), tr("Nenhuma laje maciça fica mais fina que isto. O mínimo da norma é verificado à parte."));
    beamTypes_ = kinds("studyBeamTypes", settings_.beamTypes);
    columnTypes_ = kinds("studyColumnTypes", settings_.columnTypes);
    concrete_ = edit("studyConcrete", plain(settings_.prices.concrete), tr("Do C25, já com o lançamento."));
    step_ = edit("studyStep", plain(settings_.classStep), tr("Quanto o m³ encarece a cada 5 MPa de fck."));
    steel_ = edit("studySteel", plain(settings_.prices.steel), tr("Cortado, dobrado e montado."));
    const QString formTip = tr("Por m² de superfície, já com o reaproveitamento.");
    form_ = edit("studyForm", plain(settings_.prices.form), formTip);
    columnForm_ = edit("studyFormColumn", plain(ownForm(settings_.prices.columnForm)), formTip);
    slabForm_ = edit("studyFormSlab", plain(ownForm(settings_.prices.slabForm)), formTip);
    footingForm_ = edit("studyFormFooting", plain(ownForm(settings_.prices.footingForm)), formTip);
    filler_ = edit("studyFiller", plain(settings_.filler), tr("Enchimento das lajes treliçadas, por m³."));
    minutes_ = edit("studyMinutes", plain(settings_.refineSeconds / 60), tr("Tempo máximo da busca fina, que testa trocas uma a uma depois da busca principal. 0 desliga."));

    auto* what = new QGroupBox(tr("O que pode mudar"));
    auto* whatLayout = new QVBoxLayout(what);
    for (auto* w : {beams_, columns_, slabs_, footings_, beamWidth_, columnWidth_, stepped_}) whatLayout->addWidget(w);
    auto* limits = new QGroupBox(tr("Limites"));
    auto* limitsLayout = new QFormLayout(limits);
    limitsLayout->addRow(tr("Altura máx. das vigas (cm)"), maxBeam_);
    limitsLayout->addRow(tr("Laje mínima (cm)"), minSlab_);
    limitsLayout->addRow(tr("Seções de viga"), beamTypes_);
    limitsLayout->addRow(tr("Seções de pilar"), columnTypes_);
    auto* prices = new QGroupBox(tr("Preços (R$)"));
    auto* pricesLayout = new QFormLayout(prices);
    pricesLayout->addRow(tr("Concreto C25 (m³)"), concrete_);
    pricesLayout->addRow(tr("Cada +5 MPa (m³)"), step_);
    pricesLayout->addRow(tr("Aço (kg)"), steel_);
    pricesLayout->addRow(tr("Fôrma de viga (m²)"), form_);
    pricesLayout->addRow(tr("Fôrma de pilar (m²)"), columnForm_);
    pricesLayout->addRow(tr("Fôrma de laje (m²)"), slabForm_);
    pricesLayout->addRow(tr("Fôrma de fundação (m²)"), footingForm_);
    pricesLayout->addRow(tr("Enchimento (m³)"), filler_);
    auto* origin = new QLabel(pricesOrigin(opening));
    origin->setObjectName("studyOrigin");
    origin->setWordWrap(true);
    pricesLayout->addRow(origin);
    auto* grades = new QGroupBox(tr("Testar também o concreto"));
    auto* gradesLayout = new QGridLayout(grades);
    int place = 0;
    for (int c : {30, 35, 40, 45, 50}) {
        auto* b = box(QString("C%1").arg(c), qPrintable(QString("studyC%1").arg(c)),
                      c > fck && std::count(settings_.classes.begin(), settings_.classes.end(), c));
        b->setProperty("fck", c);
        b->setEnabled(c > fck);
        b->setToolTip(c > fck ? tr("Cada classe marcada é um estudo a mais.") : tr("O projeto já usa C%1 ou mais.").arg(fck));
        classes_.push_back(b);
        gradesLayout->addWidget(b, place / 3, place % 3), ++place;
    }
    auto* time = new QFormLayout;
    time->addRow(tr("Busca fina (min)"), minutes_);
    run_ = new QPushButton(tr("Rodar o estudo"));
    run_->setObjectName("studyRun");
    run_->setDefault(true);
    stop_ = new QPushButton(tr("Parar e usar o que achou"));
    stop_->setObjectName("studyStop");
    stop_->setAutoDefault(false);
    choices_ = new QWidget;
    auto* side = new QVBoxLayout(choices_);
    side->setContentsMargins(0, 0, 6, 0);
    for (auto* g : {what, limits, prices, grades}) side->addWidget(g);
    side->addLayout(time);
    side->addStretch(1);
    auto* left = new QVBoxLayout;
    auto* scroll = scrollable(choices_, false);
    left->addWidget(scroll, 1);
    left->addWidget(run_);
    left->addWidget(stop_);
    auto* leftBox = new QWidget;
    leftBox->setLayout(left);
    left->setContentsMargins(0, 0, 0, 0);
    leftBox->setFixedWidth(300);

    headline_ = new QLabel(tr("Escolha o que pode mudar e rode o estudo."));
    headline_->setObjectName("studyHeadline");
    headline_->setWordWrap(true);
    auto big = headline_->font();
    big.setPointSizeF(big.pointSizeF() * 1.5);
    big.setBold(true);
    headline_->setFont(big);
    status_ = new QLabel(tr("O programa troca seções, espessuras e concreto numa cópia do projeto, recalcula o prédio inteiro a cada troca e só "
                            "aceita o que atende e custa menos. O projeto só muda se você aplicar."));
    status_->setObjectName("studyStatus");
    status_->setWordWrap(true);
    bar_ = new QProgressBar;
    bar_->setRange(0, 0);
    bar_->setTextVisible(false);
    bar_->setMaximumHeight(8);

    tabs_ = new QTabWidget;
    tabs_->setObjectName("studyTabs");
    const auto page = [&](const QString& title, const std::vector<QWidget*>& items) {
        auto* content = new QWidget;
        auto* layout = new QVBoxLayout(content);
        for (auto* w : items) layout->addWidget(w);
        layout->addStretch(1);
        tabs_->addTab(scrollable(content), title);
    };
    const auto title = [](const QString& text) {
        auto* out = new QLabel("<b>" + text + "</b>");
        out->setWordWrap(true);
        return out;
    };
    parts_ = new StackedBars({tr("Concreto"), tr("Aço"), tr("Fôrma")});
    grades_ = new StackedBars({tr("Concreto"), tr("Aço"), tr("Fôrma")});
    beamKinds_ = new PointsLine, columnKinds_ = new PointsLine, history_ = new PointsLine;
    beamKinds_->setObjectName("studyBeamKinds"), columnKinds_->setObjectName("studyColumnKinds");
    for (auto* line : {beamKinds_, columnKinds_, history_}) line->setMinimumHeight(210);
    amounts_ = table("studyAmounts", {QString(), tr("Hoje"), tr("Otimizado"), tr("Diferença")});
    pieces_ = table("studyPieces", {tr("Peça"), tr("Hoje (cm)"), tr("Otimizada (cm)"), tr("Custo hoje"), tr("Custo novo"), tr("Diferença"),
                                    tr("Aproveitamento")});
    scenarios_ = table("studyScenarios", {tr("Se o preço mudar"), tr("Mantendo as seções"), tr("Escolhendo de novo"), tr("Ganho"), tr("Peças que mudam")});
    remaining_ = table("studyRemaining", {tr("Ainda não atende")});
    notes_ = new QLabel;
    notes_->setObjectName("studyNotes");
    notes_->setWordWrap(true);
    page(tr("Resumo"), {notes_, title(tr("Onde está o dinheiro")), parts_, amounts_, remaining_});
    tabs_->addTab(pieces_, tr("Peças"));
    page(tr("Comparações"), {title(tr("Classe do concreto, cada uma com as suas seções (antes da busca fina)")), grades_,
                             title(tr("Custo das vigas pelo número de seções diferentes (em laranja, a solução)")), beamKinds_,
                             title(tr("Custo dos pilares pelo número de seções diferentes (em laranja, a solução)")), columnKinds_,
                             title(tr("Preços diferentes: vale mudar as seções?")), scenarios_});
    page(tr("Andamento"), {title(tr("Melhor custo a cada recálculo do prédio")), history_});

    apply_ = new QPushButton(tr("Aplicar ao projeto"));
    apply_->setObjectName("studyApply");
    pdf_ = new QPushButton(tr("Salvar em PDF..."));
    pdf_->setObjectName("studyPdf");
    auto* close = new QPushButton(tr("Fechar"));
    for (auto* b : {apply_, pdf_, close}) b->setAutoDefault(false);
    auto* buttons = new QHBoxLayout;
    buttons->addStretch(1);
    buttons->addWidget(pdf_);
    buttons->addWidget(apply_);
    buttons->addWidget(close);
    auto* right = new QVBoxLayout;
    right->addWidget(headline_);
    right->addWidget(status_);
    right->addWidget(bar_);
    right->addWidget(tabs_, 1);
    right->addLayout(buttons);
    auto* layout = new QHBoxLayout(this);
    layout->addWidget(leftBox);
    layout->addLayout(right, 1);

    timer_ = new QTimer(this);
    timer_->setInterval(120);
    connect(timer_, &QTimer::timeout, this, [this] { poll(); });
    connect(run_, &QPushButton::clicked, this, [this] { start(); });
    connect(stop_, &QPushButton::clicked, this, [this] {
        if (shared_) shared_->stop = true;
        stop_->setEnabled(false);
    });
    connect(apply_, &QPushButton::clicked, this, [this] { apply(); });
    connect(pdf_, &QPushButton::clicked, this, [this] {
        const auto path = QFileDialog::getSaveFileName(this, tr("Salvar o estudo"), "Estudo de custo.pdf", "PDF (*.pdf)");
        if (!path.isEmpty()) savePdf(path);
    });
    connect(close, &QPushButton::clicked, this, [this] { reject(); });
    tabs_->setEnabled(false);
    remaining_->hide();
    busy(false);
}

StudyDialog::~StudyDialog() {
    if (shared_) shared_->stop = true;
    if (future_.valid()) future_.wait();
}

void StudyDialog::reject() {
    if (shared_) shared_->stop = true;
    if (future_.valid()) future_.get();
    timer_->stop();
    QDialog::reject();
}

void StudyDialog::busy(bool on) {
    choices_->setEnabled(!on);
    run_->setVisible(!on);
    stop_->setVisible(on);
    stop_->setEnabled(on);
    bar_->setVisible(on);
    apply_->setEnabled(!on && result_ && result_->improved());
    pdf_->setEnabled(!on && result_ && result_->error.empty());
}

bool StudyDialog::readSettings() {
    const auto wrong = [&](const QLineEdit* e) {
        status_->setText(tr("<b style='color:#c81e1e'>\"%1\" não é um valor válido.</b>").arg(e->text().toHtmlEscaped()));
        return false;
    };
    const auto read = [&](const QLineEdit* e, double& target, double scale, double least, double most) {
        const auto v = units::parseDecimal(e->text().toStdString());
        if (!v || *v < least || *v > most) return wrong(e);
        target = *v * scale;
        return true;
    };
    auto& s = settings_;
    if (!read(concrete_, s.prices.concrete, 1, 0, 1e5) || !read(step_, s.classStep, 1, 0, 1e4) || !read(steel_, s.prices.steel, 1, 0, 1e4) ||
        !read(form_, s.prices.form, 1, 0, 1e4) || !read(columnForm_, s.prices.columnForm, 1, 0, 1e4) ||
        !read(slabForm_, s.prices.slabForm, 1, 0, 1e4) || !read(footingForm_, s.prices.footingForm, 1, 0, 1e4) || !read(filler_, s.filler, 1, 0, 1e4) || !read(minSlab_, s.minSlab, 0.01, 7, 40) || !read(minutes_, s.refineSeconds, 60, 0, 600))
        return false;
    s.maxBeam = 0;
    if (!maxBeam_->text().trimmed().isEmpty() && !read(maxBeam_, s.maxBeam, 0.01, 25, 200)) return false;
    if (s.prices.concrete + s.prices.steel + s.prices.form <= 0) {
        status_->setText(tr("<b style='color:#c81e1e'>Informe pelo menos um preço.</b>"));
        return false;
    }
    s.beams = beams_->isChecked(), s.columns = columns_->isChecked(), s.slabs = slabs_->isChecked(), s.footings = footings_->isChecked();
    if (!s.beams && !s.columns && !s.slabs) {
        status_->setText(tr("<b style='color:#c81e1e'>Marque pelo menos vigas, pilares ou lajes.</b>"));
        return false;
    }
    s.keepBeamWidth = beamWidth_->isChecked(), s.keepColumnWidth = columnWidth_->isChecked();
    s.stepColumns = stepped_->isChecked();
    s.beamTypes = beamTypes_->currentData().toInt(), s.columnTypes = columnTypes_->currentData().toInt();
    s.classes.clear();
    for (const auto* b : classes_)
        if (b->isChecked()) s.classes.push_back(b->property("fck").toInt());
    auto& session = sessionPrices(*document_);
    session.prices = s.prices, session.classStep = s.classStep, session.filler = s.filler;
    lastSettings() = s;
    return true;
}

void StudyDialog::start() {
    if (future_.valid() || !readSettings()) return;
    result_.reset();
    tabs_->setEnabled(false);
    headline_->setText(tr("Estudando..."));
    shared_ = std::make_shared<Shared>();
    busy(true);
    future_ = std::async(std::launch::async, [project = document_->project(), settings = settings_, shared = shared_] {
        try {
            return studyCost(project, settings, [&](const std::string& stage, const StudyPoint* best) {
                const std::lock_guard hold(shared->lock);
                if (!stage.empty()) shared->stage = stage;
                if (best) shared->best = best->bill.total(), shared->failing = !best->ok();
                return !shared->stop;
            });
        } catch (const std::exception& e) {
            StudyResult out;
            out.error = std::string("O estudo parou por um erro: ") + e.what();
            return out;
        }
    });
    timer_->start();
}

void StudyDialog::poll() {
    if (!future_.valid()) return;
    if (future_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        const std::lock_guard hold(shared_->lock);
        QString text = QString::fromStdString(shared_->stage) + ".";
        if (shared_->best > 0) text += " " + tr("Melhor até agora: %1%2.").arg(reais(shared_->best), shared_->failing ? tr(", ainda com reprovações") : QString());
        if (shared_->stop) text = tr("Parando...");
        status_->setText(text);
        return;
    }
    timer_->stop();
    result_ = future_.get();
    busy(false);
    present(*result_);
}

void StudyDialog::present(const StudyResult& r) {
    if (!r.error.empty()) {
        headline_->setText(tr("Não foi possível estudar."));
        status_->setText("<b style='color:#c81e1e'>" + QString::fromStdString(r.error).toHtmlEscaped() + "</b>");
        return;
    }
    tabs_->setEnabled(true);
    headline_->setText(headlineOf(r));
    status_->setText(tr("%1 recálculos do prédio e %2 dimensionamentos em %3. %4")
                         .arg(r.analyses).arg(number(r.trials))
                         .arg(r.seconds < 90 ? tr("%1 s").arg(number(r.seconds)) : tr("%1 min").arg(number(r.seconds / 60, 1)))
                         .arg(r.stopped ? tr("Parado antes do fim: esta é a melhor solução até ali.")
                              : r.local ? tr("Nenhuma troca testada melhora mais.")
                                        : tr("O tempo da busca fina acabou: com mais tempo pode melhorar um pouco.")));
    QString notes;
    for (const auto& n : r.notes) notes += "<p style='margin:2px 0'>• " + QString::fromStdString(n).toHtmlEscaped() + "</p>";
    for (const auto& o : r.outside) notes += "<p style='margin:2px 0'>• " + tr("Fora do estudo e do custo: %1.").arg(QString::fromStdString(o).toHtmlEscaped()) + "</p>";
    notes_->setText(notes);
    parts_->setRows(partRows(r));
    fill(amounts_, amountRows(r)), grow(amounts_);
    std::vector<QStringList> failing;
    for (const auto& f : r.after.failing) failing.push_back({QString::fromStdString(f.text)});
    fill(remaining_, failing), grow(remaining_);
    remaining_->setVisible(!failing.empty());
    fill(pieces_, pieceRows(r));
    for (int i = 0; i < pieces_->rowCount(); ++i)
        if (changed(r.changes[static_cast<std::size_t>(i)])) {
            auto bold = pieces_->font();
            bold.setBold(true);
            pieces_->item(i, 2)->setFont(bold);
        }
    std::vector<StackedBars::Row> grades;
    for (const auto& c : r.classes)
        grades.push_back({QString("C%1").arg(c.fck), {c.point.bill.material(0), c.point.bill.material(1), c.point.bill.material(2)},
                          reais(c.point.bill.total()) + (c.point.ok() ? QString() : tr(" (reprova %1)").arg(c.point.failing.size())), false, false});
    grades_->setRows(grades);
    const auto curve = [](PointsLine* line, const std::vector<StudyResult::Kinds>& list, int types) {
        std::vector<std::pair<double, double>> points;
        int mark = -1;
        for (const auto& k : list) {
            if (types == 0 || k.types <= types) mark = static_cast<int>(points.size());
            points.emplace_back(k.types, k.cost);
        }
        line->setPoints(points, tr("seções diferentes"), false, mark);
    };
    curve(beamKinds_, r.beamKinds, settings_.beamTypes), curve(columnKinds_, r.columnKinds, settings_.columnTypes);
    fill(scenarios_, scenarioRows(r)), grow(scenarios_);
    std::vector<std::pair<double, double>> path;
    for (std::size_t i = 0; i < r.history.size(); ++i) path.emplace_back(static_cast<double>(i), r.history[i]);
    history_->setPoints(path, tr("recálculos do prédio"), true);
}

void StudyDialog::apply() {
    if (!result_ || !result_->improved()) return;
    if (!document_->applyStudy(result_->original, result_->model)) {
        status_->setText(tr("<b style='color:#c81e1e'>Não foi possível aplicar: o projeto mudou depois do estudo ou não calcula. Rode de novo.</b>"));
        return;
    }
    apply_->setEnabled(false);
    status_->setText(tr("<b style='color:#288c46'>Aplicado e recalculado.</b> Ctrl+Z volta ao projeto de antes."));
}

bool StudyDialog::savePdf(const QString& path) {
    if (!result_ || !result_->error.empty()) return false;
    // Os mesmos gráficos da tela, claros e maiores.
    const auto picture = [](QWidget& w, QSize size) {
        QPalette paper;
        paper.setColor(QPalette::Window, Qt::white);
        paper.setColor(QPalette::WindowText, QColor("#191919"));
        w.setPalette(paper);
        w.resize(size);
        QImage out(size * 3, QImage::Format_RGB32);
        out.fill(Qt::white);
        out.setDevicePixelRatio(3);
        w.render(&out, {}, {}, QWidget::DrawChildren);
        out.setDevicePixelRatio(1);
        return out;
    };
    StackedBars parts({tr("Concreto"), tr("Aço"), tr("Fôrma")}), grades({tr("Concreto"), tr("Aço"), tr("Fôrma")});
    parts.setRows(partRows(*result_));
    std::vector<StackedBars::Row> rows;
    for (const auto& c : result_->classes)
        rows.push_back({QString("C%1").arg(c.fck), {c.point.bill.material(0), c.point.bill.material(1), c.point.bill.material(2)}, reais(c.point.bill.total()), false, false});
    grades.setRows(rows);
    std::vector<ReportFigure> figures{{"", picture(parts, {680, parts.minimumSizeHint().height()})}, {"", picture(grades, {680, grades.minimumSizeHint().height()})}};
    for (const auto* list : {&result_->beamKinds, &result_->columnKinds}) {
        PointsLine line;
        std::vector<std::pair<double, double>> points;
        for (const auto& k : *list) points.emplace_back(k.types, k.cost);
        line.setPoints(points, tr("seções diferentes"), false);
        figures.push_back({"", picture(line, {680, 220})});
    }
    const auto name = document_->filePath().isEmpty() ? tr("Projeto sem nome") : QFileInfo(document_->filePath()).completeBaseName();
    const auto error = writePdf(path, tr("Estudo de custo"), figures, [&](int width) { return studyHtml(*result_, settings_, name, width); });
    status_->setText(error.isEmpty() ? tr("Estudo gravado em %1.").arg(path.toHtmlEscaped()) : "<b style='color:#c81e1e'>" + error.toHtmlEscaped() + "</b>");
    return error.isEmpty();
}
}
