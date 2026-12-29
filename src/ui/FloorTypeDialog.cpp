#include "ui/FloorTypeDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace viga::ui {
namespace {
QString metres(double z) { return QString::number(z, 'f', 2).replace('.', ','); }
bool same(double a, double b) { return std::abs(a - b) < 1e-4; }

QString told(const building::FloorChange& c) {
    QStringList parts;
    const auto item = [&](int count, const QString& text) {
        if (count) parts << text.arg(count);
    };
    item(c.beamsAdded, QObject::tr("entram %1 viga(s)"));
    item(c.beamsRemoved, QObject::tr("saem %1 viga(s)"));
    item(c.beamsChanged, QObject::tr("mudam %1 viga(s)"));
    item(c.slabsAdded, QObject::tr("entram %1 laje(s)"));
    item(c.slabsRemoved, QObject::tr("saem %1 laje(s)"));
    item(c.slabsChanged, QObject::tr("mudam %1 laje(s)"));
    item(c.loadsAdded, QObject::tr("entram %1 carga(s)"));
    item(c.loadsRemoved, QObject::tr("saem %1 carga(s)"));
    item(c.details, QObject::tr("mudam %1 detalhamento(s)"));
    return parts.isEmpty() ? QObject::tr("já é igual") : parts.join(", ");
}
}

FloorTypeDialog::FloorTypeDialog(Document* document, QWidget* parent) : QDialog(parent), document_(document) {
    setObjectName("floorTypeDialog");
    setWindowTitle(tr("Pavimento-tipo"));
    resize(640, 520);
    auto* layout = new QVBoxLayout(this);
    auto* text = new QLabel(tr("Escolha o piso-modelo e marque os que são iguais a ele. Depois, mudar uma viga, uma laje ou uma carga em "
                               "um deles muda todos. Os pilares não entram: cada um segue a sua própria altura."));
    text->setWordWrap(true);
    layout->addWidget(text);
    const auto button = [](const QString& label, const char* name, const QString& tip) {
        auto* b = new QPushButton(label);
        b->setObjectName(name);
        b->setAutoDefault(false);
        b->setToolTip(tip);
        return b;
    };
    auto* top = new QHBoxLayout;
    source_ = new QComboBox;
    source_->setObjectName("floorSource");
    name_ = new QLineEdit;
    name_->setObjectName("floorName");
    name_->setPlaceholderText(tr("Pavimento-tipo"));
    top->addWidget(new QLabel(tr("Piso-modelo")));
    top->addWidget(source_, 1);
    top->addWidget(new QLabel(tr("Nome")));
    top->addWidget(name_, 1);
    layout->addLayout(top);
    table_ = new QTableWidget(0, 4);
    table_->setObjectName("floorTable");
    table_->setHorizontalHeaderLabels({tr("Piso (m)"), tr("O que tem"), tr("Tipo"), tr("Para ficar igual ao modelo")});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    table_->verticalHeader()->hide();
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    layout->addWidget(table_, 1);
    auto* row = new QHBoxLayout;
    make_ = button(tr("Repetir nos pisos marcados"), "floorMake", tr("Os pisos marcados ficam iguais ao modelo e passam a mudar junto com ele."));
    detach_ = button(tr("Soltar os marcados"), "floorDetach", tr("Os pisos marcados ficam como estão e deixam de acompanhar os outros."));
    row->addWidget(make_);
    row->addWidget(detach_);
    row->addStretch();
    layout->addLayout(row);

    auto* group = new QGroupBox(tr("Tipos do projeto"));
    auto* own = new QHBoxLayout(group);
    type_ = new QComboBox;
    type_->setObjectName("floorType");
    steel_ = new QCheckBox(tr("Mesma armadura em todos (a do pior piso)"));
    steel_->setObjectName("floorSteel");
    steel_->setToolTip(tr("Cada viga é dimensionada para os esforços da mesma viga em todos os pisos do tipo. Desmarcado: cada piso com a sua."));
    remove_ = button(tr("Desfazer o tipo"), "floorRemove", tr("Nada muda na estrutura: os pisos só deixam de acompanhar uns aos outros."));
    own->addWidget(type_, 1);
    own->addWidget(steel_);
    own->addWidget(remove_);
    layout->addWidget(group);
    status_ = new QLabel;
    status_->setObjectName("floorStatus");
    status_->setWordWrap(true);
    status_->setStyleSheet("color: #1e5fc8;");
    layout->addWidget(status_);
    auto* close = button(tr("Fechar"), "floorClose", {});
    auto* last = new QHBoxLayout;
    last->addStretch();
    last->addWidget(close);
    layout->addLayout(last);

    connect(close, &QPushButton::clicked, this, &QDialog::close);
    connect(source_, &QComboBox::activated, this, [this] { fillTable(); });
    connect(type_, &QComboBox::activated, this, [this] { refresh(); });
    connect(table_, &QTableWidget::itemChanged, this, [this] {
        if (filling_) return;
        make_->setEnabled(!marked().empty()), detach_->setEnabled(!marked().empty());
    });
    connect(make_, &QPushButton::clicked, this, [this] {
        const double from = source_->currentData().toDouble();
        const auto to = marked();
        QStringList changes;
        for (double z : to)
            if (const auto c = building::difference(document_->model(), from, z); c.any()) changes << tr("Piso %1: %2.").arg(metres(z), told(c));
        if (!changes.isEmpty() && !document_->confirm(tr("Para ficarem iguais ao piso %1:\n\n%2\n\nContinuar? Dá para desfazer com Ctrl+Z.").arg(metres(from), changes.join("\n"))))
            return;
        if (const int id = document_->makeFloorType(from, to, name_->text()))
            status_->setText(tr("\"%1\" vale agora em %2 pisos.").arg(QString::fromStdString(document_->model().floorTypes().at(id).name))
                                 .arg(document_->model().floorTypes().at(id).levels.size()));
    });
    connect(detach_, &QPushButton::clicked, this, [this] {
        int count = 0;
        for (double z : marked()) count += document_->detachFloor(z);
        if (count) status_->setText(tr("%1 piso(s) deixaram de acompanhar os outros.").arg(count));
    });
    connect(steel_, &QCheckBox::clicked, this, [this](bool on) {
        document_->changeFloorType(currentType(), [on](model::FloorType& t) { t.sameSteel = on; });
        status_->setText(on ? tr("As vigas do tipo terão a mesma armadura, a do pior piso.") : tr("Cada piso com a sua armadura."));
    });
    connect(remove_, &QPushButton::clicked, this, [this] { document_->removeFloorType(currentType()); });
    connect(document_, &Document::changed, this, [this] { if (isVisible()) refresh(); });
    refresh();
}

int FloorTypeDialog::currentType() const { return type_->currentData().toInt(); }

std::vector<double> FloorTypeDialog::marked() const {
    std::vector<double> out;
    for (int r = 0; r < table_->rowCount(); ++r)
        if (const auto* item = table_->item(r, 0); item && item->checkState() == Qt::Checked) out.push_back(item->data(Qt::UserRole).toDouble());
    return out;
}

void FloorTypeDialog::refresh() {
    const auto floors = building::floors(document_->model());
    const double kept = source_->currentData().toDouble();
    const bool had = source_->count() > 0;
    source_->clear();
    int index = -1;
    for (auto it = floors.rbegin(); it != floors.rend(); ++it) {
        source_->addItem(tr("Piso %1").arg(metres(it->z)), it->z);
        if (had && same(it->z, kept)) index = source_->count() - 1;
    }
    // Sem escolha, o primeiro piso repetível: o segundo de baixo para cima.
    if (index < 0 && source_->count()) index = std::max(0, source_->count() - 2);
    source_->setCurrentIndex(index);
    const int before = currentType();
    type_->clear();
    for (const auto& [id, type] : document_->model().floorTypes()) {
        QStringList levels;
        for (double z : type.levels) levels << metres(z);
        type_->addItem(tr("%1 (pisos %2)").arg(QString::fromStdString(type.name), levels.join("; ")), id);
        if (id == before) type_->setCurrentIndex(type_->count() - 1);
    }
    const auto& types = document_->model().floorTypes();
    const bool any = types.count(currentType()) > 0;
    for (QWidget* w : {static_cast<QWidget*>(type_), static_cast<QWidget*>(steel_), static_cast<QWidget*>(remove_)}) w->setEnabled(any);
    steel_->setChecked(any && types.at(currentType()).sameSteel);
    fillTable();
}

void FloorTypeDialog::fillTable() {
    filling_ = true;
    const auto old = marked();
    const auto& m = document_->model();
    const auto floors = building::floors(m);
    const double from = source_->currentData().toDouble();
    table_->setRowCount(static_cast<int>(floors.size()));
    for (std::size_t i = 0; i < floors.size(); ++i) {
        const auto& f = floors[floors.size() - 1 - i];
        const int r = static_cast<int>(i);
        const bool model = same(f.z, from);
        auto* level = new QTableWidgetItem(metres(f.z));
        level->setData(Qt::UserRole, f.z);
        if (!model) {
            level->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
            level->setCheckState(std::any_of(old.begin(), old.end(), [&](double z) { return same(z, f.z); }) ? Qt::Checked : Qt::Unchecked);
        } else {
            auto font = level->font();
            font.setBold(true);
            level->setFont(font);
        }
        table_->setItem(r, 0, level);
        table_->setItem(r, 1, new QTableWidgetItem(tr("%1 vigas, %2 lajes, %3 cargas").arg(f.beams).arg(f.slabs).arg(f.loads)));
        table_->setItem(r, 2, new QTableWidgetItem(f.type ? QString::fromStdString(m.floorTypes().at(f.type).name) : QString()));
        auto* change = new QTableWidgetItem(model ? tr("é o modelo") : told(building::difference(m, from, f.z)));
        change->setToolTip(change->text());
        table_->setItem(r, 3, change);
    }
    filling_ = false;
    make_->setEnabled(!marked().empty()), detach_->setEnabled(!marked().empty());
}
}
