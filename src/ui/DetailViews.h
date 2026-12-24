#pragma once
#include "core/concrete/Design.h"

#include <QWidget>

// Desenhos do detalhamento: a viga em elevação e a seção em um ponto.
namespace viga::ui {

// Elevação: armadura de cima, a viga com os estribos, a armadura de baixo (uma
// linha por posição, para ver o escalonamento) e a cobertura do diagrama de
// momentos. Um clique escolhe o ponto da seção.
class BeamElevation : public QWidget {
    Q_OBJECT
public:
    explicit BeamElevation(QWidget* parent = nullptr);
    void setDesign(const concrete::Design& design);
    void setCursorX(double x);
    double cursorX() const { return x_; }
    QPointF pointFor(double x) const;  // na linha da viga (para os testes)

signals:
    void picked(double x);

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;

private:
    double screenX(double x) const;
    concrete::Design design_;
    double x_ = 0;
    double beamTop_ = 0;
};

class SectionDrawing : public QWidget {
    Q_OBJECT
public:
    explicit SectionDrawing(QWidget* parent = nullptr);
    void setDesign(const concrete::Design& design, double x);
    QStringList lines() const;  // o que o desenho informa sobre o ponto
    int barsShown() const;

protected:
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;

private:
    void fitText();
    concrete::Design design_;
    double x_ = 0;
};

// Cores das faixas de aproveitamento (esforço / resistência).
QColor utilizationColor(double ratio);
QString barDescription(const concrete::Design& design, double x, concrete::Face face);
}
