#pragma once
#include "core/concrete/Column.h"
#include "core/foundations/FootingDesign.h"

#include <map>

// Arranques dos pilares nas fundações: uma barra para cada uma do primeiro lance, da mesma bitola
// e na mesma posição. Descem até a armadura de baixo e se apoiam nela com um pé de 90°; para cima,
// passam o traspasse. Unidades SI.
namespace viga::foundations {

// Preenche starters e starterMass de um projeto pronto; pilar sem detalhamento que atenda fica sem.
void addStarters(const model::StructuralModel& m, const model::Footing& f, const std::map<int, concrete::ColumnDesign>& columns,
                 FootingDesign& design);
}
