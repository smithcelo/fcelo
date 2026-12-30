#pragma once
#include "core/drawing/Drawing.h"
#include "core/joints/JointDesign.h"

// Vistas de uma ligação metálica, em 1:5, 1:10 ou 1:20 conforme o tamanho, com cotas em milímetros.
namespace viga::drawing {
Drawing jointDrawing(const joints::JointDesign& design);
int jointScale(const joints::JointDesign& design);  // 5, 10 ou 20
}
