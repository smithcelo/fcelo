#include "ui/HotkeyDialog.h"

#include "ui/Hotkeys.h"

#include <QAction>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QTabWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace viga::ui {
namespace {
constexpr int kCommand = Qt::UserRole;
QString plain(const QString& text) {  // sem acento e em minúsculas, para a busca
    QString out;
    for (const QChar c : text.normalized(QString::NormalizationForm_D))
        if (c.category() != QChar::Mark_NonSpacing) out += c.toLower();
    return out;
}
}

HotkeyDialog::HotkeyDialog(Hotkeys* hotkeys, QWidget* parent) : QDialog(parent), hotkeys_(hotkeys) {
    setObjectName("hotkeyDialog");
    setWindowTitle(tr("Hotkeys"));
    confirm = [this](const QString& text) { return QMessageBox::question(this, tr("Hotkeys"), text) == QMessageBox::Yes; };
    auto* layout = new QVBoxLayout(this);
    search_ = new QLineEdit;
    search_->setObjectName("hotkeySearch");
    search_->setPlaceholderText(tr("Buscar em todas as abas: nome do comando ou tecla"));
    search_->setClearButtonEnabled(true);
    layout->addWidget(search_);
    const auto list = [this] {
        auto* tree = new QTreeWidget;
        tree->setRootIsDecorated(false), tree->setItemsExpandable(false), tree->setIndentation(0);
        tree->setUniformRowHeights(true), tree->setAlternatingRowColors(true);
        tree->header()->setStretchLastSection(false);
        connect(tree, &QTreeWidget::currentItemChanged, this, [this] { follow(); });
        connect(tree, &QTreeWidget::itemDoubleClicked, this, [this] { if (key_->isEnabled()) key_->setFocus(); });
        return tree;
    };
    pages_ = new QStackedWidget;
    tabs_ = new QTabWidget;
    tabs_->setObjectName("hotkeyTabs");
    for (const auto& group : Hotkeys::groups()) {
        auto* tree = list();
        tree->setObjectName("hotkeys_" + group);
        tree->setHeaderLabels({tr("Comando"), tr("Tecla")});
        tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
        tabs_->addTab(tree, group);
    }
    connect(tabs_, &QTabWidget::currentChanged, this, [this] { follow(); });
    found_ = list();
    found_->setObjectName("hotkeysFound");
    found_->setHeaderLabels({tr("Comando"), tr("Tecla"), tr("Aba")});
    found_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int i : {1, 2}) found_->header()->setSectionResizeMode(i, QHeaderView::ResizeToContents);
    pages_->addWidget(tabs_), pages_->addWidget(found_);
    layout->addWidget(pages_, 1);

    auto* row = new QHBoxLayout;
    name_ = new QLabel;
    name_->setObjectName("hotkeyName");
    row->addWidget(name_, 1);
    key_ = new QKeySequenceEdit;
    key_->setObjectName("hotkeyKey");
    key_->setMaximumWidth(170);
    key_->setToolTip(tr("Clique aqui e aperte a tecla ou a combinação."));
    row->addWidget(key_);
    const auto button = [&](QPushButton*& to, const char* name, const QString& text, const QString& tip) {
        to = new QPushButton(text);
        to->setObjectName(name);
        to->setAutoDefault(false);
        to->setToolTip(tip);
    };
    button(save_, "hotkeySave", tr("Gravar"), tr("Passa a valer na hora, em todos os projetos deste computador."));
    button(remove_, "hotkeyRemove", tr("Tirar a tecla"), tr("O comando continua no menu e na busca."));
    button(usual_, "hotkeyUsual", tr("Tecla original"), tr("Volta este comando à tecla que veio com o programa."));
    for (auto* b : {save_, remove_, usual_}) row->addWidget(b);
    layout->addLayout(row);
    status_ = new QLabel;
    status_->setObjectName("hotkeyStatus");
    status_->setWordWrap(true);
    status_->setMinimumHeight(status_->sizeHint().height());
    layout->addWidget(status_);
    auto* bottom = new QHBoxLayout;
    button(all_, "hotkeyAll", tr("Voltar todas ao original"), tr("Desfaz todas as trocas."));
    auto* close = new QPushButton(tr("Fechar"));
    close->setObjectName("hotkeyClose");
    close->setAutoDefault(false);
    bottom->addWidget(all_), bottom->addStretch(1), bottom->addWidget(close);
    layout->addLayout(bottom);

    connect(search_, &QLineEdit::textChanged, this, [this] {
        fillList(found_, {}, search_->text());
        pages_->setCurrentIndex(search_->text().trimmed().isEmpty() ? 0 : 1);
        follow();
    });
    // Só a primeira combinação conta: a seguinte recomeça.
    connect(key_, &QKeySequenceEdit::keySequenceChanged, this, [this](const QKeySequence& key) {
        hint();
        if (filling_) return;
        if (key.count() > 1) {
            const QSignalBlocker quiet(key_);
            key_->setKeySequence(QKeySequence(key[0]));
        }
        const auto now = key_->keySequence();
        const auto wrong = hotkeys_->refusal(now);
        save_->setEnabled(chosen() && !now.isEmpty() && wrong.isEmpty());
        if (!wrong.isEmpty()) return say(wrong, true);
        if (auto* other = hotkeys_->user(now, chosen())) return say(tr("%1 já é de \"%2\". Ao gravar, o programa pergunta se pode trocar.").arg(Hotkeys::shown({now}), Hotkeys::label(other)));
        say({});
    });
    connect(save_, &QPushButton::clicked, this, [this] { apply(false); });
    connect(remove_, &QPushButton::clicked, this, [this] { apply(true); });
    connect(usual_, &QPushButton::clicked, this, [this] { usual(); });
    connect(all_, &QPushButton::clicked, this, [this] {
        if (!confirm(tr("Voltar todas as teclas ao original? As suas trocas serão perdidas."))) return;
        hotkeys_->restoreAll();
        fill(), say(tr("Todas as teclas voltaram ao original."));
    });
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    fill();
    resize(860, 620);
}

QTreeWidget* HotkeyDialog::current() const { return pages_->currentIndex() ? found_ : qobject_cast<QTreeWidget*>(tabs_->currentWidget()); }

QAction* HotkeyDialog::chosen() const {
    const auto* item = current() ? current()->currentItem() : nullptr;
    const QString name = item ? item->data(0, kCommand).toString() : QString();
    for (const auto& c : hotkeys_->commands())
        if (!name.isEmpty() && c.action->objectName() == name) return c.action;
    return nullptr;
}

// O campo do Qt volta ao texto em inglês a cada vez que esvazia.
void HotkeyDialog::hint() {
    if (auto* inside = key_->findChild<QLineEdit*>()) inside->setPlaceholderText(tr("Aperte a tecla"));
}

void HotkeyDialog::say(const QString& text, bool wrong) {
    status_->setStyleSheet(wrong ? "color: #b3261e" : QString());
    status_->setText(text);
}

void HotkeyDialog::fillList(QTreeWidget* list, const QString& group, const QString& wanted) {
    const QString keep = list->currentItem() ? list->currentItem()->data(0, kCommand).toString() : QString();
    const QSignalBlocker quiet(list);
    list->clear();
    struct Row {
        QString text, key, group, command;
        bool own = false;
    };
    QList<Row> with, without;
    const QString look = plain(wanted.trimmed());
    const auto take = [&](const Row& row) {
        if (!group.isEmpty() && row.group != group) return;
        if (!look.isEmpty() && !plain(row.text).contains(look) && plain(row.key) != look) return;
        (row.key.isEmpty() ? without : with).push_back(row);
    };
    for (const auto& c : hotkeys_->commands()) take({Hotkeys::label(c.action), Hotkeys::shown(c.action->shortcuts()), c.group, c.action->objectName(), hotkeys_->changed(c.action)});
    QList<Row> fixed;  // as que fazem a mesma coisa, numa linha só
    for (const auto& f : hotkeys_->fixed()) {
        const auto same = std::find_if(fixed.begin(), fixed.end(), [&](const Row& row) { return row.text == f.text; });
        if (same != fixed.end()) same->key += tr(" ou ") + Hotkeys::shown({f.key});
        else fixed.push_back({f.text, Hotkeys::shown({f.key}), f.group, {}, false});
    }
    for (const auto& row : fixed) take(row);
    const auto title = [&](const QString& text) {
        auto* item = new QTreeWidgetItem(list, {text});
        item->setFlags(Qt::ItemIsEnabled);
        item->setFirstColumnSpanned(true);
        auto font = item->font(0);
        font.setBold(true);
        item->setFont(0, font);
        item->setBackground(0, list->palette().button());
    };
    for (auto* rows : {&with, &without}) {
        if (rows->isEmpty()) continue;
        std::stable_sort(rows->begin(), rows->end(), [](const Row& a, const Row& b) { return QString::localeAwareCompare(plain(a.text), plain(b.text)) < 0; });
        title(rows == &with ? tr("Com tecla (%1)").arg(rows->size()) : tr("Sem tecla (%1)").arg(rows->size()));
        for (const auto& row : *rows) {
            auto* item = new QTreeWidgetItem(list, {row.text, row.command.isEmpty() ? row.key + tr("  (fixa)") : row.own && !row.key.isEmpty() ? row.key + tr("  (sua)") : row.key, row.group});
            item->setData(0, kCommand, row.command);
            if (row.command.isEmpty()) item->setForeground(1, list->palette().brush(QPalette::Disabled, QPalette::Text));
            if (!keep.isEmpty() && row.command == keep) list->setCurrentItem(item);
        }
    }
    if (with.isEmpty() && without.isEmpty() && !look.isEmpty()) title(tr("Nenhum comando com \"%1\".").arg(wanted.trimmed()));
}

void HotkeyDialog::fill() {
    for (int i = 0; i < tabs_->count(); ++i) fillList(qobject_cast<QTreeWidget*>(tabs_->widget(i)), tabs_->tabText(i).remove('&'), {});
    fillList(found_, {}, search_->text());
    follow();
}

void HotkeyDialog::follow() {
    auto* action = chosen();
    filling_ = true;
    key_->setKeySequence(action && !action->shortcuts().isEmpty() ? action->shortcuts().first() : QKeySequence());
    filling_ = false;
    hint();
    key_->setEnabled(action), save_->setEnabled(false);
    remove_->setEnabled(action && !action->shortcuts().isEmpty());
    usual_->setEnabled(action && hotkeys_->changed(action));
    all_->setEnabled(std::any_of(hotkeys_->commands().begin(), hotkeys_->commands().end(), [this](const auto& c) { return hotkeys_->changed(c.action); }));
    const auto* item = current() ? current()->currentItem() : nullptr;
    name_->setText(action ? Hotkeys::label(action) : item && item->flags().testFlag(Qt::ItemIsSelectable) ? tr("Tecla fixa do desenho: não muda.") : tr("Escolha um comando da lista."));
    say({});
}

void HotkeyDialog::apply(bool clear) {
    auto* action = chosen();
    if (!action) return;
    const auto key = clear ? QKeySequence() : key_->keySequence();
    if (const auto wrong = hotkeys_->refusal(key); !wrong.isEmpty() || (!clear && key.isEmpty())) return say(wrong, true);
    auto* other = hotkeys_->user(key, action);
    const QString name = Hotkeys::label(action), from = other ? Hotkeys::label(other) : QString();
    if (other && !confirm(tr("%1 já é de \"%2\". Passar a tecla para \"%3\"?").arg(Hotkeys::shown({key}), from, name))) return;
    hotkeys_->assign(action, key);
    fill();
    say(clear ? tr("\"%1\" ficou sem tecla.").arg(name) : other ? tr("%1 agora é de \"%2\". \"%3\" perdeu essa tecla.").arg(Hotkeys::shown({key}), name, from) : tr("%1 agora é de \"%2\".").arg(Hotkeys::shown({key}), name));
}

void HotkeyDialog::usual() {
    auto* action = chosen();
    if (!action) return;
    for (const auto& c : hotkeys_->commands())
        if (c.action == action)
            for (const auto& key : c.usual)
                if (auto* other = hotkeys_->user(key, action); other && !confirm(tr("%1 agora é de \"%2\". Devolver a \"%3\"?").arg(Hotkeys::shown({key}), Hotkeys::label(other), Hotkeys::label(action)))) return;
    hotkeys_->restore(action);
    fill(), say(tr("\"%1\" voltou à tecla original.").arg(Hotkeys::label(action)));
}
}
