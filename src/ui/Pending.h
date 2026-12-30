#pragma once
#include "ui/Document.h"

#include <QSet>
#include <QString>
#include <QWidget>
#include <vector>

class QLabel;
class QPushButton;
class QTreeWidget;

namespace viga::ui {
// O que falta para a estrutura toda atender: tudo o que o programa verificou e não passou, e o
// que ainda não foi feito, com o que fazer em cada caso.
struct Pending {
    enum class Level { Fails, Todo, Attention };
    enum class Target { None, Bars, Nodes, Slabs, Footings, Stairs, Works, Joints };
    Level level = Level::Fails;
    QString piece, problem, advice;
    Target target = Target::None;
    QSet<int> ids;
};
std::vector<Pending> pendingItems(const Document& document);
// Separa "problema: o que fazer" das mensagens das verificações.
std::pair<QString, QString> splitAdvice(const QString& failure);

// Aba com a lista. "Ir até a peça" seleciona e enquadra; "Abrir" leva à janela dela.
class PendingPanel : public QWidget {
    Q_OBJECT
public:
    explicit PendingPanel(Document* document, QWidget* parent = nullptr);
    void refresh();
    int count() const { return static_cast<int>(items_.size()); }
    const std::vector<Pending>& items() const { return items_; }

signals:
    void countChanged(int fails, int others);
    void goTo(const viga::ui::Pending& item);
    void open(const viga::ui::Pending& item);

private:
    const Pending* current() const;
    Document* document_;
    std::vector<Pending> items_;
    QTreeWidget* list_;
    QLabel* summary_;
    QPushButton *go_, *open_;
};
}
