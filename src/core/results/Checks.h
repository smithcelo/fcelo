#pragma once
#include "core/model/StructuralModel.h"
#include "core/results/Results.h"
#include "core/results/Results3d.h"

// Avisos de limite sobre os resultados: tensão normal contra a resistência do
// material e flecha contra vão/limite. Não são verificações de norma: não há
// coeficientes de segurança, cisalhamento nem estabilidade lateral.
namespace viga::solver {

void checkLimits(const model::StructuralModel& m, const Options& options, Results& r);
// Em 3D a tensão soma N, Mz e My nos cantos da seção, e a flecha é o maior
// afastamento da barra em relação à corda, em qualquer direção transversal.
void checkLimits(const model::StructuralModel& m, const Options& options, Results3d& r);

// O nó segura a viga formada por este elemento: apoio transversal ou pilar abaixo.
bool holds(const model::StructuralModel& m, model::NodeId node, model::ElementId beam);
// Em 3D vale também a viga transversal apoiada dos dois lados do nó.
bool holdsInSpace(const model::StructuralModel& m, model::NodeId node, model::ElementId beam);

}
