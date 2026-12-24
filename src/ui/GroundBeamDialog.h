#pragma once
#include "ui/Document.h"

#include <QDialog>
#include <QSet>

class QComboBox;
class QLabel;
class QLineEdit;

namespace viga::ui {
// Vigas baldrame entre fundações vizinhas: seção, parede em cima e cobrimento.
class GroundBeamDialog : public QDialog {
    Q_OBJECT
public:
    explicit GroundBeamDialog(Document* document, QWidget* parent = nullptr);

private:
    void create();
    Document* document_;
    QSet<int> nodes_;  // apoios selecionados ao abrir; vazio = todos
    QComboBox* material_;
    QLineEdit *width_, *height_, *thickness_, *wallHeight_, *weight_, *cover_;
    QLabel* status_;
};
}
