#include "ui/WorkDialog.h"

#include "core/drawing/Sheets.h"
#include "core/units/Number.h"
#include "core/works/Building.h"
#include "ui/PresetItems.h"
#include "ui/ResultsText.h"
#include "ui/StairDialog.h"
#include "visualization/Solids.h"

#include <QCheckBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QSplitter>
#include <QTabWidget>
#include <QTableWidget>
#include <QTextEdit>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <map>

namespace viga::ui {
namespace {
QString plain(double value) { return QString::fromStdString(units::formatDecimal(std::round(value * 1e6) / 1e6)); }
QString text(const std::string& s) { return QString::fromStdString(s); }
model::Work makeWork(model::WorkKind kind) {
    model::Work out;
    if (kind == model::WorkKind::Tank) out.data = model::Tank{};
    if (kind == model::WorkKind::Corbel) out.data = model::Corbel{};
    return out;
}
}

WorkPage::WorkPage(Document* document, model::WorkKind kind, QWidget* parent) : QWidget(parent), document_(document), kind_(kind) {
    filling_ = true;  // montando: os campos ainda não estão todos aqui
    static constexpr const char* names[] = {"wallPage", "tankPage", "corbelPage"};
    setObjectName(names[static_cast<int>(kind)]);
    const auto edit = [this](const QString& name, const QString& tip = {}) {
        auto* e = new QLineEdit;
        e->setObjectName(name);
        e->setMaximumWidth(80);
        e->setToolTip(tip);
        connect(e, &QLineEdit::editingFinished, this, [this] { preview(); });
        return e;
    };
    const auto combo = [this](const QString& name) {
        auto* c = new QComboBox;
        c->setObjectName(name);
        c->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        c->setMinimumContentsLength(14);
        connect(c, &QComboBox::currentIndexChanged, this, [this] { enable(), preview(); });
        return c;
    };
    const auto button = [this](const QString& label, const char* name, const QString& tip, const std::function<void()>& run) {
        auto* b = new QPushButton(label);
        b->setObjectName(name);
        b->setToolTip(tip);
        b->setAutoDefault(false);
        connect(b, &QPushButton::clicked, this, run);
        return b;
    };

    auto* left = new QWidget;
    auto* all = new QVBoxLayout(left);
    auto sample = makeWork(kind);
    std::map<std::string, QFormLayout*> forms;
    const auto formOf = [&](const std::string& title) {
        auto& form = forms[title];
        if (!form) {
            auto* box = new QGroupBox(text(title));
            form = new QFormLayout(box);
            all->addWidget(box);
        }
        return form;
    };
    for (const auto& field : works::fieldsOf(sample)) {
        const QString name = "work_" + text(field.key), label = text(field.label), tip = text(field.tip);
        QWidget* editor = nullptr;
        if (std::holds_alternative<bool*>(field.at)) {
            auto* box = new QCheckBox(label);
            connect(box, &QCheckBox::toggled, this, [this] { enable(), preview(); });
            editor = box;
            formOf(field.group)->addRow(box);
        } else if (!field.choices.empty()) {
            auto* box = combo(name);
            for (std::size_t i = 0; i < field.choices.size(); ++i)
                if (!field.choices[i].empty()) box->addItem(text(field.choices[i]), static_cast<int>(i));
            editor = box;
            formOf(field.group)->addRow(label, box);
        } else {
            editor = edit(name);
            formOf(field.group)->addRow(field.unit.empty() ? label : label + " (" + text(field.unit) + ")", editor);
        }
        editor->setObjectName(name);
        editor->setToolTip(tip);
        editors_.emplace_back(field, editor);
    }
    auto* steel = formOf("Concreto e aço");
    material_ = combo("work_material");
    cover_ = edit("work_cover");
    steel->insertRow(0, tr("Concreto"), material_);
    steel->insertRow(1, tr("Cobrimento (cm)"), cover_);

    auto* place = formOf("Posição no desenho");
    const bool corbel = kind == model::WorkKind::Corbel, wall = kind == model::WorkKind::Wall;
    node_ = edit("work_node", tr("Se o nó se mover, a peça vai junto. Vazio: a posição é a digitada abaixo."));
    const QString where = corbel ? tr("Do nó ao eixo do pilar, no topo do consolo.") : wall ? tr("Do nó ao começo do muro, na ponta da base, embaixo.")
                                                                                           : tr("Do nó ao canto do reservatório: eixo das paredes, por baixo do fundo.");
    dx_ = edit("work_dx", where), dy_ = edit("work_dy", where), dz_ = edit("work_dz", where);
    direction_ = combo("work_direction");
    direction_->addItems({"+X", "+Y", QString::fromUtf8("−X"), QString::fromUtf8("−Y")});
    place->addRow(tr("Nó de referência"), node_);
    place->addRow(tr("Afastamento em X (m)"), dx_);
    place->addRow(tr("Afastamento em Y (m)"), dy_);
    place->addRow(tr("Afastamento em Z (m)"), dz_);
    place->addRow(corbel ? tr("Sai do pilar para") : wall ? tr("A terra fica para") : tr("O comprimento X aponta para"), direction_);
    if (!wall) {
        deliver_ = new QCheckBox(tr("A carga vai para o prédio"));
        deliver_->setObjectName("work_toBuilding");
        deliver_->setToolTip(corbel ? tr("A força e o momento entram no pilar.") : tr("O peso e a água entram nos nós dos pilares. Só no reservatório elevado."));
        connect(deliver_, &QCheckBox::toggled, this, [this] { preview(); });
        place->addRow(deliver_);
    }
    if (corbel) place->addRow(button(tr("Pegar as medidas do pilar"), "workColumn", tr("Largura do consolo e lado do pilar, da seção do pilar no nó de referência."), [this] { takeColumn(); }));
    all->addStretch(1);
    auto* scroll = new QScrollArea;
    scroll->setWidget(left);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    // Os botões ficam sempre à vista, fora da rolagem.
    auto* side = new QWidget;
    auto* column = new QVBoxLayout(side);
    column->setContentsMargins(0, 0, 0, 0);
    column->addWidget(scroll, 1);
    column->addWidget(button(tr("Sugerir medidas"), "workSuggest", tr("As menores espessuras e larguras que atendem às cargas digitadas. Mostra a prévia; nada é gravado."), [this] { suggest(); }));
    auto* row = new QHBoxLayout;
    row->addWidget(button(tr("Criar nova"), "workCreate", tr("Grava no projeto uma peça nova com estes dados."), [this] { store(true); }));
    row->addWidget(button(tr("Aplicar à escolhida"), "workApply", tr("Muda a peça marcada na lista."), [this] { store(false); }));
    row->addWidget(button(tr("Excluir"), "workRemove", tr("Exclui as marcadas na lista."), [this] {
        QSet<int> ids;
        for (const auto& index : table_->selectionModel()->selectedRows()) ids << table_->item(index.row(), 0)->data(Qt::UserRole).toInt();
        if (ids.isEmpty()) return emit said(tr("Marque na lista o que excluir."));
        document_->removeWorks(ids);
    }));
    column->addLayout(row);
    side->setFixedWidth(std::clamp(left->sizeHint().width() + 30, 360, 460));

    table_ = new QTableWidget(0, 5);
    table_->setObjectName("workTable");
    table_->setHorizontalHeaderLabels({tr("Nome"), tr("Medidas"), tr("Concreto (m³)"), tr("Aço (kg)"), tr("Situação")});
    table_->verticalHeader()->hide();
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setStretchLastSection(true);
    connect(table_, &QTableWidget::itemSelectionChanged, this, [this] {
        if (filling_) return;
        const auto rows = table_->selectionModel()->selectedRows();
        if (!rows.isEmpty()) show(table_->item(rows.back().row(), 0)->data(Qt::UserRole).toInt());
    });
    view_ = new StairView;
    view_->setObjectName("workView");
    report_ = new QTextEdit;
    report_->setObjectName("workReport");
    report_->setReadOnly(true);
    auto* right = new QSplitter(Qt::Vertical);
    right->addWidget(table_), right->addWidget(view_), right->addWidget(report_);
    right->setStretchFactor(0, 1), right->setStretchFactor(1, 4), right->setStretchFactor(2, 3);
    auto* layout = new QHBoxLayout(this);
    layout->addWidget(side);
    layout->addWidget(right, 1);
    filling_ = false;
}

int WorkPage::count() const {
    return static_cast<int>(std::count_if(document_->model().works().begin(), document_->model().works().end(), [this](const auto& w) { return w.second.kind() == kind_; }));
}

model::Work WorkPage::blank() const {
    auto out = makeWork(kind_);
    if (!document_->selectedNodes().isEmpty()) out.node = *document_->selectedNodes().begin();
    return out;
}

QWidget* WorkPage::editorOf(const std::string& key) const {
    for (const auto& [field, editor] : editors_)
        if (field.key == key) return editor;
    return nullptr;
}

void WorkPage::load(const model::Work& original) {
    const bool before = std::exchange(filling_, true);
    auto work = original;
    const auto fields = works::fieldsOf(work);
    for (std::size_t i = 0; i < fields.size(); ++i) {
        auto* editor = editors_[i].second;
        if (const auto* flag = std::get_if<bool*>(&fields[i].at)) static_cast<QCheckBox*>(editor)->setChecked(**flag);
        else if (const auto* choice = std::get_if<int*>(&fields[i].at)) {
            auto* box = static_cast<QComboBox*>(editor);
            box->setCurrentIndex(std::max(0, box->findData(**choice)));
        } else static_cast<QLineEdit*>(editor)->setText(plain(**std::get_if<double*>(&fields[i].at) * fields[i].scale));
    }
    if (const int i = material_->findData(work.material); work.material && i >= 0) material_->setCurrentIndex(i);
    cover_->setText(plain(work.cover * 100));
    node_->setText(work.node ? QString("N%1").arg(work.node) : QString());
    dx_->setText(plain(work.dx)), dy_->setText(plain(work.dy)), dz_->setText(plain(work.dz));
    direction_->setCurrentIndex(work.direction);
    if (deliver_) deliver_->setChecked(work.toBuilding);
    filling_ = before;
    enable();
}

bool WorkPage::read(model::Work& work, bool quiet) {
    const auto wrong = [&](const QString& why, QWidget* at = nullptr) {
        if (!quiet && at) at->setFocus();
        emit said(why);
        return false;
    };
    const auto number = [&](QLineEdit* from, double scale, double& to) {
        const auto value = units::parseDecimal(from->text().toStdString());
        if (!value) return wrong(tr("\"%1\" não é um número.").arg(from->text()), from);
        to = *value / scale;
        return true;
    };
    for (const auto& field : works::fieldsOf(work)) {
        auto* editor = editorOf(field.key);
        if (const auto* flag = std::get_if<bool*>(&field.at)) **flag = static_cast<QCheckBox*>(editor)->isChecked();
        else if (const auto* choice = std::get_if<int*>(&field.at)) **choice = static_cast<QComboBox*>(editor)->currentData().toInt();
        else if (!number(static_cast<QLineEdit*>(editor), field.scale, **std::get_if<double*>(&field.at))) return false;
    }
    if (material_->currentIndex() < 0) return wrong(tr("Escolha o concreto."), material_);
    work.material = material_->currentData().toInt();
    if (!number(cover_, 100, work.cover) || !number(dx_, 1, work.dx) || !number(dy_, 1, work.dy) || !number(dz_, 1, work.dz)) return false;
    work.direction = direction_->currentIndex();
    if (deliver_) work.toBuilding = deliver_->isChecked();
    QString node = node_->text().trimmed();
    if (node.startsWith('N', Qt::CaseInsensitive)) node.remove(0, 1);
    bool ok = true;
    work.node = node.isEmpty() ? 0 : node.toInt(&ok);
    if (!ok || (work.node && !document_->model().nodes().count(work.node))) return wrong(tr("Informe um nó que existe no desenho, como N12, ou deixe vazio."), node_);
    if (const auto error = model::workError(work); !error.empty()) return wrong(text(error));
    return true;
}

void WorkPage::enable() {
    if (filling_) return;
    const auto choice = [this](const char* key) { return static_cast<QComboBox*>(editorOf(key))->currentData().toInt(); };
    const auto set = [this](std::initializer_list<const char*> keys, bool on) {
        for (const char* key : keys) editorOf(key)->setEnabled(on);
    };
    if (kind_ == model::WorkKind::Wall) set({"wallFriction"}, choice("pressure") == 1);
    if (kind_ == model::WorkKind::Corbel) set({"horizontal"}, !static_cast<QCheckBox*>(editorOf("share"))->isChecked());
    if (kind_ != model::WorkKind::Tank) return;
    const int place = choice("place");
    set({"middlePillars"}, place == 0 && choice("cells") == 2);
    set({"buried", "soil", "friction", "surcharge"}, place == 2);
    set({"groundwater", "bearing", "subgrade"}, place > 0);
    set({"lid", "lidJoined", "live"}, static_cast<QCheckBox*>(editorOf("covered"))->isChecked());
    deliver_->setEnabled(place == 0);
}

void WorkPage::preview() {
    if (filling_) return;
    auto work = makeWork(kind_);
    if (!read(work, true)) {
        view_->clear(tr("Corrija os dados à esquerda para ver o desenho."));
        report_->clear();
        return;
    }
    work.id = current_;
    const auto& m = document_->model();
    const bool stored = current_ && m.works().count(current_) && m.works().at(current_) == work;
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    auto design = document_->tryWork(work);
    QGuiApplication::restoreOverrideCursor();
    if (!current_) design.name = "nova";
    if (!design.errors.empty()) view_->clear(text(design.errors.front()));
    else view_->show(drawing::workDrawing(design, concrete::workPieces(design), document_->purchase().stock));
    const auto landing = works::landingError(m, work);
    report_->setHtml((stored ? QString() : "<p style='color:#a05a00'><b>" + tr("Prévia: ainda não gravada no projeto.") + "</b></p>") +
                     (landing.empty() ? QString() : "<p style='color:#c81e1e'>" + text(landing).toHtmlEscaped() + ".</p>") + workReportHtml(design));
    emit said(!design.ok() ? "<b style='color:#c81e1e'>" + tr("Não atende: ") + text(design.errors.empty() ? design.failures.front() : design.errors.front()).toHtmlEscaped() + "</b>"
              : stored     ? "<b style='color:#288c46'>" + tr("Atende.") + "</b>"
                           : "<b style='color:#288c46'>" + tr("Atende.") + "</b> " + tr("Prévia: clique em Criar nova ou Aplicar para gravar."));
}

void WorkPage::store(bool fresh) {
    auto work = makeWork(kind_);
    if (!read(work)) return;
    if (!fresh && !current_) return emit said(tr("Escolha na lista a peça que deve mudar, ou clique em Criar nova."));
    work.id = fresh ? 0 : current_;
    int id = 0;
    if (document_->putWork(work, &id)) show(fresh ? id : current_);
}

void WorkPage::suggest() {
    auto work = makeWork(kind_);
    // Medida que não fecha não impede a sugestão: só os dados precisam ser números.
    if (!read(work) && !model::workError(work).empty()) return;
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const bool found = document_->suggestWork(work);
    QGuiApplication::restoreOverrideCursor();
    if (!found) return emit said("<b style='color:#c81e1e'>" + tr("Nenhuma medida usual atende a estes dados. Confira o solo, as cargas e a tensão admissível.") + "</b>");
    load(work);
    preview();
}

void WorkPage::takeColumn() {
    auto work = makeWork(kind_);
    if (!read(work) && !model::workError(work).empty()) return;
    const auto& m = document_->model();
    const auto at = m.workOrigin(work);
    for (const auto& [id, e] : m.elements()) {
        const auto a = m.point3d(e.start), b = m.point3d(e.end);
        if (!m.vertical(id) || std::hypot(a.x - at.x, a.y - at.y) > 1e-3 || at.z < std::min(a.z, b.z) - 1e-3 || at.z > std::max(a.z, b.z) + 1e-3) continue;
        const auto cut = view::columnCut(m, id, at.z);
        double x0 = 1e30, x1 = -1e30, y0 = 1e30, y1 = -1e30;
        for (const auto& face : cut.faces)
            for (const auto& q : face.corners) x0 = std::min(x0, q.x), x1 = std::max(x1, q.x), y0 = std::min(y0, q.y), y1 = std::max(y1, q.y);
        if (!(x1 > x0)) break;
        const bool alongX = work.direction % 2 == 0;
        auto& corbel = std::get<model::Corbel>(work.data);
        corbel.column = alongX ? x1 - x0 : y1 - y0, corbel.width = alongX ? y1 - y0 : x1 - x0;
        corbel.plateWidth = std::min(corbel.plateWidth, corbel.width - 0.05);
        load(work);
        return preview();
    }
    emit said(tr("Não há pilar com seção definida na posição informada."));
}

void WorkPage::show(int id) {
    const auto& m = document_->model();
    const auto found = m.works().find(id);
    const bool known = found != m.works().end() && found->second.kind() == kind_;
    current_ = known ? id : 0;
    load(known ? found->second : blank());
    const bool before = std::exchange(filling_, true);
    for (int r = 0; r < table_->rowCount(); ++r)
        if (table_->item(r, 0)->data(Qt::UserRole).toInt() == current_ && !table_->item(r, 0)->isSelected()) table_->selectRow(r);
    filling_ = before;
    preview();
}

void WorkPage::refresh() {
    const bool before = std::exchange(filling_, true);
    const auto& m = document_->model();
    const QString concrete = material_->currentText();
    material_->clear();
    addConcretes(material_, m);
    if (!concrete.isEmpty())
        if (const int i = material_->findText(concrete); i >= 0) material_->setCurrentIndex(i);
    table_->setRowCount(0);
    for (const auto& d : document_->workDesigns()) {
        if (d.kind != kind_) continue;
        const int r = table_->rowCount();
        table_->insertRow(r);
        const auto cells = workCells(m, d);
        for (int c = 0; c < cells.size(); ++c) {
            auto* item = new QTableWidgetItem(cells[c]);
            item->setData(Qt::UserRole, d.id);
            if (c + 1 == cells.size()) item->setToolTip(cells[c]), item->setForeground(d.ok() ? QColor(40, 140, 70) : QColor(200, 30, 30));
            table_->setItem(r, c, item);
        }
    }
    filling_ = before;
    if (current_ && !m.works().count(current_)) current_ = 0;
    const auto first = std::find_if(m.works().begin(), m.works().end(), [this](const auto& w) { return w.second.kind() == kind_; });
    show(current_ ? current_ : first != m.works().end() ? first->first : 0);
}

WorkDialog::WorkDialog(Document* document, QWidget* parent) : QDialog(parent), document_(document) {
    setObjectName("workDialog");
    setWindowTitle(tr("Muros de arrimo, reservatórios e consolos"));
    QSize size(1340, 820);
    if (const auto* display = screen()) size = size.boundedTo(display->availableGeometry().size() - QSize(40, 60));
    resize(size);
    setWindowFlag(Qt::WindowMaximizeButtonHint);
    status_ = new QLabel;
    status_->setObjectName("workStatus");
    status_->setWordWrap(true);
    tabs_ = new QTabWidget;
    tabs_->setObjectName("workTabs");
    for (int i = 0; i < 3; ++i) {
        auto* page = pages_[static_cast<std::size_t>(i)] = new WorkPage(document, static_cast<model::WorkKind>(i));
        tabs_->addTab(page, i == 0 ? tr("Muros de arrimo") : i == 1 ? tr("Reservatórios") : tr("Consolos"));
        connect(page, &WorkPage::said, this, [this, i](const QString& what) {
            if (tabs_->currentIndex() == i) status_->setText(what);
        });
    }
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
    connect(document_, &Document::message, this, [this](const QString& what) { status_->setText(what); });
    connect(tabs_, &QTabWidget::currentChanged, this, [this] { status_->clear(), refresh(); });
    // Abre no que está selecionado no desenho.
    if (const auto& chosen = document_->selectedWorks(); !chosen.isEmpty()) {
        const int id = *chosen.begin();
        const auto kind = document_->model().works().at(id).kind();
        tabs_->setCurrentIndex(static_cast<int>(kind));
        refresh();
        page(kind)->show(id);
    } else {
        for (int i = 2; i >= 0; --i)
            if (pages_[static_cast<std::size_t>(i)]->count()) tabs_->setCurrentIndex(i);
        refresh();
    }
}

// Só a página à vista: o reservatório leva um instante para calcular.
void WorkDialog::refresh() { pages_[static_cast<std::size_t>(tabs_->currentIndex())]->refresh(); }
}
