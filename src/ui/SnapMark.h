#pragma once
#include "visualization/Coordinates.h"

#include <QIcon>
#include <QPainter>
#include <QString>
#include <functional>

// O símbolo e o nome de cada encaixe, iguais nas vistas 2D e 3D e na lista de opções.
namespace viga::ui {
QString snapName(view::Snap kind);  // "Meio da barra"
QString snapHelp(view::Snap kind);
void drawSnapMark(QPainter& p, QPointF at, view::Snap kind);
QIcon snapIcon(view::Snap kind);
// "nó N7", "meio de V3", "interseção de V3 e V5"... vazio fora de um encaixe.
QString snapText(const model::StructuralModel& m, const view::Placed& at);
// Linhas tracejadas até os nós com que o ponto está alinhado.
void drawGuides(QPainter& p, const view::Placed& at, const std::function<QPointF(model::Point3)>& screen);
// Texto ao lado do cursor, sem sair do desenho.
void drawSnapNote(QPainter& p, QPointF at, const QString& text, QSizeF area);
}
