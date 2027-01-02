#include "ui/ActionDialogs.h"

#include "core/actions/ShedWind.h"
#include "ui/WindSketch.h"

#include "core/solver/Expanded.h"
#include "core/solver/Joints.h"
#include "core/units/Number.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QTextEdit>
#include <algorithm>
#include <QUrl>
#include <QTextDocument>
#include <QVBoxLayout>

namespace viga::ui {

void offerTorsionReduction(Document* document, QWidget* parent, std::function<void()> done) {
    const auto show = [&](QMessageBox::Icon icon, const QString& text, QMessageBox::StandardButtons buttons) {
        auto* box = new QMessageBox(icon, Document::tr("Torção de compatibilidade"), text, buttons, parent);
        box->setObjectName("torsionReduction");
        box->setAttribute(Qt::WA_DeleteOnClose);
        return box;
    };
    const auto percent = [](double v) { return QString::number(100 * v, 'f', 0); };
    const double current = document->analysisOptions().torsionStiffness;
    if (!document->model().spatial())
        return show(QMessageBox::Information, Document::tr("A torção só entra no cálculo de estruturas 3D."), QMessageBox::Ok)->open();
    if (current <= solver::kNeglectedTorsion)
        return show(QMessageBox::Information,
                    Document::tr("A torção já está desprezada (%1% da rigidez). Para mudar o valor, use Analisar > Rigidez à "
                                 "torção.").arg(percent(current)), QMessageBox::Ok)->open();
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const auto trial = solver::tryWithoutTorsion(document->model(), document->analysisOptions());
    QGuiApplication::restoreOverrideCursor();
    if (!trial.ok())
        return show(QMessageBox::Warning,
                    Document::tr("Sem torção a estrutura não calcula: %1 Nada foi mudado.")
                        .arg(QString::fromStdString(trial.errors.front())), QMessageBox::Ok)->open();
    if (!trial.compatible()) {
        const QString names = QString::fromStdString(document->model().elementNames(trial.needed));
        const QString why = Document::tr("Estas vigas dependem da torção para o equilíbrio: %1. Nelas a torção não some quando a "
                                         "rigidez cai, e precisa ser resistida pela seção.\n\nNada foi mudado. Aumente a largura "
                                         "dessas vigas ou mude o apoio do que gira.").arg(names);
        emit document->message(why);
        return show(QMessageBox::Warning, why, QMessageBox::Ok)->open();
    }
    const double change = 100 * (trial.sway - 1);
    const bool reduce = current > solver::kReducedTorsion;
    auto* box = show(QMessageBox::Question,
                     Document::tr("Nenhuma viga depende da torção para o equilíbrio: com as cargas verticais e a rigidez à "
                                  "torção quase nula, ela praticamente some.\n\n") +
                         (reduce ? Document::tr("Reduzir a 15%: representa as vigas fissuradas (NBR 6118, 14.6.6.2).\n\n")
                                 : QString()) +
                         Document::tr("Desprezar: a torção sai do dimensionamento (17.5.1.2). A norma pede vigas capazes de se "
                                      "adaptar: estribo mínimo sempre e, em trechos torcidos com até 2 alturas de "
                                      "comprimento, cortante até 70% do que esmaga a biela. Isso o programa não confere.\n\n"
                                      "Hoje: %1%. Os momentos das vigas mudam, e o maior deslocamento %2 no máximo %3%.")
                             .arg(percent(current), change >= 0 ? Document::tr("cresce") : Document::tr("cai"),
                                  QString::number(std::ceil(std::abs(change)), 'f', 0)),
                     reduce ? QMessageBox::Yes | QMessageBox::Ignore | QMessageBox::Cancel
                            : QMessageBox::Ignore | QMessageBox::Cancel);
    if (reduce) box->button(QMessageBox::Yes)->setText(Document::tr("Reduzir a 15%"));
    box->button(QMessageBox::Ignore)->setText(Document::tr("Desprezar a torção"));
    box->button(QMessageBox::Cancel)->setText(Document::tr("Cancelar"));
    box->setDefaultButton(reduce ? QMessageBox::Yes : QMessageBox::Cancel);
    QObject::connect(box, &QDialog::finished, document, [document, done](int answer) {
        if (answer != QMessageBox::Yes && answer != QMessageBox::Ignore) return;
        auto options = document->analysisOptions();
        options.torsionStiffness = answer == QMessageBox::Yes ? solver::kReducedTorsion : solver::kNeglectedTorsion;
        document->setAnalysisOptions(options);
        document->analyze();
        if (done) done();
    });
    box->open();
}
namespace {
QString plain(double v) { return QString::fromStdString(units::formatDecimal(v)); }
QString fixed(double v, int places) { return QString::number(v, 'f', places).replace('.', ','); }
std::optional<double> parse(const QLineEdit* edit) { return units::parseDecimal(edit->text().trimmed().toStdString()); }

QLabel* wrapped(const QString& text) {
    auto* label = new QLabel(text);
    label->setWordWrap(true);
    return label;
}

struct Use {
    const char* name;
    double psi0, psi1, psi2;
};
// NBR 6118:2023, tabela 11.2.
constexpr Use kUses[] = {{"Residencial", 0.5, 0.4, 0.3},
                         {"Comercial, escritório, público", 0.7, 0.6, 0.4},
                         {"Biblioteca, arquivo, oficina, garagem", 0.8, 0.7, 0.6}};
}

void fillActions(QComboBox* box, bool spatial) {
    box->clear();
    for (int i = 0; i < model::kActions; ++i) {
        const auto action = static_cast<model::Action>(i);
        if (!spatial && model::windDirection(action) > 1 && model::isWind(action)) continue;
        box->addItem(QString::fromUtf8(solver::actionName(action)), i);
    }
}

CombinationDialog::CombinationDialog(Document* document, QWidget* parent) : QDialog(parent), document_(document) {
    setObjectName("combinationDialog");
    setWindowTitle(tr("Ações e combinações"));
    const auto& options = document_->analysisOptions();
    const auto expanded = solver::expand(document_->model(), options);
    present_ = solver::actionsIn(expanded.model);
    if (expanded.errors.empty()) patterns_ = solver::patternsFor(document_->model(), expanded);

    auto* layout = new QVBoxLayout(this);
    enabled_ = new QCheckBox(tr("Dimensionar pelas combinações da norma (NBR 8681 e NBR 6118)"));
    enabled_->setObjectName("combinationsEnabled");
    enabled_->setChecked(options.combinations.enabled);
    layout->addWidget(enabled_);
    layout->addWidget(wrapped(tr("Vigas, pilares e lajes são dimensionados pela pior combinação. Desligado, todas as "
                                 "cargas atuam juntas e o γf é o de cada detalhamento.")));
    alternate_ = new QCheckBox(tr("Alternar a sobrecarga entre os vãos (NBR 6118, 14.6.6.3)"));
    alternate_->setObjectName("combinationsAlternate");
    alternate_->setChecked(options.combinations.alternate);
    alternate_->setToolTip(tr("Acrescenta combinações com a sobrecarga em vãos alternados e em vãos vizinhos. A norma "
                              "dispensa quando ela é de até 5 kN/m² e no máximo metade da carga total."));
    layout->addWidget(alternate_);
    use_ = new QComboBox;
    use_->setObjectName("combinationUse");
    for (const auto& use : kUses) use_->addItem(QString::fromUtf8(use.name));
    use_->addItem(tr("Personalizado"));
    auto* useRow = new QFormLayout;
    useRow->addRow(tr("Uso do prédio"), use_);
    layout->addLayout(useRow);

    auto* grid = new QGridLayout;
    const auto field = [&](int line, int column, const char* name, double solver::CombinationOptions::* member) {
        auto* edit = new QLineEdit(plain(options.combinations.*member));
        edit->setObjectName(name);
        edit->setMaximumWidth(70);
        grid->addWidget(edit, line, column);
        fields_.emplace_back(edit, member);
        connect(edit, &QLineEdit::textEdited, this, [this] { refresh(); });
    };
    const QStringList heads{QString(), tr("γ"), tr("γ favorável"), "ψ0", "ψ1", "ψ2"};
    for (int i = 0; i < heads.size(); ++i) grid->addWidget(new QLabel(heads[i]), 0, i);
    grid->addWidget(new QLabel(tr("Permanente (G)")), 1, 0);
    field(1, 1, "gammaG", &solver::CombinationOptions::gammaG);
    field(1, 2, "gammaGFavourable", &solver::CombinationOptions::gammaGFavourable);
    grid->addWidget(new QLabel(tr("Acidental (Q)")), 2, 0);
    field(2, 1, "gammaQ", &solver::CombinationOptions::gammaQ);
    field(2, 3, "psi0", &solver::CombinationOptions::psi0);
    field(2, 4, "psi1", &solver::CombinationOptions::psi1);
    field(2, 5, "psi2", &solver::CombinationOptions::psi2);
    grid->addWidget(new QLabel(tr("Vento (W)")), 3, 0);
    field(3, 1, "gammaW", &solver::CombinationOptions::gammaW);
    field(3, 3, "psi0Wind", &solver::CombinationOptions::psi0Wind);
    field(3, 4, "psi1Wind", &solver::CombinationOptions::psi1Wind);
    field(3, 5, "psi2Wind", &solver::CombinationOptions::psi2Wind);
    grid->setColumnStretch(6, 1);
    layout->addLayout(grid);

    table_ = new QTableWidget(0, 2);
    table_->setObjectName("combinationTable");
    table_->setHorizontalHeaderLabels({tr("Combinação"), tr("Soma")});
    table_->horizontalHeader()->setStretchLastSection(true);
    table_->verticalHeader()->hide();
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setColumnWidth(0, 190);
    layout->addWidget(table_, 1);
    error_ = new QLabel;
    error_->setObjectName("combinationError");
    error_->setWordWrap(true);
    layout->addWidget(error_);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("Cancelar"));
    connect(buttons, &QDialogButtonBox::accepted, this, &CombinationDialog::apply);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
    connect(enabled_, &QCheckBox::toggled, this, [this] { refresh(); });
    connect(alternate_, &QCheckBox::toggled, this, [this] { refresh(); });
    connect(use_, &QComboBox::activated, this, [this](int index) { chooseUse(index); });
    resize(560, 620);
    refresh();
}

void CombinationDialog::chooseUse(int index) {
    if (index < static_cast<int>(std::size(kUses))) {
        const Use& use = kUses[index];
        for (const auto& [edit, member] : fields_) {
            if (member == &solver::CombinationOptions::psi0) edit->setText(plain(use.psi0));
            if (member == &solver::CombinationOptions::psi1) edit->setText(plain(use.psi1));
            if (member == &solver::CombinationOptions::psi2) edit->setText(plain(use.psi2));
        }
    }
    refresh();
}

std::optional<solver::CombinationOptions> CombinationDialog::read(QString* problem) const {
    solver::CombinationOptions out;
    out.enabled = enabled_->isChecked();
    out.alternate = alternate_->isChecked();
    for (const auto& [edit, member] : fields_) {
        const auto value = parse(edit);
        const bool gamma = edit->objectName().startsWith("gamma");
        if (!value || *value < 0 || *value > (gamma ? 3 : 1)) {
            if (problem)
                *problem = gamma ? tr("Os coeficientes γ vão de 0 a 3.") : tr("Os fatores ψ vão de 0 a 1.");
            return std::nullopt;
        }
        out.*member = *value;
    }
    // Reduzir o que a norma pede só por engano: o mínimo desfavorável é 1.
    if (out.gammaG < 1 || out.gammaQ < 1 || out.gammaW < 1) {
        if (problem) *problem = tr("Os γ desfavoráveis não podem ser menores que 1.");
        return std::nullopt;
    }
    return out;
}

void CombinationDialog::refresh() {
    QString problem;
    const auto options = read(&problem);
    error_->setStyleSheet(options ? "" : "color: #b02020");
    table_->setRowCount(0);
    if (!options) {
        error_->setText(problem);
        return;
    }
    int use = static_cast<int>(std::size(kUses));
    for (int i = 0; i < static_cast<int>(std::size(kUses)); ++i)
        if (std::abs(options->psi0 - kUses[i].psi0) < 1e-9 && std::abs(options->psi1 - kUses[i].psi1) < 1e-9 &&
            std::abs(options->psi2 - kUses[i].psi2) < 1e-9)
            use = i;
    use_->setCurrentIndex(use);
    table_->setEnabled(options->enabled);
    alternate_->setEnabled(options->enabled);
    const auto list = solver::combinationsFor(present_, *options,
                                              options->alternate ? patterns_ : std::vector<solver::Pattern>{},
                                              document_->analysisOptions().strain);
    for (const auto& c : list) {
        const int row = table_->rowCount();
        table_->insertRow(row);
        table_->setItem(row, 0, new QTableWidgetItem(QString::fromStdString(c.name())));
        table_->setItem(row, 1, new QTableWidgetItem(QString::fromStdString(c.formula())));
    }
    QStringList names;
    for (int i = 0; i < model::kActions; ++i)
        if (present_[static_cast<std::size_t>(i)])
            names << QString::fromUtf8(solver::actionSymbol(static_cast<model::Action>(i)));
    if (document_->analysisOptions().strain.enabled) names << tr("temperatura (T)") << tr("retração (R)");
    error_->setText(names.isEmpty()
                        ? tr("Ainda não há cargas. A natureza de cada carga é escolhida ao criá-la ou no painel.")
                        : tr("%1 combinações com as ações do projeto: %2. A natureza de cada carga está no painel "
                             "da direita, em \"Natureza\".")
                              .arg(list.size())
                              .arg(names.join(", ")));
}

void CombinationDialog::apply() {
    const auto options = read(nullptr);
    if (!options) return;
    auto next = document_->analysisOptions();
    next.combinations = *options;
    const bool had = document_->solved();
    if (next != document_->analysisOptions()) {
        document_->setAnalysisOptions(next);
        if (had) document_->analyze();
    }
    accept();
}

// ---------------------------------------------------------------- vento

WindDialog::WindDialog(Document* document, QWidget* parent) : QDialog(parent), document_(document) {
    setObjectName("windDialog");
    setWindowTitle(tr("Vento (NBR 6123:2023)"));
    const auto& w = document_->windSettings();
    auto* layout = new QVBoxLayout(this);
    auto* form = form_ = new QFormLayout;
    layout->addLayout(form);
    // Abre no modo galpão se o projeto já usa, ou se tem cara de galpão e ainda não tem vento.
    const auto& loads = document_->model().loads();
    const bool blown = std::any_of(loads.begin(), loads.end(), [](const auto& item) { return model::madeByWind(item.second.origin); });
    building_ = new QComboBox;
    building_->setObjectName("windBuilding");
    building_->addItems({tr("Prédio: forças nos pisos"), tr("Galpão: pressão nas paredes e no telhado")});
    building_->setCurrentIndex(w.shed.on || (!blown && actions::looksShed(document_->model())));
    form->addRow(tr("Construção"), building_);
    const auto field = [&](const char* name, const QString& label, const QString& text, const QString& hint) {
        auto* edit = new QLineEdit(text);
        edit->setObjectName(name);
        edit->setMaximumWidth(120);
        edit->setPlaceholderText(hint);
        form->addRow(label, edit);
        connect(edit, &QLineEdit::textEdited, this, [this] { refresh(); });
        return edit;
    };
    v0_ = field("windV0", tr("Velocidade básica V0 (m/s), do mapa da norma"), plain(w.v0), {});
    category_ = new QComboBox;
    category_->setObjectName("windCategory");
    category_->addItems({tr("I: mar calmo, lagos, pântanos"), tr("II: campo aberto, fazenda sem muros"),
                         tr("III: casas baixas e esparsas, granjas"),
                         tr("IV: cidade pequena, subúrbio denso, área industrial"),
                         tr("V: centro de cidade grande, muitos prédios altos")});
    category_->setCurrentIndex(w.category - 1);
    form->addRow(tr("Terreno (rugosidade, S2)"), category_);
    s3_ = new QComboBox;
    s3_->setObjectName("windS3");
    for (const auto& [text, value] :
         {std::pair{tr("Hospital, bombeiros, controle, risco químico (1,11)"), 1.11},
          std::pair{tr("Mais de 300 pessoas, creche, escola (1,06)"), 1.06},
          std::pair{tr("Residência, hotel, comércio, indústria (1,00)"), 1.0},
          std::pair{tr("Sem ocupação humana: depósito, silo (0,95)"), 0.95},
          std::pair{tr("Temporária ou em construção (0,83)"), 0.83}}) {
        s3_->addItem(text, value);
        if (std::abs(value - w.s3) < 1e-9) s3_->setCurrentIndex(s3_->count() - 1);
    }
    form->addRow(tr("Uso do prédio (S3)"), s3_);
    s1_ = field("windS1", tr("Relevo, S1 (1 em terreno plano)"), plain(w.s1), {});
    dragX_ = field("windDragX", tr("Coeficiente Ca, vento em X"), w.drag[0] > 0 ? plain(w.drag[0]) : QString(),
                   tr("automático"));
    const bool flat = !document_->model().spatial() && document_->model().planar();
    dragY_ = field("windDragY", tr("Coeficiente Ca, vento em Y"), w.drag[1] > 0 ? plain(w.drag[1]) : QString(),
                   tr("automático"));
    form->setRowVisible(dragY_, !flat);
    for (auto* edit : {dragX_, dragY_})
        edit->setToolTip(tr("Vazio: soma dos coeficientes de forma das duas fachadas (tabela da norma). Se preferir o "
                            "gráfico de Ca da Figura 4, digite o valor lido."));
    influence_ = field("windInfluence", tr("Faixa de fachada no pórtico (m)"), plain(w.influence), {});
    facade_ = field("windFacade", tr("Largura total da fachada (m)"), w.facade > 0 ? plain(w.facade) : QString(),
                    tr("igual à faixa"));
    form->setRowVisible(influence_, flat);
    form->setRowVisible(facade_, flat);
    openings_ = new QComboBox;
    openings_->setObjectName("windOpenings");
    openings_->addItems({tr("Nas quatro faces, parecidas (0 ou −0,3)"), tr("Só nas faces −X e +X (+0,2 ou −0,3)"), tr("Só nas faces −Y e +Y (+0,2 ou −0,3)"),
                         tr("Uma bem maior que as outras (portão)"), tr("Nenhuma: fechado, com vidro fixo (0 ou −0,2)"), tr("Digitar a pressão interna")});
    openings_->setCurrentIndex(static_cast<int>(w.shed.openings));
    openings_->setToolTip(tr("Definem a pressão do vento dentro do galpão, que soma com a de fora."));
    form->addRow(tr("Aberturas"), openings_);
    face_ = new QComboBox;
    face_->setObjectName("windFace");
    face_->addItems({tr("no lado −X"), tr("no lado +X"), tr("no lado −Y"), tr("no lado +Y")});
    face_->setCurrentIndex(w.shed.face);
    form->addRow(tr("O portão fica"), face_);
    ratio_ = field("windRatio", tr("Área do portão ÷ a das outras aberturas"), plain(w.shed.ratio), {});
    ratio_->setToolTip(tr("6 ou mais dá a maior pressão interna. O caso com o portão fechado também entra."));
    insideHigh_ = field("windInsideHigh", tr("cpi maior"), plain(w.shed.given[0]), {});
    insideLow_ = field("windInsideLow", tr("cpi menor"), plain(w.shed.given[1]), {});
    below_ = field("windBelow", tr("Parede abaixo do desenho (m)"), plain(w.shed.below), {});
    below_->setToolTip(tr("Se os pilares não foram desenhados: do chão até o ponto mais baixo do modelo. Conta na altura do galpão, e essa parte da parede não descarrega aqui. Negativo: o modelo começa no topo da sapata, essa distância abaixo do chão, e o trecho enterrado não recebe vento."));
    peaks_ = new QCheckBox(tr("terças das bordas com a sucção de pico"));
    peaks_->setObjectName("windPeaks");
    peaks_->setChecked(w.shed.peaks);
    peaks_->setToolTip(tr("Junto aos oitões, beirais e cumeeira a sucção é bem maior. Ela vale para as terças e as telhas, não para os pórticos."));
    form->addRow(tr("Telhado"), peaks_);
    connect(peaks_, &QCheckBox::toggled, this, [this] { refresh(); });
    auto* boxes = new QHBoxLayout;
    const char* names[] = {"+X", "−X", "+Y", "−Y"};
    for (int i = 0; i < 4; ++i) {
        auto* box = new QCheckBox(QString::fromUtf8(names[i]));
        box->setObjectName(QString("windDirection%1").arg(i));
        box->setChecked(w.directions[static_cast<std::size_t>(i)]);
        connect(box, &QCheckBox::toggled, this, [this] { refresh(); });
        boxes->addWidget(box);
        directions_[static_cast<std::size_t>(i)] = box;
    }
    boxes->addStretch(1);
    form->addRow(tr("Sentidos"), boxes);

    report_ = new QTextEdit;
    report_->setObjectName("windReport");
    report_->setReadOnly(true);
    layout->addWidget(report_, 1);
    status_ = new QLabel;
    status_->setObjectName("windStatus");
    status_->setWordWrap(true);
    layout->addWidget(status_);
    auto* create = new QPushButton(tr("Aplicar vento"));
    create->setObjectName("windApply");
    auto* clear = new QPushButton(tr("Remover vento"));
    clear->setObjectName("windRemove");
    auto* close = new QPushButton(tr("Fechar"));
    for (auto* b : {create, clear, close}) b->setAutoDefault(false);
    auto* buttons = new QHBoxLayout;
    buttons->addStretch(1);
    for (auto* b : {create, clear, close}) buttons->addWidget(b);
    layout->addLayout(buttons);
    connect(create, &QPushButton::clicked, this, [this] { apply(); });
    connect(clear, &QPushButton::clicked, this, [this] {
        status_->setText(document_->removeWind() ? tr("Vento removido.") : tr("Não há vento criado pelo programa."));
    });
    connect(close, &QPushButton::clicked, this, &QDialog::reject);
    for (auto* box : {category_, s3_, building_, openings_, face_}) connect(box, &QComboBox::currentIndexChanged, this, [this] { refresh(); });
    resize(760, 780);
    refresh();
}

std::optional<actions::WindSettings> WindDialog::read(QString* problem) const {
    actions::WindSettings out;
    out.category = category_->currentIndex() + 1;
    out.s3 = s3_->currentData().toDouble();
    const auto need = [&](const QLineEdit* edit, double& target, bool optional, const QString& name) {
        if (optional && edit->text().trimmed().isEmpty()) {
            target = 0;
            return true;
        }
        const auto value = parse(edit);
        if (!value || !(*value > 0)) {
            if (problem) *problem = tr("Valor inválido em \"%1\".").arg(name);
            return false;
        }
        target = *value;
        return true;
    };
    if (!need(v0_, out.v0, false, tr("Velocidade básica")) || !need(s1_, out.s1, false, tr("Relevo, S1")) ||
        !need(dragX_, out.drag[0], true, tr("Ca em X")) || !need(dragY_, out.drag[1], true, tr("Ca em Y")) ||
        !need(influence_, out.influence, false, tr("Faixa de fachada")) ||
        !need(facade_, out.facade, true, tr("Largura da fachada")))
        return std::nullopt;
    for (const double c : out.drag)
        if (c > 3) {
            if (problem) *problem = tr("O coeficiente Ca passa de 3: confira a leitura do gráfico.");
            return std::nullopt;
        }
    for (std::size_t i = 0; i < 4; ++i) out.directions[i] = directions_[i]->isChecked();
    out.shed = document_->windSettings().shed;
    out.shed.on = building_->currentIndex() == 1;
    if (!out.shed.on) return out;
    out.shed.openings = static_cast<actions::ShedSettings::Openings>(openings_->currentIndex());
    out.shed.face = face_->currentIndex(), out.shed.peaks = peaks_->isChecked();
    if (out.shed.openings == actions::ShedSettings::Openings::Dominant && !need(ratio_, out.shed.ratio, false, tr("Área do portão"))) return std::nullopt;
    if (out.shed.openings == actions::ShedSettings::Openings::Given) {
        const auto high = parse(insideHigh_), low = parse(insideLow_);
        if (!high || !low) {
            if (problem) *problem = tr("Valor inválido na pressão interna.");
            return std::nullopt;
        }
        out.shed.given = {*high, *low};
    }
    const auto below = parse(below_);
    if (!below || !(*below >= -10)) {
        if (problem) *problem = tr("Valor inválido em \"%1\".").arg(tr("Parede abaixo do desenho"));
        return std::nullopt;
    }
    out.shed.below = *below;
    return out;
}

void WindDialog::refresh() {
    // Só as linhas que valem para o tipo escolhido.
    using Openings = actions::ShedSettings::Openings;
    const bool shed = building_->currentIndex() == 1, flat = !document_->model().spatial() && document_->model().planar();
    const auto openings = static_cast<Openings>(openings_->currentIndex());
    form_->setRowVisible(dragX_, !shed), form_->setRowVisible(dragY_, !shed && !flat);
    form_->setRowVisible(openings_, shed), form_->setRowVisible(peaks_, shed && !flat), form_->setRowVisible(below_, shed && !flat);
    form_->setRowVisible(face_, shed && openings == Openings::Dominant), form_->setRowVisible(ratio_, shed && openings == Openings::Dominant);
    form_->setRowVisible(insideHigh_, shed && openings == Openings::Given), form_->setRowVisible(insideLow_, shed && openings == Openings::Given);
    for (int i = 0; i < 4; ++i) directions_[static_cast<std::size_t>(i)]->setVisible(i < 2 || !flat || (shed && i == 2));
    QString problem;
    const auto settings = read(&problem);
    status_->setStyleSheet("color: #b02020");
    report_->clear();
    if (!settings) {
        status_->setText(problem);
        return;
    }
    if (shed) {
        const auto wind = actions::computeShedWind(document_->model(), *settings);
        if (!wind.errors.empty()) return status_->setText(QString::fromStdString(wind.errors.front()));
        status_->setStyleSheet({}), status_->setText({});
        report_->document()->addResource(QTextDocument::ImageResource, QUrl("galpao"), shedWindImage(wind, 680));
        report_->setHtml("<p><img src='galpao' width='680'></p>" + shedWindHtml(wind, *settings));
        return;
    }
    const auto wind = actions::computeWind(document_->model(), *settings);
    if (!wind.errors.empty()) {
        status_->setText(QString::fromStdString(wind.errors.front()));
        return;
    }
    status_->setStyleSheet({});
    status_->setText({});
    QString html;
    for (const auto& c : wind.cases) {
        html += "<p><b>" + tr("Vento em %1").arg(c.alongX ? "X" : "Y") + "</b>: " +
                tr("fachada de %1 m, prédio com %2 m na direção do vento e %3 m de altura, classe %4.")
                    .arg(fixed(c.across, 2), fixed(c.along, 2), fixed(wind.height, 2))
                    .arg(QChar(c.buildingClass)) +
                " " +
                (c.given ? tr("Ca = %1 (informado).").arg(fixed(c.coefficient, 2))
                         : tr("Coeficiente %1 = %2 a barlavento + %3 a sotavento.")
                               .arg(fixed(c.coefficient, 2), fixed(c.windward, 2), fixed(c.leeward, 2))) +
                "</p><table cellspacing='0' cellpadding='3'><tr>";
        for (const auto& head : {tr("Cota (m)"), QString("S2"), tr("Vk (m/s)"), tr("q (kN/m²)"), tr("Fachada (m²)"),
                                 tr("Força (kN)")})
            html += "<th align='left'>" + head + "</th>";
        html += "</tr>";
        for (auto level = c.levels.rbegin(); level != c.levels.rend(); ++level)
            html += QString("<tr><td>%1</td><td>%2</td><td>%3</td><td>%4</td><td>%5</td><td><b>%6</b></td></tr>")
                        .arg(fixed(level->z, 2), fixed(level->s2, 3), fixed(level->speed, 1),
                             fixed(level->pressure / 1000, 3), fixed(level->width * level->height, 2),
                             fixed(level->force / 1000, 2));
        html += "</table><p>" + tr("Total %1 kN; momento de tombamento na base %2 kN·m.")
                                    .arg(fixed(c.total / 1000, 1), fixed(c.moment / 1000, 1)) + "</p>";
    }
    for (const auto& note : wind.notes) html += "<p><i>" + QString::fromStdString(note).toHtmlEscaped() + "</i></p>";
    report_->setHtml(html);
}

void WindDialog::apply() {
    QString problem;
    const auto settings = read(&problem);
    if (!settings) {
        status_->setText(problem);
        return;
    }
    if (std::none_of(settings->directions.begin(), settings->directions.end(), [](bool b) { return b; })) {
        status_->setText(tr("Escolha pelo menos um sentido."));
        return;
    }
    if (!document_->applyWind(*settings)) {
        refresh();
        return;
    }
    status_->setText(document_->analysisOptions().combinations.enabled
                         ? settings->shed.on ? tr("Vento aplicado nas paredes e no telhado. Calcule (F5) e confira barras (Ctrl+B) e ligações (Ctrl+L).")
                                             : tr("Vento aplicado nos nós. Calcule (F5) para ver as combinações.")
                         : tr("Vento aplicado, mas as combinações estão desligadas: ligue em Ações e combinações, ou "
                              "todos os sentidos atuarão juntos."));
}

// ---------------------------------------------------------------- paredes

WallDialog::WallDialog(Document* document, QSet<int> beams, QWidget* parent)
    : QDialog(parent), document_(document), beams_(std::move(beams)) {
    setObjectName("wallDialog");
    setWindowTitle(tr("Paredes sobre vigas (NBR 6120)"));
    auto* layout = new QVBoxLayout(this);
    std::vector<int> ids(beams_.begin(), beams_.end());
    std::sort(ids.begin(), ids.end());
    const QString names = ids.size() > 12 ? tr("%1 vigas").arg(ids.size())
                                          : QString::fromStdString(document_->model().elementNames(ids));
    layout->addWidget(wrapped(tr("Vigas selecionadas: <b>%1</b>").arg(names)));
    auto* form = new QFormLayout;
    layout->addLayout(form);
    masonry_ = new QComboBox;
    masonry_->setObjectName("wallMasonry");
    for (const auto& m : actions::masonryTable())
        masonry_->addItem(tr("%1, %2 cm").arg(QString::fromUtf8(m.name), plain(m.thickness)));
    masonry_->addItem(tr("Outra (digite o peso)"));
    masonry_->setCurrentIndex(2);
    form->addRow(tr("Alvenaria"), masonry_);
    finish_ = new QComboBox;
    finish_->setObjectName("wallFinish");
    finish_->addItems({tr("sem revestimento"), tr("1 cm por face"), tr("2 cm por face")});
    finish_->setCurrentIndex(2);
    form->addRow(tr("Revestimento"), finish_);
    const auto field = [&](const char* name, const QString& label, const QString& hint) {
        auto* edit = new QLineEdit;
        edit->setObjectName(name);
        edit->setMaximumWidth(140);
        edit->setPlaceholderText(hint);
        form->addRow(label, edit);
        connect(edit, &QLineEdit::textChanged, this, [this] { refresh(); });
        return edit;
    };
    weight_ = field("wallWeight", tr("Peso da parede (kN/m²)"), {});
    height_ = field("wallHeight", tr("Altura (m)"), tr("até a viga de cima"));
    openings_ = field("wallOpenings", tr("Desconto de portas e janelas (%)"), "0");
    status_ = new QLabel;
    status_->setObjectName("wallStatus");
    status_->setWordWrap(true);
    layout->addWidget(status_);
    auto* create = new QPushButton(tr("Aplicar parede"));
    create->setObjectName("wallApply");
    auto* clear = new QPushButton(tr("Remover parede"));
    clear->setObjectName("wallRemove");
    auto* close = new QPushButton(tr("Fechar"));
    for (auto* b : {create, clear, close}) b->setAutoDefault(false);
    auto* buttons = new QHBoxLayout;
    buttons->addStretch(1);
    for (auto* b : {create, clear, close}) buttons->addWidget(b);
    layout->addLayout(buttons);
    const auto fromTable = [this] {
        const auto& all = actions::masonryTable();
        const int index = masonry_->currentIndex();
        const bool listed = index < static_cast<int>(all.size());
        finish_->setEnabled(listed);
        weight_->setReadOnly(listed);
        if (listed)
            weight_->setText(plain(all[static_cast<std::size_t>(index)]
                                       .weight[static_cast<std::size_t>(finish_->currentIndex())] / 1000));
        refresh();
    };
    for (auto* box : {masonry_, finish_}) connect(box, &QComboBox::currentIndexChanged, this, fromTable);
    connect(create, &QPushButton::clicked, this, [this] {
        QString problem;
        const auto settings = read(&problem);
        if (!settings) return refresh();
        if (document_->applyWalls(beams_, *settings)) accept();
        else refresh();
    });
    connect(clear, &QPushButton::clicked, this, [this] {
        if (document_->removeWalls(beams_)) accept();
        else status_->setText(tr("Não há parede criada pelo programa nessas vigas."));
    });
    connect(close, &QPushButton::clicked, this, &QDialog::reject);
    resize(480, sizeHint().height());
    fromTable();
}

std::optional<actions::WallSettings> WallDialog::read(QString* problem) const {
    actions::WallSettings out;
    const auto weight = parse(weight_);
    const auto optional = [](const QLineEdit* edit) {
        return edit->text().trimmed().isEmpty() ? std::optional<double>(0) : parse(edit);
    };
    const auto height = optional(height_), openings = optional(openings_);
    if (!weight || !(*weight > 0)) *problem = tr("Informe o peso da parede, em kN/m².");
    else if (!height || *height < 0) *problem = tr("Altura inválida.");
    else if (!openings || *openings < 0 || *openings >= 100) *problem = tr("O desconto vai de 0 a 99%.");
    else {
        out.weight = units::fromKilo(*weight), out.height = *height, out.openings = *openings / 100;
        // O nome que vai para a lista de materiais.
        const auto& all = actions::masonryTable();
        const auto index = static_cast<std::size_t>(masonry_->currentIndex());
        const QString name = index < all.size()
                                 ? tr("%1, %2 cm, revestimento %3").arg(QString::fromUtf8(all[index].name), plain(all[index].thickness), finish_->currentText())
                                 : tr("Alvenaria de %1 kN/m²").arg(plain(*weight));
        out.name = QString(name).replace(tr("revestimento sem revestimento"), tr("sem revestimento")).toStdString();
        return out;
    }
    return std::nullopt;
}

void WallDialog::refresh() {
    QString problem;
    const auto settings = read(&problem);
    status_->setStyleSheet("color: #b02020");
    if (!settings) {
        status_->setText(problem);
        return;
    }
    auto trial = document_->model();
    std::vector<int> ids(beams_.begin(), beams_.end());
    std::sort(ids.begin(), ids.end());
    const auto report = actions::applyWalls(trial, ids, *settings);
    if (!report.errors.empty()) {
        status_->setText(QString::fromStdString(report.errors.front()));
        return;
    }
    status_->setStyleSheet({});
    // Uma carga por viga: mostra o menor e o maior valor.
    double least = 1e30, most = 0;
    for (const auto& [id, load] : trial.loads())
        if (load.origin == model::LoadOrigin::Wall && beams_.contains(load.segments.front().element))
            least = std::min(least, -load.value), most = std::max(most, -load.value);
    const QString value = most - least < 1 ? fixed(most / 1000, 2) : fixed(least / 1000, 2) + tr(" a ") + fixed(most / 1000, 2);
    status_->setText(tr("Carga permanente de %1 kN/m; %2 kN no total. Se já houver parede do programa na viga, ela é "
                        "substituída.").arg(value, fixed(report.total / 1000, 1)));
}
}
