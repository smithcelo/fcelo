#pragma once
#include "ui/Document.h"

#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;

namespace viga::ui {
// Faixa com as opções de colar, espelhar e girar; só aparece enquanto ela está em andamento.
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
    void offer(Pasting::Mode mode);  // os textos de colar, espelhar ou girar
    std::optional<Pasting::Mode> mode_;
    QLabel *title_, *axisLabel_, *distanceLabel_, *copiesLabel_;
    QPushButton* yes_;
    QComboBox* axis_;
    QLineEdit* distance_;
    QSpinBox* copies_;
    QCheckBox *loads_, *supports_;
};
}
