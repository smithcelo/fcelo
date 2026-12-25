#pragma once
#include "core/concrete/Schedule.h"
#include "core/drawing/Drawing.h"
#include "core/slabs/SlabDesign.h"

#include <string>
#include <vector>

// Detalhe da punção de um pilar, em 1:25 numa prancha 1:50: planta com os conectores e os contornos
// C' e C'', corte com os conectores e as barras contra o colapso progressivo.
namespace viga::drawing {
// pieces: a relação de aço, de onde vem o número das barras que atravessam o pilar.
// raft: o pilar está em cima da laje, que é tracionada embaixo.
Drawing punchingDrawing(const slabs::SlabColumn& column, int slab, const std::vector<concrete::Piece>& pieces, const std::string& name, bool raft = false);
}
