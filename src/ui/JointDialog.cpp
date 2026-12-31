#include "ui/JointDialog.h"

#include "core/drawing/JointSheet.h"
#include "core/joints/Fields.h"
#include "core/units/Number.h"
#include "ui/PresetItems.h"
#include "ui/ResultsText.h"
#include "ui/StairDialog.h"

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
#include <map>
#include <utility>

namespace viga::ui {
namespace {
QString text(const std::string& s) { return QString::fromStdString(s); }
QString plain(double value) { return text(units::formatDecimal(std::round(value * 1e6) / 1e6)); }
}

JointDialog::JointDialog(Document* document, QWidget* parent) : QDialog(parent), document_(document) {
    filling_ = true;
    setObjectName("jointDialog");
    setWindowTitle(tr("Ligações metálicas (NBR 8800)"));
    QSize size(1360, 840);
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

    summary_ = new QLabel;
    summary_->setObjectName("jointSummary");
    calculate_ = button(tr("Calcular (F5)"), "jointCalculate", tr("Calcula a estrutura: as ligações usam os esforços das combinações."), [this] { document_->analyze(); });
    auto* top = new QHBoxLayout;
    top->addWidget(button(tr("Criar as que faltam"), "jointCreateAll",
                          tr("Põe uma ligação em cada ponta de barra de aço ainda sem ela, do tipo que combina com as rótulas e os engastes do modelo, com as medidas mais leves que atendem. "
                             "Com barras selecionadas no desenho, só nelas."),
                          [this] { createAll(); }));
    top->addSpacing(12), top->addWidget(summary_, 1), top->addWidget(calculate_);

    auto* left = new QWidget;
    side_ = new QVBoxLayout(left);
    auto* where = new QGroupBox(tr("Tipo e lugar"));
    auto* place = new QFormLayout(where);
    kind_ = new QComboBox;
    kind_->setObjectName("jointKind");
    kind_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    kind_->setMinimumContentsLength(20);
    for (int k = 0; k < model::kJointKinds; ++k) kind_->addItem(joints::kindName(static_cast<model::JointKind>(k)), k);
    kind_->setCurrentIndex(static_cast<int>(model::JointKind::Tab));
    node_ = new QLineEdit, bar_ = new QLineEdit;
    node_->setObjectName("jointNode"), bar_->setObjectName("jointBar");
    node_->setMaximumWidth(90), bar_->setMaximumWidth(90);
    node_->setPlaceholderText("N12"), bar_->setPlaceholderText("V3");
    bar_->setToolTip(tr("A barra que chega: a viga, o pilar na base, um dos lados da emenda. No nó com gusset, deixe vazio para juntar todas as diagonais, ou escreva uma delas quando há diagonais em planos diferentes (parede e telhado): entram só as do plano dela."));
    place->addRow(kind_);
    place->addRow(tr("Nó"), node_), place->addRow(tr("Barra que chega"), bar_);
    side_->addWidget(where);
    connect(kind_, &QComboBox::currentIndexChanged, this, [this] {
        if (filling_) return;
        // Troca o tipo levando o que os dois têm em comum.
        model::Joint joint = current_ && document_->model().joints().count(current_) ? document_->model().joints().at(current_) : blank();
        joint.kind = static_cast<model::JointKind>(kind_->currentData().toInt());
        load(joint), preview();
    });
    for (auto* e : {node_, bar_}) connect(e, &QLineEdit::editingFinished, this, [this] { preview(); });

    auto* scroll = new QScrollArea;
    scroll->setWidget(left);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* column = new QWidget;
    auto* stack = new QVBoxLayout(column);
    stack->setContentsMargins(0, 0, 0, 0);
    stack->addWidget(scroll, 1);
    auto* propose = new QHBoxLayout;
    propose->addWidget(button(tr("Sugerir medidas"), "jointSuggest", tr("As mais leves que atendem, para o tipo escolhido. Mostra a prévia; nada é gravado."), [this] { suggest(); }), 1);
    keep_ = new QCheckBox(tr("manter o parafuso"));
    keep_->setObjectName("jointKeepBolt");
    propose->addWidget(keep_);
    stack->addLayout(propose);
    auto* row = new QHBoxLayout;
    row->addWidget(button(tr("Criar nova"), "jointCreate", tr("Grava no projeto uma ligação nova com estes dados."), [this] { store(true); }));
    row->addWidget(button(tr("Aplicar"), "jointApply", tr("Muda as ligações marcadas na lista. As medidas valem para todas; o nó e a barra continuam os de cada uma."), [this] { applyToMarked(); }));
    row->addWidget(button(tr("Excluir"), "jointRemove", tr("Exclui as marcadas na lista."), [this] {
        QSet<int> ids;
        for (const auto& index : table_->selectionModel()->selectedRows()) ids << table_->item(index.row(), 0)->data(Qt::UserRole).toInt();
        if (ids.isEmpty()) return said(tr("Marque na lista o que excluir."), -1);
        document_->removeJoints(ids);
    }));
    stack->addLayout(row);
    column->setFixedWidth(400);

    table_ = new QTableWidget(0, 6);
    table_->setObjectName("jointTable");
    table_->setHorizontalHeaderLabels({tr("Nome"), tr("Tipo"), tr("Onde"), tr("Uso"), tr("Peças"), tr("Situação")});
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
    view_->setObjectName("jointView");
    report_ = new QTextEdit;
    report_->setObjectName("jointReport");
    report_->setReadOnly(true);
    auto* right = new QSplitter(Qt::Vertical);
    right->addWidget(table_), right->addWidget(view_), right->addWidget(report_);
    right->setStretchFactor(0, 2), right->setStretchFactor(1, 4), right->setStretchFactor(2, 3);
    right->setSizes({200, 340, 230});
    auto* body = new QHBoxLayout;
    body->addWidget(column), body->addWidget(right, 1);
    status_ = new QLabel;
    status_->setObjectName("jointStatus");
    status_->setWordWrap(true);
    auto* bottom = new QHBoxLayout;
    bottom->addWidget(status_, 1), bottom->addWidget(button(tr("Fechar"), "jointClose", {}, [this] { accept(); }));
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(top), layout->addLayout(body, 1), layout->addLayout(bottom);

    connect(document_, &Document::changed, this, [this] { refresh(); }, Qt::QueuedConnection);
    connect(document_, &Document::resultsChanged, this, [this] { refresh(); }, Qt::QueuedConnection);
    build(model::JointKind::Tab);
    // Abre na ligação do nó ou da barra selecionada.
    for (const auto& [id, j] : document->model().joints())
        if (!current_ && (document->selectedNodes().contains(j.node) || (j.bar && document->selectedElements().contains(j.bar)))) current_ = id;
    filling_ = false;
    refresh();
}

void JointDialog::said(const QString& what, int tone) {
    status_->setText(tone > 0 ? "<b style='color:#288c46'>" + what + "</b>" : tone < 0 ? "<b style='color:#c81e1e'>" + what + "</b>" : what);
}

model::Joint JointDialog::blank() const {
    model::Joint out;
    out.kind = static_cast<model::JointKind>(kind_->currentData().toInt());
    const auto& m = document_->model();
    for (int id : document_->selectedElements())
        if (metal::isSteel(m, id)) out.bar = id, out.node = m.elements().at(id).start;
    for (int id : document_->selectedNodes()) out.node = id;
    if (out.node && !out.bar)
        for (int id : m.elementsOf(out.node))
            if (metal::isSteel(m, id) && !out.bar) out.bar = id;
    return out;
}

void JointDialog::build(model::JointKind kind) {
    built_ = kind;
    editors_.clear();
    delete fields_;
    fields_ = new QWidget;
    auto* all = new QVBoxLayout(fields_);
    all->setContentsMargins(0, 0, 0, 0);
    model::Joint sample;
    sample.kind = kind;
    std::map<std::string, QFormLayout*> forms;
    for (const auto& field : joints::fieldsOf(sample)) {
        auto& form = forms[field.group];
        if (!form) {
            auto* box = new QGroupBox(text(field.group));
            form = new QFormLayout(box);
            all->addWidget(box);
        }
        const QString label = text(field.label);
        QWidget* editor = nullptr;
        if (std::holds_alternative<bool*>(field.at)) {
            auto* box = new QCheckBox(label);
            connect(box, &QCheckBox::toggled, this, [this] { preview(); });
            form->addRow(box), editor = box;
        } else if (!field.choices.empty()) {
            auto* box = new QComboBox;
            box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
            box->setMinimumContentsLength(14);
            for (std::size_t i = 0; i < field.choices.size(); ++i) box->addItem(text(field.choices[i]), static_cast<int>(i));
            connect(box, &QComboBox::currentIndexChanged, this, [this] { preview(); });
            form->addRow(label, box), editor = box;
        } else {
            auto* edit = new QLineEdit;
            edit->setMaximumWidth(80);
            connect(edit, &QLineEdit::editingFinished, this, [this] { preview(); });
            auto* name = new QLabel(field.unit.empty() ? label : label + " (" + text(field.unit) + ")");
            name->setWordWrap(true);
            form->addRow(name, edit), editor = edit;
        }
        editor->setObjectName("joint_" + text(field.key));
        editor->setToolTip(text(field.tip));
        editors_.emplace_back(field, editor);
    }
    all->addStretch(1);
    side_->addWidget(fields_, 1);
}

void JointDialog::load(const model::Joint& original) {
    const bool before = std::exchange(filling_, true);
    auto joint = original;
    if (joint.kind != built_) build(joint.kind);
    kind_->setCurrentIndex(static_cast<int>(joint.kind));
    const auto& m = document_->model();
    node_->setText(joint.node ? QString("N%1").arg(joint.node) : QString());
    bar_->setText(m.elements().count(joint.bar) ? text(m.elementName(joint.bar)) : QString());
    bar_->setPlaceholderText(joint.kind == model::JointKind::Gusset || joint.kind == model::JointKind::Truss || joint.kind == model::JointKind::Seat ? tr("todas") : QString("V3"));
    const auto fields = joints::fieldsOf(joint);
    for (std::size_t i = 0; i < fields.size(); ++i) {
        auto* editor = editors_[i].second;
        if (const auto* flag = std::get_if<bool*>(&fields[i].at)) static_cast<QCheckBox*>(editor)->setChecked(**flag);
        else if (const auto* number = std::get_if<int*>(&fields[i].at)) {
            if (fields[i].choices.empty()) static_cast<QLineEdit*>(editor)->setText(QString::number(**number));
            else static_cast<QComboBox*>(editor)->setCurrentIndex(**number);
        } else static_cast<QLineEdit*>(editor)->setText(plain(**std::get_if<double*>(&fields[i].at) * fields[i].scale));
    }
    filling_ = before;
}

bool JointDialog::read(model::Joint& joint, bool quiet) {
    const auto wrong = [&](const QString& why, QWidget* at) {
        if (!quiet) at->setFocus();
        said(why, -1);
        return false;
    };
    const auto& m = document_->model();
    joint.kind = built_;
    QString node = node_->text().trimmed();
    if (node.startsWith('N', Qt::CaseInsensitive)) node.remove(0, 1);
    joint.node = node.toInt();
    if (!m.nodes().count(joint.node)) return wrong(tr("Informe o nó da ligação, como N12."), node_);
    joint.bar = 0;
    if (const auto name = bar_->text().trimmed(); built_ != model::JointKind::Truss && built_ != model::JointKind::Seat && (built_ != model::JointKind::Gusset || !name.isEmpty())) {
        for (int id : m.elementsOf(joint.node))
            if (text(m.elementName(id)).compare(name, Qt::CaseInsensitive) == 0) joint.bar = id;
        if (!joint.bar) return wrong(name.isEmpty() ? tr("Informe a barra que chega ao nó, como V3.") : tr("%1 não chega ao nó N%2.").arg(name).arg(joint.node), bar_);
    }
    const auto fields = joints::fieldsOf(joint);
    for (std::size_t i = 0; i < fields.size(); ++i) {
        auto* editor = editors_[i].second;
        if (const auto* flag = std::get_if<bool*>(&fields[i].at)) **flag = static_cast<QCheckBox*>(editor)->isChecked();
        else if (const auto* number = std::get_if<int*>(&fields[i].at); number && !fields[i].choices.empty()) **number = static_cast<QComboBox*>(editor)->currentData().toInt();
        else {
            auto* edit = static_cast<QLineEdit*>(editor);
            const auto value = units::parseDecimal(edit->text().toStdString());
            if (!value) return wrong(tr("\"%1\" não é um número.").arg(edit->text()), edit);
            if (number) {
                if (std::abs(*value) > 1000 || *value != std::floor(*value)) return wrong(tr("\"%1\": use um número inteiro.").arg(edit->text()), edit);
                **number = static_cast<int>(*value);
            } else **std::get_if<double*>(&fields[i].at) = *value / fields[i].scale;
        }
    }
    if (const auto error = model::jointError(joint); !error.empty()) return wrong(text(error), node_);
    return true;
}

void JointDialog::preview() {
    if (filling_) return;
    const auto& m = document_->model();
    model::Joint joint;
    if (current_ && m.joints().count(current_)) joint = m.joints().at(current_);
    if (!read(joint, true)) {
        view_->clear(tr("Complete os dados à esquerda para ver o desenho."));
        report_->clear();
        return;
    }
    joint.id = current_;
    const bool stored = current_ && m.joints().count(current_) && m.joints().at(current_) == joint;
    if (const auto blocked = document_->steelBlocked(); !blocked.empty()) {
        view_->clear(text(blocked)), report_->clear();
        return said(text(blocked));
    }
    auto d = document_->tryJoint(joint);
    if (!current_) d.name = "Nova";
    if (!d.errors.empty()) view_->clear(text(d.errors.front()));
    else view_->show(drawing::jointDrawing(d));
    report_->setHtml((stored ? QString() : "<p style='color:#a05a00'><b>" + tr("Prévia: ainda não gravada no projeto.") + "</b></p>") + jointReportHtml(d));
    said(!d.ok() ? tr("Não atende: ") + text(d.errors.empty() ? d.failures.front() : d.errors.front()) : stored ? tr("%1 atende.").arg(text(d.name)) : tr("Atende. Prévia: clique em Criar nova ou Aplicar para gravar."), d.ok() ? 1 : -1);
}

void JointDialog::store(bool fresh) {
    model::Joint joint;
    if (!read(joint)) return;
    joint.id = fresh ? 0 : current_;
    int id = 0;
    if (!document_->putJoint(joint, &id)) return said(tr("Não foi possível gravar: veja a aba Mensagens. Uma ponta de barra só pode ter uma ligação."), -1);
    current_ = id;
}

void JointDialog::applyToMarked() {
    model::Joint data;
    if (!read(data)) return;
    const auto& m = document_->model();
    std::vector<int> ids;
    for (const auto& index : table_->selectionModel()->selectedRows()) ids.push_back(table_->item(index.row(), 0)->data(Qt::UserRole).toInt());
    if (ids.empty() && !current_) return said(tr("Escolha na lista a ligação que deve mudar, ou clique em Criar nova."), -1);
    if (ids.size() <= 1) {
        data.id = current_;
        if (!document_->putJoint(data)) said(tr("Não foi possível gravar: veja a aba Mensagens."), -1);
        return;
    }
    auto next = m;
    int changed = 0, skipped = 0;
    for (int id : ids) {
        const auto& old = m.joints().at(id);
        if (old.kind != data.kind) {
            ++skipped;
            continue;
        }
        auto joint = data;
        joint.id = id, joint.node = old.node, joint.bar = old.bar;
        changed += !next.putJoint(joint);
    }
    if (!document_->putJoints(next)) return said(tr("Não foi possível gravar: veja a aba Mensagens."), -1);
    said(tr("%1 ligação(ões) alterada(s).").arg(changed) + (skipped ? " " + tr("%1 de outro tipo ficaram como estavam.").arg(skipped) : QString()), 1);
}

void JointDialog::suggest() {
    model::Joint joint;
    if (!read(joint)) return;
    if (const auto blocked = document_->steelBlocked(); !blocked.empty()) return said(text(blocked), -1);
    const auto first = document_->tryJoint(joint);
    if (!first.errors.empty()) return said(text(first.errors.front()), -1);
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const auto asked = joint;
    const bool found = document_->suggestJoint(joint, keep_->isChecked());
    bool least = false;  // só a força mínima impede
    if (!found && asked.minimum) {
        auto free = asked;
        free.minimum = false;
        least = document_->suggestJoint(free, keep_->isChecked());
    }
    QGuiApplication::restoreOverrideCursor();
    if (least) return said(tr("Só não atende por causa da força mínima de 45 kN. Ela não se exige de terças, longarinas e travejamentos: se for o caso, desmarque e sugira de novo."), -1);
    load(joint);
    preview();
    if (!found) said(tr("Nenhuma medida usual deste tipo atende. Esta é a que chega mais perto, e o cálculo mostra o que falta: outro tipo, parafuso mais forte ou perfil maior podem resolver."), -1);
}

void JointDialog::createAll() {
    QProgressDialog progress(tr("Calculando as ligações..."), tr("Parar"), 0, 0, this);
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(400);
    QSet<int> bars;
    for (int id : document_->selectedElements())
        if (metal::isSteel(document_->model(), id)) bars << id;
    const int made = document_->createJoints(bars, [&](int done, int total) {
        progress.setMaximum(total), progress.setValue(done);
        QApplication::processEvents();
        return !progress.wasCanceled();
    });
    progress.reset();
    if (!made) return said(tr("Nenhuma ligação criada: as pontas das barras de aço já têm a delas, ou o programa não tem um tipo para o encontro. Veja a aba Mensagens."), -1);
    int failing = 0;
    for (const auto& d : document_->jointDesigns()) failing += !d.ok();
    current_ = 0;
    refresh();
    said(tr("%1 ligação(ões) criada(s).").arg(made) + (failing ? " " + tr("%1 não atende(m): veja na lista.").arg(failing) : " " + tr("Todas atendem.")), failing ? -1 : 1);
}

void JointDialog::show(int id) {
    const auto& joints = document_->model().joints();
    current_ = joints.count(id) ? id : 0;
    const bool before = std::exchange(filling_, true);
    for (int r = 0; r < table_->rowCount(); ++r)
        if (current_ && table_->item(r, 0)->data(Qt::UserRole).toInt() == current_ && !table_->item(r, 0)->isSelected()) table_->selectRow(r), table_->scrollToItem(table_->item(r, 0));
    filling_ = before;
    load(current_ ? joints.at(current_) : blank());
    preview();
}

void JointDialog::refresh() {
    const bool before = std::exchange(filling_, true);
    const auto& m = document_->model();
    calculate_->setVisible(!document_->solved());
    QSet<int> marked;
    for (const auto& index : table_->selectionModel()->selectedRows()) marked << table_->item(index.row(), 0)->data(Qt::UserRole).toInt();
    if (current_ && !m.joints().count(current_)) current_ = 0;
    if (!current_ && !m.joints().empty()) current_ = m.joints().begin()->first;
    if (!marked.contains(current_)) marked = {current_};
    table_->setRowCount(0);
    int failing = 0;
    double mass = 0;
    const auto& designs = document_->jointDesigns();
    const auto mode = table_->selectionMode();
    table_->setSelectionMode(QAbstractItemView::MultiSelection);
    for (const auto& [id, j] : m.joints()) {
        const int r = table_->rowCount();
        table_->insertRow(r);
        const auto found = std::find_if(designs.begin(), designs.end(), [id = id](const auto& d) { return d.id == id; });
        const auto cells = found != designs.end() ? jointCells(*found) : QStringList{text(model::jointName(j)), joints::kindName(j.kind), QString("N%1").arg(j.node), "—", "—", tr("calcule (F5)")};
        for (int c = 0; c < cells.size(); ++c) {
            auto* item = new QTableWidgetItem(cells[c]);
            item->setData(Qt::UserRole, id);
            item->setToolTip(cells[c]);
            if (found != designs.end() && (c == 3 || c == 5)) item->setForeground(found->ok() ? QColor(40, 140, 70) : QColor(200, 30, 30));
            table_->setItem(r, c, item);
        }
        if (found != designs.end()) failing += !found->ok(), mass += found->mass;
        if (marked.contains(id)) table_->selectRow(r);
    }
    table_->setSelectionMode(mode);
    const auto blocked = document_->steelBlocked();
    if (m.joints().empty()) summary_->setText(metal::steelMembers(m).empty() ? tr("O projeto não tem barras de aço.") : tr("Nenhuma ligação ainda."));
    else if (!blocked.empty()) summary_->setText(tr("%1 ligação(ões). %2").arg(m.joints().size()).arg(text(blocked)));
    else summary_->setText(tr("<b>%1 ligação(ões)</b>, %2 kg. %3").arg(m.joints().size()).arg(QString::number(mass, 'f', 0), failing ? "<b style='color:#c81e1e'>" + tr("%1 não atende(m).").arg(failing) + "</b>"
                                                                                                                                                    : "<b style='color:#288c46'>" + tr("Todas atendem.") + "</b>"));
    filling_ = before;
    show(current_);
}
}
