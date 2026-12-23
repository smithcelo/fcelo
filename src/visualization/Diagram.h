#pragma once
#include "core/combinations/Combinations.h"
#include "core/solver/Solver.h"
#include "visualization/Camera.h"

#include <QFontMetricsF>
#include <QList>
#include <QPainter>
#include <QPainterPath>
#include <QStringList>

// Diagramas na tela, desenhados em relação a cada barra. Cortante e normal
// positivos ficam no lado +y local (acima de uma viga); o momento é desenhado
// no lado tracionado (positivo abaixo).
namespace viga::ui {
enum class Plot { Structure, Shear, Moment, Axial, Deformed, Rotation, Buckling, Detailing };

struct DiagramLabel {
    QString text;
    QRectF box;
    QPointF point;  // ponto do diagrama a que o valor se refere
    QPointF base;   // ponto correspondente na barra
    double value = 0, x = 0;
    bool extreme = false;  // máximo ou mínimo
};

struct DiagramLayout {
    QPainterPath area;
    bool filled = true;  // a linha elástica é só uma linha
    double pixels = 0;   // pixels por unidade SI da grandeza desenhada
    QList<DiagramLabel> labels;
    QStringList title;
};

// scale 1 = maior valor com kDiagramHeight pixels.
inline constexpr double kDiagramHeight = 90;
// name: como cada barra é chamada nos textos.
DiagramLayout layoutDiagram(const model::StructuralModel& model, const solver::Results& results, Plot plot,
                            const view::Camera& camera, double scale, const QFontMetricsF& font, int mode = 0);
// A faixa entre o maior e o menor esforço das combinações últimas. Os trechos são
// os de results.
DiagramLayout layoutEnvelope(const model::StructuralModel& model, const solver::Results& results,
                             const solver::Envelope& envelope, Plot plot, const view::Camera& camera, double scale,
                             const QFontMetricsF& font);
QColor diagramColor(Plot plot);
}
