#pragma once
#include <QEvent>
#include <QHeaderView>
#include <QTimer>
#include <QTreeWidget>
#include <algorithm>

namespace viga::ui {
// O QTreeWidget quebra o texto, mas não aumenta a linha: aqui a altura acompanha a largura das colunas.
inline void fitRows(QTreeWidget* tree) {
    for (int i = 0; i < tree->topLevelItemCount(); ++i) {
        auto* item = tree->topLevelItem(i);
        // A primeira coluna, estreita, fica numa linha só.
        int height = tree->fontMetrics().height();
        for (int c = 1; c < tree->columnCount(); ++c) {
            const QRect room(0, 0, std::max(40, tree->columnWidth(c) - 8), 4000);
            height = std::max(height, tree->fontMetrics().boundingRect(room, Qt::TextWordWrap, item->text(c)).height());
        }
        item->setSizeHint(0, QSize(tree->fontMetrics().horizontalAdvance(item->text(0)) + 14, height + 6));
    }
    tree->doItemsLayout();
}
class RowFitter : public QObject {
public:
    explicit RowFitter(QTreeWidget* tree) : QObject(tree), tree_(tree) {
        tree->viewport()->installEventFilter(this);
        connect(tree->header(), &QHeaderView::sectionResized, this, [this] { later(); });
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() == QEvent::Resize) later();
        return QObject::eventFilter(watched, event);
    }

private:
    // Depois que todas as colunas mudaram, e uma vez só.
    void later() {
        if (waiting_) return;
        waiting_ = true;
        QTimer::singleShot(0, this, [this] { waiting_ = false, fitRows(tree_); });
    }
    QTreeWidget* tree_;
    bool waiting_ = false;
};
inline void wrapRows(QTreeWidget* tree) {
    tree->setWordWrap(true);
    tree->setTextElideMode(Qt::ElideNone);
    new RowFitter(tree);
    fitRows(tree);
}
}
