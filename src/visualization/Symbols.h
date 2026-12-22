#pragma once
#include "core/model/StructuralModel.h"
#include "core/solver/Solver.h"
#include "visualization/Camera.h"

#include <QLineF>
#include <QPainter>
#include <QPolygonF>
#include <optional>

// Desenho e área clicável dos apoios e cargas. Tamanhos fixos em pixels.
namespace viga::ui {
// O símbolo segue os travamentos: trava só em X gira 90° para o lado.
// side: -1 extremidade esquerda, 1 direita, 0 meio (ou base de um pilar).
void drawSupport(QPainter& p, QPointF node, model::Support s, int side);
int supportSide(const model::StructuralModel& m, model::NodeId node);
QString supportName(model::Support s);
QRectF supportArea(QPointF node, model::Support s, int side);
void drawHinge(QPainter& p, QPointF node);
// Ligações liberadas nas pontas de uma barra (momento, cortante, normal).
void drawReleases(QPainter& p, QPointF end, QPointF inward, unsigned release);
// Ligação semirrígida: mola em espiral junto à ponta da barra.
void drawSpring(QPainter& p, QPointF end, QPointF inward);
// Setas das forças de reação e arco do momento.
void drawReaction(QPainter& p, QPointF node, const solver::Reaction& reaction);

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
void drawLoad(QPainter& p, const model::Load& load, const LoadShape& shape, const QColor& color);
}
