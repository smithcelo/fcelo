#include "ui/SearchBox.h"

#include <QCompleter>
#include <QKeyEvent>
#include <QStringListModel>
#include <QTimer>

#include <algorithm>
#include <utility>

namespace viga::ui {
SearchBox::SearchBox(std::function<std::vector<Entry>()> entries, std::function<void()> leave, QWidget* parent)
    : QLineEdit(parent), source_(std::move(entries)), leave_(std::move(leave)), names_(new QStringListModel(this)) {
    setObjectName("search");
    setPlaceholderText(tr("Buscar peça ou comando (Ctrl+F)"));
    setClearButtonEnabled(true);
    setFixedWidth(230);
    auto* completer = new QCompleter(names_, this);
    completer->setFilterMode(Qt::MatchContains);
    completer->setCaseSensitivity(Qt::CaseInsensitive);
    completer->setMaxVisibleItems(12);
    setCompleter(completer);
    // Enter na lista avisa duas vezes (a caixa e a lista): vale a última, uma vez só.
    connect(completer, qOverload<const QString&>(&QCompleter::activated), this,
            [this](const QString& text) { later(text); });
    connect(this, &QLineEdit::returnPressed, this, [this] { later(text()); });
}

void SearchBox::open() {
    collect();
    setFocus(Qt::ShortcutFocusReason);
    selectAll();
}

void SearchBox::collect() {
    entries_ = source_();
    QStringList names;
    for (const auto& e : entries_) names << e.text;
    names_->setStringList(names);
}

void SearchBox::later(const QString& text) {
    const bool queued = !waiting_.isEmpty();
    waiting_ = text;
    if (!queued && !waiting_.isEmpty()) QTimer::singleShot(0, this, [this] { run(std::exchange(waiting_, {})); });
}

bool SearchBox::run(const QString& text) {
    const QString wanted = text.trimmed();
    if (wanted.isEmpty()) return false;
    collect();
    const Entry* found = nullptr;
    for (const auto& test : {std::function<bool(const QString&)>([&](const QString& n) {
                                 return n.compare(wanted, Qt::CaseInsensitive) == 0;
                             }),
                             std::function<bool(const QString&)>([&](const QString& n) {
                                 return n.startsWith(wanted, Qt::CaseInsensitive);
                             }),
                             std::function<bool(const QString&)>([&](const QString& n) {
                                 return n.contains(wanted, Qt::CaseInsensitive);
                             })}) {
        const auto at = std::find_if(entries_.begin(), entries_.end(), [&](const Entry& e) { return test(e.text); });
        if (at != entries_.end()) {
            found = &*at;
            break;
        }
    }
    if (!found) return false;
    const auto act = found->run;
    clear();
    leave_();
    act();
    return true;
}

void SearchBox::focusInEvent(QFocusEvent* event) {
    collect();
    QLineEdit::focusInEvent(event);
}

void SearchBox::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape) {
        clear();
        leave_();
        return;
    }
    QLineEdit::keyPressEvent(event);
}
}
