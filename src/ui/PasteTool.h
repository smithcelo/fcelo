#pragma once
#include "ui/Document.h"
#include "visualization/Coordinates.h"

#include <QPainter>
#include <QRectF>
#include <functional>

// Rotinas comuns aos desenhos 2D e 3D: a prévia da colagem, o deslocamento que o
// mouse indica e a seleção por janela.
namespace viga::ui {
using ScreenMap = std::function<QPointF(model::Point3)>;

// Deslocamento apontado. Travado em um eixo (ou no automático), o mouse vale pela
// projeção sobre ele; apontar para um nó leva o ponto de pega à coordenada dele.
// `loose` é o destino quando a direção é livre; spacing 0 desliga a grade.
model::Point3 pointedOffset(const Pasting& pasting, model::Point3 base, QPointF cursor, const ScreenMap& screen,
                            const std::optional<model::Point3>& node, const std::optional<model::Point3>& loose,
                            double spacing, bool upright = false);  // upright: o automático não escolhe a vertical

// Espelhar e girar: leva ao documento o que o mouse aponta, o ponto fixo ou a direção a partir dele.
void aim(Document& document, const view::Placed& at, QPointF cursor, const ScreenMap& screen, model::Point3 away);

void drawGhost(QPainter& p, const Document& document, const ScreenMap& screen);

bool segmentTouches(const QRectF& box, QPointF a, QPointF b);
// A janela arrastada: cheia quando vai da esquerda para a direita (só o que está
// inteiro dentro), tracejada no sentido contrário (tudo o que ela toca).
void drawWindow(QPainter& p, QPointF from, QPointF to);
}
