#pragma once
#include "core/slabs/Slabs.h"

#include <QPainter>
#include <array>
#include <functional>

class QComboBox;

// Onde a laje se apoia: as escolhas da maciça e as setas do desenho.
namespace viga::ui {
// Itens com model::Slab::way como dado.
void addSlabBearings(QComboBox* box);
// Uma seta para cada lado que recebe a laje, do centro para fora. part: a maior parte da laje; at: da
// planta para a tela; label: tamanho do texto que fica no centro. Somem quando a laje fica pequena na tela.
void drawBearing(QPainter& p, const slabs::Rect& part, const std::array<bool, 4>& sides,
                 const std::function<QPointF(double, double)>& at, const QSizeF& label, const QColor& colour);
}
