#include "ui/UnderlayDialog.h"

#include "core/units/Number.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGuiApplication>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>
#include <numbers>

namespace viga::ui {
namespace {
QString number(double v) { return QString::fromStdString(units::formatDecimal(std::round(v * 1e4) / 1e4)); }
constexpr double kUnits[] = {0.001, 0.01, 0.1, 1};
}

UnderlayDialog::UnderlayDialog(Document* document, View3D* view, QWidget* parent) : QDialog(parent), document_(document), view_(view) {
    setObjectName("underlayDialog");
    setWindowTitle(tr("Planta de fundo"));
    auto* layout = new QVBoxLayout(this);
    auto* text = new QLabel(tr("A planta do arquiteto (DXF) fica atrás do desenho 3D, em cinza. É só referência: não entra no cálculo. "
                               "As ferramentas de desenho grudam nas pontas, nos cruzamentos e no centro dos pilares dela."));
    text->setWordWrap(true);
    layout->addWidget(text);
    plans_ = new QListWidget;
    plans_->setObjectName("underlayList");
    plans_->setMaximumHeight(90);
    layout->addWidget(plans_);
    const auto button = [](const QString& label, const char* name, const QString& tip = {}) {
        auto* b = new QPushButton(label);
        b->setObjectName(name);
        b->setAutoDefault(false);
        b->setToolTip(tip);
        return b;
    };
    auto* row = new QHBoxLayout;
    auto* fresh = button(tr("Abrir DXF..."), "underlayAdd", tr("DWG não abre direto: no programa de desenho, salve como DXF."));
    replace_ = button(tr("Trocar arquivo..."), "underlayReplace", tr("Mantém o piso, a escala e a posição: serve para uma revisão da mesma planta."));
    remove_ = button(tr("Tirar"), "underlayRemove", tr("Tira do projeto. O arquivo DXF não é apagado."));
    for (auto* b : {fresh, replace_, remove_}) row->addWidget(b);
    layout->addLayout(row);

    body_ = new QWidget;
    auto* body = new QVBoxLayout(body_);
    body->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(body_, 1);
    auto* place = new QFormLayout;
    body->addLayout(place);
    level_ = new QComboBox;
    level_->setObjectName("underlayLevel");
    level_->setEditable(true);
    level_->setInsertPolicy(QComboBox::NoInsert);
    level_->setToolTip(tr("Uma cota, em metros, ou todos os pisos: aí a planta acompanha o piso em que você trabalha."));
    place->addRow(tr("Piso"), level_);

    auto* size = new QGroupBox(tr("Escala"));
    auto* sizes = new QVBoxLayout(size);
    auto* unitRow = new QHBoxLayout;
    unit_ = new QComboBox;
    unit_->setObjectName("underlayUnit");
    unit_->addItems({tr("milímetros"), tr("centímetros"), tr("decímetros"), tr("metros"), tr("medida na planta")});
    unitRow->addWidget(new QLabel(tr("Desenhada em")));
    unitRow->addWidget(unit_, 1);
    sizes->addLayout(unitRow);
    scale_ = new QLabel;
    scale_->setObjectName("underlayScale");
    scale_->setWordWrap(true);
    sizes->addWidget(scale_);
    auto* measured = new QHBoxLayout;
    measure_ = button(tr("Clicar em dois pontos"), "underlayMeasure", tr("Escolha uma medida que você conhece, como a distância entre dois eixos."));
    distance_ = new QLineEdit;
    distance_->setObjectName("underlayDistance");
    distance_->setPlaceholderText(tr("distância real (m)"));
    applyScale_ = button(tr("Aplicar"), "underlayApplyScale");
    measured->addWidget(measure_);
    measured->addWidget(distance_, 1);
    measured->addWidget(applyScale_);
    sizes->addLayout(measured);
    body->addWidget(size);

    auto* where = new QGroupBox(tr("Posição"));
    auto* positions = new QHBoxLayout(where);
    align_ = button(tr("Clicar num ponto"), "underlayAlign", tr("Um ponto da planta que você quer levar a uma coordenada, ou a um nó que já existe."));
    x_ = new QLineEdit("0"), y_ = new QLineEdit("0");
    x_->setObjectName("underlayX"), y_->setObjectName("underlayY");
    applyPosition_ = button(tr("Levar"), "underlayApplyPosition");
    turn_ = button(tr("Girar 90°"), "underlayTurn");
    positions->addWidget(align_);
    positions->addWidget(new QLabel("X"));
    positions->addWidget(x_);
    positions->addWidget(new QLabel("Y"));
    positions->addWidget(y_);
    positions->addWidget(applyPosition_);
    positions->addWidget(turn_);
    body->addWidget(where);

    auto* group = new QGroupBox(tr("Camadas"));
    auto* groupLayout = new QVBoxLayout(group);
    auto* filterRow = new QHBoxLayout;
    filter_ = new QLineEdit;
    filter_->setObjectName("underlayFilter");
    filter_->setPlaceholderText(tr("Filtrar pelo nome"));
    filter_->setClearButtonEnabled(true);
    auto* all = button(tr("Todas"), "underlayAll", tr("Mostra as camadas da lista."));
    auto* none = button(tr("Nenhuma"), "underlayNone", tr("Esconde as camadas da lista."));
    filterRow->addWidget(filter_, 1);
    filterRow->addWidget(all);
    filterRow->addWidget(none);
    groupLayout->addLayout(filterRow);
    layers_ = new QListWidget;
    layers_->setObjectName("underlayLayers");
    groupLayout->addWidget(layers_, 1);
    body->addWidget(group, 1);

    status_ = new QLabel;
    status_->setObjectName("underlayStatus");
    status_->setWordWrap(true);
    status_->setStyleSheet("QLabel { color: #1e5fc8; }");
    layout->addWidget(status_);
    auto* close = button(tr("Fechar"), "underlayClose");
    layout->addWidget(close, 0, Qt::AlignRight);
    resize(430, 640);

    connect(fresh, &QPushButton::clicked, this, [this] { add(); });
    connect(close, &QPushButton::clicked, this, &QDialog::close);
    connect(replace_, &QPushButton::clicked, this, [this] {
        const int i = current();
        if (i < 0) return;
        const QString path = QFileDialog::getOpenFileName(this, tr("Trocar arquivo"), QString::fromStdString(document_->underlays()[static_cast<std::size_t>(i)].file),
                                                          tr("Desenho DXF (*.dxf)"));
        if (!path.isEmpty()) document_->replaceUnderlayFile(static_cast<std::size_t>(i), path);
    });
    connect(remove_, &QPushButton::clicked, this, [this] {
        if (current() >= 0) document_->removeUnderlay(static_cast<std::size_t>(current()));
    });
    connect(plans_, &QListWidget::currentRowChanged, this, [this] {
        first_.reset(), second_.reset(), anchor_.reset();
        if (!filling_) refresh();
    });
    connect(plans_, &QListWidget::itemChanged, this, [this](QListWidgetItem* item) {
        if (filling_) return;
        const bool on = item->checkState() == Qt::Checked;
        const auto row = static_cast<std::size_t>(plans_->row(item));
        QMetaObject::invokeMethod(this, [this, row, on] { document_->changeUnderlay(row, [on](auto& u) { u.shown = on; }); }, Qt::QueuedConnection);
    });
    connect(level_, &QComboBox::textActivated, this, [this](const QString& t) { setLevel(t); });
    connect(level_->lineEdit(), &QLineEdit::editingFinished, this, [this] {
        if (!filling_) setLevel(level_->currentText());
    });
    connect(unit_, &QComboBox::activated, this, [this](int index) {
        if (current() < 0 || index > 3) return refresh();
        document_->changeUnderlay(static_cast<std::size_t>(current()), [index](auto& u) { u.metres = kUnits[index]; });
        view_->canvas()->fit();
    });
    connect(measure_, &QPushButton::clicked, this, [this] { measure(); });
    connect(applyScale_, &QPushButton::clicked, this, [this] { applyScale(); });
    connect(distance_, &QLineEdit::returnPressed, this, [this] { applyScale(); });
    connect(align_, &QPushButton::clicked, this, [this] { align(); });
    connect(applyPosition_, &QPushButton::clicked, this, [this] { applyPosition(); });
    connect(turn_, &QPushButton::clicked, this, [this] {
        if (current() < 0) return;
        const auto at = anchor_;
        document_->changeUnderlay(static_cast<std::size_t>(current()), [at](auto& u) {
            u.turn(at ? drawing::PlanPoint{at->x, at->y} : u.at, std::numbers::pi / 2);
        });
        view_->canvas()->fit();
    });
    const auto every = [this](bool on) {
        if (current() < 0) return;
        std::vector<std::string> names;
        for (int i = 0; i < layers_->count(); ++i)
            if (!layers_->item(i)->isHidden()) names.push_back(layers_->item(i)->data(Qt::UserRole).toString().toStdString());
        document_->changeUnderlay(static_cast<std::size_t>(current()), [&](auto& u) {
            for (const auto& n : names) on ? void(u.hidden.erase(n)) : void(u.hidden.insert(n));
        });
    };
    connect(all, &QPushButton::clicked, this, [every] { every(true); });
    connect(none, &QPushButton::clicked, this, [every] { every(false); });
    connect(layers_, &QListWidget::itemChanged, this, [this](QListWidgetItem* item) {
        if (filling_ || current() < 0) return;
        const auto name = item->data(Qt::UserRole).toString().toStdString();
        const bool on = item->checkState() == Qt::Checked;
        const auto row = static_cast<std::size_t>(current());
        QMetaObject::invokeMethod(this, [this, row, name, on] {
            document_->changeUnderlay(row, [&](auto& u) { on ? void(u.hidden.erase(name)) : void(u.hidden.insert(name)); });
        }, Qt::QueuedConnection);
    });
    connect(filter_, &QLineEdit::textChanged, this, [this](const QString& t) {
        for (int i = 0; i < layers_->count(); ++i) layers_->item(i)->setHidden(!layers_->item(i)->text().contains(t, Qt::CaseInsensitive));
    });
    connect(document_, &Document::underlaysChanged, this, [this] { refresh(); });
    // Fechar no meio de um clique pedido não pode deixar o desenho esperando.
    connect(this, &QDialog::finished, this, [this] {
        view_->canvas()->stopPicking();
    });
    refresh();
}

int UnderlayDialog::current() const { return plans_->currentRow(); }

std::optional<double> UnderlayDialog::levelOf(const QString& text) const {
    QString t = text.trimmed();
    if (t.startsWith(tr("Cota"), Qt::CaseInsensitive)) t = t.mid(4).trimmed();
    if (t.endsWith('m')) t.chop(1);
    return units::parseDecimal(t.trimmed().toStdString());
}

bool UnderlayDialog::add(QString path) {
    if (path.isEmpty()) path = QFileDialog::getOpenFileName(this, tr("Abrir planta"), {}, tr("Desenho DXF (*.dxf)"));
    if (path.isEmpty()) return false;
    // Entra na cota em que se está trabalhando.
    auto* canvas = view_->canvas();
    const double level = canvas->show() == Canvas3D::Show::Plan ? canvas->level() : 0;
    QString why;
    const auto listen = connect(document_, &Document::message, this, [&why](const QString& t) { why = t; });
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const int index = document_->addUnderlay(path, level);
    QGuiApplication::restoreOverrideCursor();
    disconnect(listen);
    if (index < 0) {
        status_->setText(QString("<span style='color:#c81e1e'>%1</span>").arg(why.toHtmlEscaped()));
        return false;
    }
    plans_->setCurrentRow(index);
    const auto& loaded = document_->underlayPlan(static_cast<std::size_t>(index)).plan;
    canvas->setShow(Canvas3D::Show::Plan, level);
    QString told = loaded.guessed ? tr("O arquivo não diz em que unidade foi desenhado, ou diz uma impossível. Pelo tamanho, parece em %1: confira com uma medida conhecida.")
                                        .arg(QString::fromStdString(drawing::unitName(loaded.metres)))
                                  : tr("Confira a escala com uma medida conhecida antes de desenhar.");
    if (loaded.cut) told += " " + tr("O desenho é grande demais e uma parte ficou de fora: salve um DXF só com o que interessa.");
    status_->setText(told);
    return true;
}

void UnderlayDialog::setLevel(const QString& text) {
    if (current() < 0) return;
    const bool every = text == level_->itemText(0);
    const auto level = levelOf(text);
    if (!every && !level) {
        status_->setText(tr("Digite a cota do piso em metros, ou escolha todos os pisos."));
        return refresh();
    }
    const auto now = document_->underlays()[static_cast<std::size_t>(current())].level;
    if (every ? !now : now && std::abs(*now - *level) < 1e-9) return;
    document_->changeUnderlay(static_cast<std::size_t>(current()), [&](auto& u) { u.level = every ? std::nullopt : level; });
    if (!every && view_->canvas()->show() == Canvas3D::Show::Plan) view_->canvas()->setShow(Canvas3D::Show::Plan, *level);
}

void UnderlayDialog::pick(const QString& hint, std::function<void(model::Point3)> done) {
    const int i = current();
    if (i < 0) return;
    auto* canvas = view_->canvas();
    const double level = document_->underlays()[static_cast<std::size_t>(i)].level.value_or(canvas->workingLevel());
    if (canvas->show() != Canvas3D::Show::Plan || std::abs(canvas->level() - level) > 0.01) canvas->setShow(Canvas3D::Show::Plan, level);
    status_->setText(hint);
    canvas->pickPoint(level, [this, done = std::move(done)](std::optional<model::Point3> at) {
        if (at) return done(*at);
        status_->setText(tr("Cancelado."));
        refresh();
    });
}

void UnderlayDialog::measure() {
    first_.reset(), second_.reset();
    refresh();
    pick(tr("Clique no primeiro ponto da medida, na planta (Esc cancela)."), [this](model::Point3 a) {
        first_ = a;
        pick(tr("Agora o segundo ponto."), [this, a](model::Point3 b) {
            second_ = b;
            const double now = std::hypot(b.x - a.x, b.y - a.y);
            status_->setText(tr("Hoje essa medida dá %1 m. Digite a distância real e aplique.").arg(number(now)));
            refresh();
            distance_->setFocus();
        });
    });
}

std::optional<double> UnderlayDialog::read(QLineEdit* edit) {
    const auto v = units::parseDecimal(edit->text().trimmed().toStdString());
    if (!v) status_->setText(tr("Número inválido: \"%1\".").arg(edit->text()));
    return v;
}

void UnderlayDialog::applyScale() {
    if (!first_ || !second_ || current() < 0) return;
    const auto real = read(distance_);
    if (!real) return;
    const double now = std::hypot(second_->x - first_->x, second_->y - first_->y);
    if (!(*real > 0) || !(now > 1e-9)) {
        status_->setText(tr("A distância precisa ser maior que zero, entre dois pontos diferentes."));
        return;
    }
    const drawing::PlanPoint a{first_->x, first_->y}, b{second_->x, second_->y};
    document_->changeUnderlay(static_cast<std::size_t>(current()), [&](auto& u) { u.calibrate(a, b, *real); });
    first_.reset(), second_.reset(), anchor_.reset();
    distance_->clear();
    view_->canvas()->fit();
    status_->setText(tr("Escala acertada. Confira com outra medida, de preferência no outro sentido."));
    refresh();
}

void UnderlayDialog::align() {
    pick(tr("Clique no ponto da planta que você quer posicionar (Esc cancela)."), [this](model::Point3 at) {
        anchor_ = at;
        status_->setText(tr("O ponto está em X %1, Y %2. Digite para onde ele vai e clique em Levar.").arg(number(at.x), number(at.y)));
        refresh();
        x_->setFocus();
        x_->selectAll();
    });
}

void UnderlayDialog::applyPosition() {
    if (!anchor_ || current() < 0) return;
    const auto x = read(x_), y = read(y_);
    if (!x || !y) return;
    const drawing::PlanPoint from{anchor_->x, anchor_->y}, to{*x, *y};
    document_->changeUnderlay(static_cast<std::size_t>(current()), [&](auto& u) { u.moveTo(from, to); });
    anchor_ = model::Point3{*x, *y, anchor_->z};
    view_->canvas()->fit();
    status_->setText(tr("Planta no lugar. Girar 90° gira em torno desse ponto."));
}

void UnderlayDialog::refresh() {
    filling_ = true;
    const int row = std::max(current(), 0);
    const auto& all = document_->underlays();
    if (plans_->count() != static_cast<int>(all.size())) {
        plans_->clear();
        for (std::size_t i = 0; i < all.size(); ++i) {
            auto* item = new QListWidgetItem(plans_);
            item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
        }
        if (!all.empty()) plans_->setCurrentRow(std::min(row, static_cast<int>(all.size()) - 1));
    }
    for (std::size_t i = 0; i < all.size(); ++i) {
        const auto& loaded = document_->underlayPlan(i);
        const QString name = QFileInfo(QString::fromStdString(all[i].file)).fileName();
        auto* item = plans_->item(static_cast<int>(i));
        item->setText(!loaded.error.isEmpty() ? tr("%1 — %2").arg(name, loaded.error)
                      : all[i].level          ? tr("%1 — cota %2 m").arg(name, number(*all[i].level))
                                              : tr("%1 — todos os pisos").arg(name));
        item->setCheckState(all[i].shown ? Qt::Checked : Qt::Unchecked);
        item->setToolTip(QString::fromStdString(all[i].file));
    }
    const int i = current();
    body_->setEnabled(i >= 0);
    replace_->setEnabled(i >= 0), remove_->setEnabled(i >= 0);
    applyScale_->setEnabled(first_ && second_), distance_->setEnabled(first_ && second_);
    applyPosition_->setEnabled(anchor_.has_value()), x_->setEnabled(anchor_.has_value()), y_->setEnabled(anchor_.has_value());
    if (i >= 0) {
        const auto& u = all[static_cast<std::size_t>(i)];
        level_->clear();
        level_->addItem(tr("Todos os pisos"));
        for (const auto& view : document_->groupViews())
            if (view.family == Document::Family::Floor) level_->addItem(view.name);
        if (level_->count() == 1 || levelOf(level_->itemText(1)) != 0.0) level_->insertItem(1, tr("Cota 0,00 m"));
        level_->setEditText(u.level ? tr("Cota %1 m").arg(QString::number(*u.level, 'f', 2).replace('.', ',')) : level_->itemText(0));
        int unit = 4;
        for (int k = 0; k < 4; ++k)
            if (std::abs(u.metres / kUnits[k] - 1) < 1e-6) unit = k;
        unit_->setCurrentIndex(unit);
        const auto& plan = document_->underlayPlan(static_cast<std::size_t>(i)).plan;
        scale_->setText(tr("Tamanho da planta: %1 × %2 m.").arg(QString::number((plan.high[0] - plan.low[0]) * u.metres, 'f', 2).replace('.', ','),
                                                                QString::number((plan.high[1] - plan.low[1]) * u.metres, 'f', 2).replace('.', ',')));
    }
    filling_ = false;
    fillLayers();
}

void UnderlayDialog::fillLayers() {
    filling_ = true;
    const int i = current();
    std::vector<drawing::PlanLayer> used;
    if (i >= 0)
        for (const auto& layer : document_->underlayPlan(static_cast<std::size_t>(i)).plan.layers)
            if (layer.items) used.push_back(layer);
    std::sort(used.begin(), used.end(), [](const auto& a, const auto& b) { return a.name < b.name; });
    bool same = layers_->count() == static_cast<int>(used.size());
    for (int k = 0; same && k < layers_->count(); ++k)
        same = layers_->item(k)->data(Qt::UserRole).toString().toStdString() == used[static_cast<std::size_t>(k)].name;
    if (!same) {
        layers_->clear();
        for (const auto& layer : used) {
            const QString name = QString::fromStdString(layer.name);
            auto* item = new QListWidgetItem(tr("%1 (%2)").arg(name).arg(layer.items), layers_);
            item->setData(Qt::UserRole, name);
            item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
            item->setHidden(!item->text().contains(filter_->text(), Qt::CaseInsensitive));
        }
    }
    for (int k = 0; k < layers_->count(); ++k)
        layers_->item(k)->setCheckState(document_->underlays()[static_cast<std::size_t>(i)].hidden.count(used[static_cast<std::size_t>(k)].name) ? Qt::Unchecked
                                                                                                                                                 : Qt::Checked);
    filling_ = false;
}
}
