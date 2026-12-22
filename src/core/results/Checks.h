#pragma once
#include "core/model/StructuralModel.h"
#include "core/results/Results.h"

// Avisos de limite sobre os resultados: tensão normal contra a resistência do
// material e flecha contra vão/limite. Não são verificações de norma: não há
// coeficientes de segurança, cisalhamento nem estabilidade lateral.
namespace viga::solver {

void checkLimits(const model::StructuralModel& m, const Options& options, Results& r);

// O nó segura a viga formada por este elemento: apoio transversal ou pilar abaixo.
bool holds(const model::StructuralModel& m, model::NodeId node, model::ElementId beam);

}
