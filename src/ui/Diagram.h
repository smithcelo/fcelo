#pragma once
#include "core/solver/Solver.h"
#include "visualization/Camera.h"

#include <QFontMetricsF>
#include <QList>
#include <QPainter>
#include <QPainterPath>
#include <QStringList>

// DEC e DMF na tela. O cortante positivo fica acima da viga; o momento é
// desenhado no lado tracionado (positivo abaixo).
namespace viga::ui {
enum class Plot { Structure, Shear, Moment };

struct DiagramLabel {
    QString text;
    QRectF box;
    QPointF point;  // ponto do diagrama a que o valor se refere
    double value = 0, x = 0;
    bool extreme = false;  // máximo ou mínimo
};

struct DiagramLayout {
    QPainterPath area;
    QList<DiagramLabel> labels;
    QStringList title;
};

// scale 1 = maior valor com kDiagramHeight pixels.
inline constexpr double kDiagramHeight = 90;
DiagramLayout layoutDiagram(const solver::Results& results, Plot plot, const view::Camera& camera,
                            double scale, const QFontMetricsF& font);
QColor diagramColor(Plot plot);
}
