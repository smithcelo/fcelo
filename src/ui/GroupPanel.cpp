#include "ui/GroupPanel.h"

#include <QGridLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <map>

namespace viga::ui {
namespace {
constexpr int kId = Qt::UserRole, kName = Qt::UserRole + 1;
}

GroupPanel::GroupPanel(Document* document, QWidget* parent) : QWidget(parent), document_(document) {
    auto* layout = new QVBoxLayout(this);
    auto* text = new QLabel(tr("Desmarque um grupo para tirá-lo do desenho. O cálculo usa sempre todas as barras."));
    text->setWordWrap(true);
    layout->addWidget(text);
    list_ = new QListWidget;
    list_->setObjectName("groupList");
    list_->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    layout->addWidget(list_, 1);
    auto* grid = new QGridLayout;
    layout->addLayout(grid);
    const auto button = [&](const QString& label, const char* name, int row, int column, const QString& tip) {
        auto* b = new QPushButton(label);
        b->setObjectName(name);
        b->setToolTip(tip);
        b->setFocusPolicy(Qt::NoFocus);
        grid->addWidget(b, row, column);
        return b;
    };
    auto* create = button(tr("Novo grupo"), "groupNew", 0, 0,
                          tr("Cria um grupo. As barras selecionadas já entram nele."));
    assign_ = button(tr("Pôr seleção aqui"), "groupAssign", 0, 1,
                     tr("Passa as barras selecionadas no desenho para o grupo escolhido na lista."));
    only_ = button(tr("Ver só este"), "groupOnly", 1, 0, tr("Oculta todos os outros grupos."));
    all_ = button(tr("Ver todos"), "groupAll", 1, 1, tr("Mostra a estrutura inteira."));
    select_ = button(tr("Selecionar barras"), "groupSelect", 2, 0, tr("Seleciona no desenho as barras do grupo."));
    rename_ = button(tr("Renomear"), "groupRename", 2, 1, tr("Também com dois cliques no nome."));
    remove_ = button(tr("Excluir grupo"), "groupRemove", 3, 0,
                     tr("As barras não são excluídas: voltam ao grupo Padrão."));
    hint_ = new QLabel;
    hint_->setObjectName("groupHint");
    hint_->setWordWrap(true);
    layout->addWidget(hint_);

    connect(create, &QPushButton::clicked, this, [this] { createGroup(); });
    connect(assign_, &QPushButton::clicked, this, [this] {
        if (current() >= 0) document_->setGroup(document_->selectedElements(), current());
    });
    connect(only_, &QPushButton::clicked, this, [this] {
        if (current() >= 0) document_->showOnlyGroup(current());
    });
    connect(all_, &QPushButton::clicked, this, [this] { document_->setHiddenGroups({}); });
    connect(select_, &QPushButton::clicked, this, [this] {
        const int group = current();
        if (group < 0) return;
        auto hidden = document_->hiddenGroups();
        hidden.remove(group);  // o que está selecionado precisa estar à vista
        document_->setHiddenGroups(hidden);
        QSet<int> bars;
        for (const auto& [id, e] : document_->model().elements())
            if (e.group == group) bars.insert(id);
        document_->select({}, bars);
    });
    connect(rename_, &QPushButton::clicked, this, [this] {
        if (list_->currentItem()) list_->editItem(list_->currentItem());
    });
    connect(remove_, &QPushButton::clicked, this, [this] {
        if (current() > 0) document_->removeGroup(current());
    });
    // A lista é refeita depois que o item termina de tratar o clique ou a edição.
    connect(list_, &QListWidget::itemChanged, this, [this](QListWidgetItem* item) {
        const int id = item->data(kId).toInt();
        const QString name = item->text();
        if (name != item->data(kName).toString()) {
            if (id) document_->putGroup(id, name);
        } else {
            auto hidden = document_->hiddenGroups();
            if (item->checkState() == Qt::Checked) hidden.remove(id);
            else hidden.insert(id);
            document_->setHiddenGroups(hidden);
        }
        QMetaObject::invokeMethod(this, [this] { refresh(); }, Qt::QueuedConnection);
    });
    connect(list_, &QListWidget::currentRowChanged, this, [this] { updateButtons(); });
    const auto later = [this] { QMetaObject::invokeMethod(this, [this] { refresh(); }, Qt::QueuedConnection); };
    connect(document_, &Document::changed, this, later);
    connect(document_, &Document::visibilityChanged, this, later);
    connect(document_, &Document::selectionChanged, this, [this] { updateButtons(); });
    refresh();
}

int GroupPanel::current() const {
    const auto* item = list_->currentItem();
    return item ? item->data(kId).toInt() : -1;
}

void GroupPanel::createGroup() {
    const auto& groups = document_->model().groups();
    int number = 1;
    const auto taken = [&](const std::string& name) {
        return std::any_of(groups.begin(), groups.end(), [&](const auto& g) { return g.second == name; });
    };
    while (taken(tr("Grupo %1").arg(number).toStdString())) ++number;
    const int id = document_->groupWith(tr("Grupo %1").arg(number), document_->selectedElements());
    if (!id) return;
    refresh();
    for (int row = 0; row < list_->count(); ++row)
        if (list_->item(row)->data(kId).toInt() == id) {
            list_->setCurrentRow(row);
            if (isVisible()) list_->editItem(list_->item(row));
        }
}

void GroupPanel::refresh() {
    std::map<int, int> count;
    for (const auto& [id, e] : document_->model().elements()) ++count[e.group];
    std::vector<std::pair<int, QString>> rows{{0, tr("Padrão")}};
    for (const auto& [id, name] : document_->model().groups()) rows.emplace_back(id, QString::fromStdString(name));
    const QSignalBlocker block(list_);
    const int kept = current();
    // Só refaz as linhas quando os grupos mudam: refazer durante a digitação perderia o nome.
    bool same = list_->count() == static_cast<int>(rows.size());
    for (int i = 0; same && i < list_->count(); ++i)
        same = list_->item(i)->data(kId).toInt() == rows[static_cast<std::size_t>(i)].first;
    if (!same) {
        list_->clear();
        for (const auto& [id, name] : rows) {
            auto* item = new QListWidgetItem;
            item->setData(kId, id);
            item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable |
                           (id ? Qt::ItemIsEditable : Qt::NoItemFlags));
            list_->addItem(item);
            if (id == kept) list_->setCurrentItem(item);
        }
        if (!list_->currentItem()) list_->setCurrentRow(0);
    }
    for (int i = 0; i < list_->count(); ++i) {
        auto* item = list_->item(i);
        const auto& [id, name] = rows[static_cast<std::size_t>(i)];
        item->setText(name);
        item->setData(kName, name);
        item->setCheckState(document_->groupShown(id) ? Qt::Checked : Qt::Unchecked);
        item->setToolTip(tr("%1 barra(s)").arg(count[id]));
    }
    updateButtons();
}

void GroupPanel::updateButtons() {
    const int group = current();
    const auto chosen = document_->selectedElements().size();
    int bars = 0;
    for (const auto& [id, e] : document_->model().elements()) bars += e.group == group;
    assign_->setEnabled(group >= 0 && chosen > 0);
    only_->setEnabled(group >= 0);
    all_->setEnabled(!document_->hiddenGroups().isEmpty());
    select_->setEnabled(bars > 0);
    rename_->setEnabled(group > 0);
    remove_->setEnabled(group > 0);
    hint_->setText(tr("%1: %2 barra(s). Selecionadas no desenho: %3.")
                       .arg(group > 0 ? QString::fromStdString(document_->model().groupName(group)) : tr("Padrão"))
                       .arg(bars)
                       .arg(chosen));
}
}
