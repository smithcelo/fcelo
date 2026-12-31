#pragma once
#include "core/drawing/Drawing.h"
#include "core/steel/Fabrication.h"

#include <vector>

// Fabricação do aço: a elevação de cada tesoura com as posições, as cotas e as emendas, e as listas de corte.
namespace viga::drawing {
int trussScale(const metal::ShopTruss& t);                  // 25 ou 50
Drawing trussDrawing(const metal::ShopTruss& t);            // em cm, já na escala da vista (1:25 sai com o dobro do tamanho)
Drawing trussTable(const metal::ShopTruss& t);              // as posições, com comprimento e massa
std::vector<Drawing> shopTables(const metal::Shop& shop);   // peças soltas, plano de corte e observações
}
