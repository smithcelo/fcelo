#pragma once
#include "core/drawing/Drawing.h"
#include "core/steel/Member.h"

// Viga mista: corte com a laje, os conectores e a armadura de costura, e a viga ao comprido com o espaçamento.
namespace viga::drawing {
Drawing compositeDrawing(const metal::MemberDesign& design, bool sewn = true);  // sewn: com a costura em planta  // vazio se a viga não é mista
}
