#pragma once
#include "ui/Document.h"

#include <QWidget>

class QCheckBox;
class QComboBox;
class QLineEdit;
class QSpinBox;

namespace viga::ui {
// Faixa com as opções da colagem; só aparece enquanto ela está em andamento.
class PasteBar : public QWidget {
    Q_OBJECT
public:
    explicit PasteBar(Document* document, QWidget* parent = nullptr);
    // Número digitado sobre o desenho: vai para o campo de distância.
    void type(const QString& text);

signals:
    void done();  // confirmada ou cancelada: o foco volta ao desenho

private:
    void refresh();
    void confirm();
    Document* document_;
    QComboBox* axis_;
    QLineEdit* distance_;
    QSpinBox* copies_;
    QCheckBox *loads_, *supports_;
};
}
