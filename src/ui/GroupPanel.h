#pragma once
#include "ui/Document.h"

#include <QWidget>

class QLabel;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;

// Conjuntos de peças: os que o programa mantém sozinho (por tipo, por pavimento e por seção) e os
// do usuário. A caixa mostra ou oculta no desenho; escolher vários na lista cruza os conjuntos.
// Tudo continua sendo calculado.
namespace viga::ui {
class GroupPanel : public QWidget {
    Q_OBJECT
public:
    explicit GroupPanel(Document* document, QWidget* parent = nullptr);
    // Cria um grupo com as peças selecionadas e deixa o nome pronto para digitar.
    void createGroup();
    QTreeWidgetItem* itemOf(const QString& key) const;  // nulo se não existe

private:
    void refresh();
    void updateButtons();
    QStringList chosen() const;  // chaves das linhas escolhidas
    int own() const;             // o grupo do usuário escolhido, se for um só; senão, 0

    Document* document_;
    QTreeWidget* list_;
    QPushButton *assign_, *drop_, *select_, *only_, *all_, *rename_, *remove_;
    QLabel* hint_;
    bool filling_ = false;
};
}
