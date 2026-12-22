#pragma once
#include "core/model/StructuralModel.h"
#include "core/solver/Solver.h"
#include "visualization/Camera.h"

#include <QPainter>
#include <optional>

// Desenho e área clicável dos apoios e cargas. Tamanhos fixos em pixels.
namespace viga::ui {
// O símbolo segue os travamentos: trava só em X gira 90° para o lado.
// side: -1 extremidade esquerda, 1 direita, 0 meio.
void drawSupport(QPainter& p, QPointF node, model::Support s, int side);
QString supportName(model::Support s);
QRectF supportArea(QPointF node, model::Support s, int side);
void drawHinge(QPainter& p, QPointF node);
// Seta abaixo do apoio e, se houver, arco do momento de reação.
void drawReaction(QPainter& p, QPointF node, const solver::Reaction& reaction);

struct LoadShape {
    int id = 0;
    QRectF area;   // região clicável
    QString text;  // valor com unidade
};
// Posição de cada carga; cargas distribuídas sobrepostas são empilhadas.
QList<LoadShape> loadShapes(const model::StructuralModel& m, const view::Camera& c);
void drawLoad(QPainter& p, const model::Load& load, const LoadShape& shape, const QColor& color);
}
