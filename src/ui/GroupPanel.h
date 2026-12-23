#pragma once
#include "ui/Document.h"

#include <QWidget>
#include <map>

class QLabel;
class QListWidget;
class QPushButton;

// Grupos de barras: a caixa mostra ou oculta o grupo no desenho. Tudo continua
// sendo calculado.
namespace viga::ui {
class GroupPanel : public QWidget {
    Q_OBJECT
public:
    explicit GroupPanel(Document* document, QWidget* parent = nullptr);
    // Cria um grupo com as barras selecionadas e deixa o nome pronto para digitar.
    void createGroup();

private:
    void refresh();
    void updateButtons();
    int current() const;  // grupo da linha escolhida (negativo nos padrões); 0 sem linha
    std::map<int, int> counts() const;  // itens de cada grupo

    Document* document_;
    QListWidget* list_;
    QPushButton *assign_, *select_, *only_, *all_, *rename_, *remove_;
    QLabel* hint_;
};
}
