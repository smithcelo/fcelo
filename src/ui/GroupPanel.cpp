#include "ui/GroupPanel.h"

#include <QGridLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace viga::ui {
namespace {
constexpr int kKey = Qt::UserRole, kName = Qt::UserRole + 1;
}

GroupPanel::GroupPanel(Document* document, QWidget* parent) : QWidget(parent), document_(document) {
    auto* layout = new QVBoxLayout(this);
    auto* text = new QLabel(tr("Desmarque para tirar do desenho; o cálculo usa sempre tudo. Com Ctrl, escolha linhas de partes "
                               "diferentes para cruzar: V20x40 e uma cota dão só essas vigas nesse piso."));
    text->setWordWrap(true);
    layout->addWidget(text);
    list_ = new QTreeWidget;
    list_->setObjectName("groupList");
    list_->setColumnCount(2);
    list_->header()->hide();
    list_->header()->setStretchLastSection(false);
    list_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    list_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    list_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    list_->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    layout->addWidget(list_, 1);
    hint_ = new QLabel;
    hint_->setObjectName("groupHint");
    hint_->setWordWrap(true);
    layout->addWidget(hint_);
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
    select_ = button(tr("Selecionar"), "groupSelect", 0, 0,
                     tr("Seleciona no desenho as barras escolhidas; se não houver, as lajes, as sapatas ou as escadas."));
    only_ = button(tr("Ver só isto"), "groupOnly", 0, 1, tr("Tira do desenho todo o resto."));
    auto* create = button(tr("Novo grupo"), "groupNew", 1, 0,
                          tr("Cria um grupo seu. O que está selecionado no desenho já entra nele."));
    all_ = button(tr("Ver tudo"), "groupAll", 1, 1, tr("Mostra a estrutura inteira."));
    assign_ = button(tr("Pôr seleção aqui"), "groupAssign", 2, 0,
                     tr("Põe o que está selecionado no desenho neste grupo. A peça continua nos outros grupos dela."));
    drop_ = button(tr("Tirar seleção daqui"), "groupDrop", 2, 1, tr("Tira deste grupo o que está selecionado no desenho."));
    rename_ = button(tr("Renomear"), "groupRename", 3, 0, tr("Também com dois cliques no nome."));
    remove_ = button(tr("Excluir grupo"), "groupRemove", 3, 1, tr("Nada é excluído da estrutura."));

    connect(create, &QPushButton::clicked, this, [this] { createGroup(); });
    connect(assign_, &QPushButton::clicked, this, [this] { document_->joinGroup(own()); });
    connect(drop_, &QPushButton::clicked, this, [this] { document_->joinGroup(own(), false); });
    connect(only_, &QPushButton::clicked, this, [this] { document_->showOnly(chosen()); });
    connect(all_, &QPushButton::clicked, this, [this] { document_->showEverything(); });
    connect(select_, &QPushButton::clicked, this, [this] {
        const auto pieces = document_->cross(chosen());
        document_->selectPieces(pieces);
        // O que se seleciona precisa estar à vista.
        const auto taken = document_->selectedElements().size() + document_->selectedSlabs().size() + document_->selectedFootings().size() +
                           document_->selectedStairs().size();
        const bool hiding = std::any_of(pieces.bars.begin(), pieces.bars.end(), [this](int id) { return !document_->elementShown(id); });
        if (hiding || !taken) {
            document_->showEverything();
            document_->selectPieces(pieces);
        }
    });
    connect(rename_, &QPushButton::clicked, this, [this] {
        if (own()) list_->editItem(list_->selectedItems().first(), 0);
    });
    connect(remove_, &QPushButton::clicked, this, [this] {
        if (own()) document_->removeGroup(own());
    });
    // A lista é refeita depois que o item termina de tratar o clique ou a edição.
    connect(list_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item) {
        if (filling_) return;
        const QString key = item->data(0, kKey).toString(), name = item->text(0);
        for (const auto& view : document_->groupViews())
            if (view.key == key) {
                if (name != item->data(0, kName).toString()) document_->putGroup(view.id, name);
                else document_->setViewShown(view, item->checkState(0) == Qt::Checked);
                break;
            }
        QMetaObject::invokeMethod(this, [this] { refresh(); }, Qt::QueuedConnection);
    });
    connect(list_, &QTreeWidget::itemSelectionChanged, this, [this] {
        if (!filling_) updateButtons();
    });
    const auto later = [this] { QMetaObject::invokeMethod(this, [this] { refresh(); }, Qt::QueuedConnection); };
    connect(document_, &Document::changed, this, later);
    connect(document_, &Document::visibilityChanged, this, later);
    connect(document_, &Document::selectionChanged, this, [this] { updateButtons(); });
    refresh();
}

QStringList GroupPanel::chosen() const {
    QStringList out;
    for (const auto* item : list_->selectedItems())
        if (const auto key = item->data(0, kKey).toString(); !key.isEmpty()) out << key;
    return out;
}

int GroupPanel::own() const {
    const auto keys = chosen();
    return keys.size() == 1 && keys.first().startsWith("g:") ? keys.first().mid(2).toInt() : 0;
}

QTreeWidgetItem* GroupPanel::itemOf(const QString& key) const {
    for (int f = 0; f < list_->topLevelItemCount(); ++f)
        for (int i = 0; i < list_->topLevelItem(f)->childCount(); ++i)
            if (auto* item = list_->topLevelItem(f)->child(i); item->data(0, kKey).toString() == key) return item;
    return nullptr;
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
    if (auto* item = itemOf(QString("g:%1").arg(id))) {
        list_->clearSelection();
        list_->setCurrentItem(item);
        if (isVisible()) list_->editItem(item, 0);
    }
}

void GroupPanel::refresh() {
    const auto& views = document_->groupViews();
    const std::pair<Document::Family, QString> families[] = {{Document::Family::Own, tr("Meus grupos")},
                                                             {Document::Family::Kind, tr("Por tipo")},
                                                             {Document::Family::Floor, tr("Por pavimento")},
                                                             {Document::Family::Section, tr("Por seção")}};
    filling_ = true;
    // Só refaz as linhas quando os conjuntos mudam: refazer durante a digitação perderia o nome.
    QStringList now, wanted;
    for (int f = 0; f < list_->topLevelItemCount(); ++f)
        for (int i = 0; i < list_->topLevelItem(f)->childCount(); ++i) now << list_->topLevelItem(f)->child(i)->data(0, kKey).toString();
    for (const auto& [family, title] : families)
        for (const auto& view : views)
            if (view.family == family) wanted << view.key;
    if (now != wanted || !list_->topLevelItemCount()) {
        const auto kept = chosen();
        QSet<QString> folded;
        for (int f = 0; f < list_->topLevelItemCount(); ++f)
            if (!list_->topLevelItem(f)->isExpanded()) folded << list_->topLevelItem(f)->text(0);
        list_->clear();
        for (const auto& [family, title] : families) {
            auto* top = new QTreeWidgetItem(list_, {title});
            top->setFlags(Qt::ItemIsEnabled);
            auto font = top->font(0);
            font.setBold(true);
            top->setFont(0, font);
            for (const auto& view : views) {
                if (view.family != family) continue;
                auto* item = new QTreeWidgetItem(top);
                item->setData(0, kKey, view.key);
                item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable |
                               (family == Document::Family::Own ? Qt::ItemIsEditable : Qt::NoItemFlags));
                item->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
                item->setSelected(kept.contains(view.key));
            }
            top->setHidden(top->childCount() == 0 && family != Document::Family::Own);
            top->setExpanded(!folded.contains(title));
        }
    }
    for (const auto& view : views)
        if (auto* item = itemOf(view.key)) {
            item->setText(0, view.name);
            item->setData(0, kName, view.name);
            item->setText(1, QString::number(view.pieces.count()));
            item->setCheckState(0, document_->viewShown(view) ? Qt::Checked : Qt::Unchecked);
        }
    filling_ = false;
    updateButtons();
}

void GroupPanel::updateButtons() {
    const auto keys = chosen();
    const auto pieces = document_->cross(keys);
    const auto selected = document_->selectedElements().size() + document_->selectedSlabs().size() +
                          document_->selectedFootings().size() + document_->selectedStairs().size();
    assign_->setEnabled(own() && selected > 0);
    drop_->setEnabled(own() && selected > 0);
    only_->setEnabled(pieces.count() > 0);
    select_->setEnabled(pieces.count() > 0);
    all_->setEnabled(document_->hidingAny());
    rename_->setEnabled(own());
    remove_->setEnabled(own());
    QStringList names;
    for (const auto& view : document_->groupViews())
        if (keys.contains(view.key)) names << view.name;
    hint_->setText(names.isEmpty() ? tr("Selecionadas no desenho: %1 peça(s).").arg(selected)
                                   : tr("%1: %2 peça(s). Selecionadas no desenho: %3.").arg(names.join(" + ")).arg(pieces.count()).arg(selected));
}
}
