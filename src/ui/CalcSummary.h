#pragma once
#include "ui/Document.h"
#include "ui/Pending.h"

#include <QColor>
#include <QPushButton>

namespace viga::ui {
// Uma linha com o que o último cálculo fez: tempo, tamanho, o que foi verificado, o que não passa e o que ficou de fora.
struct CalcCounts {
    int bars = 0, combinations = 0;                 // no cálculo; 0 combinações: desligadas
    int beams = 0, columns = 0, slabs = 0, footings = 0, stairs = 0, steel = 0, joints = 0, works = 0;  // peças verificadas
    int fails = 0, todo = 0, attention = 0;         // itens de "O que falta"
    int unchecked = 0;                              // barras calculadas, mas sem verificação de resistência
};
CalcCounts calcCounts(const Document& document, const std::vector<Pending>& pending);
QString calcSummary(const CalcCounts& counts, double seconds);

class CalcSummary : public QPushButton {
    Q_OBJECT
public:
    explicit CalcSummary(Document* document, QWidget* parent = nullptr);
    void refresh(const std::vector<Pending>& pending);  // some enquanto não há resultado
    QString line() const { return line_; }
    QColor ink() const { return ink_; }  // vermelho: algo não passa; laranja: falta verificar; verde: tudo verificado e passa
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    Document* document_;
    QString line_;
    int calculation_ = 0;   // a que o tempo abaixo pertence
    double seconds_ = 0;
    QColor ink_;
};
}
