#pragma once
#include "core/model/StructuralModel.h"
#include "core/solver/Solver.h"
#include "visualization/Camera.h"

#include <QColor>
#include <QLineF>
#include <QPainter>
#include <QPolygonF>
#include <optional>

// Desenho e área clicável dos apoios e cargas. Tamanhos fixos em pixels.
namespace viga::ui {
// facing: para onde o desenho aponta (StructuralModel::supportFacing).
void drawSupport(QPainter& p, QPointF node, model::Support s, model::Facing facing);
QString supportName(model::Support s);
QRectF supportArea(QPointF node, model::Support s, model::Facing facing);
void drawHinge(QPainter& p, QPointF node);
// Ligações liberadas nas pontas de uma barra (momento, cortante, normal).
void drawReleases(QPainter& p, QPointF end, QPointF inward, unsigned release);
// Ligação semirrígida: mola em espiral junto à ponta da barra.
void drawSpring(QPainter& p, QPointF end, QPointF inward);
// Setas das forças de reação e arco do momento.
void drawReaction(QPainter& p, QPointF node, const solver::Reaction& reaction, bool above = false,
                  bool right = false);

struct LoadShape {
    int id = 0;
    QPolygonF outline;  // região clicável
    QRectF area;        // retângulo em volta dela
    QString text;       // valor com unidade
    QPointF textAt;
    QList<QLineF> lines;   // traços
    QList<QLineF> arrows;  // da cauda para a ponta
    std::optional<QPointF> moment;  // centro do arco
};
// Posição de cada carga; cargas distribuídas sobrepostas são empilhadas.
QList<LoadShape> loadShapes(const model::StructuralModel& m, const view::Camera& c);
// Cor e marca de cada natureza de carga; a permanente usa a cor normal, sem marca.
QColor actionColor(model::Action action, const QColor& permanent);
QString actionTag(model::Action action);
void drawLoad(QPainter& p, const model::Load& load, const LoadShape& shape, const QColor& color);
}
