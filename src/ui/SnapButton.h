#pragma once
#include "ui/Document.h"

#include <QToolButton>

class QAction;
class QCheckBox;

namespace viga::ui {
// Botão do rodapé: o clique liga e desliga o encaixe todo (F3); a seta abre a lista, com um item por tipo.
class SnapButton : public QToolButton {
    Q_OBJECT
public:
    explicit SnapButton(Document* document, QWidget* parent = nullptr);

private:
    void refresh();
    void all(bool on);
    Document* document_;
    std::vector<std::pair<view::Snap, QCheckBox*>> boxes_;
    QCheckBox* grid_ = nullptr;
};
}
