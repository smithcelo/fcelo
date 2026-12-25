#pragma once
#include "core/drawing/Drawing.h"
#include "core/slabs/SlabDesign.h"

#include <string>
#include <vector>

// Detalhe da punção de um pilar, em 1:25 numa prancha 1:50: planta com os conectores e os contornos
// C' e C'', corte com os conectores e as barras contra o colapso progressivo.
namespace viga::drawing {
Drawing punchingDrawing(const slabs::SlabColumn& column, const std::vector<slabs::SlabSteel>& steel, const std::string& name);
}
