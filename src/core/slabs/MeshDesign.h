#pragma once
#include "core/slabs/Floor.h"
#include "core/slabs/SlabDesign.h"

// Dimensionamento das lajes calculadas por malha. Uso interno de designSlabs.
namespace viga::slabs {
void designMeshed(const model::StructuralModel& m, const FloorSolution& floor, const std::vector<SlabDesign*>& slabs,
                  double gammaG, double gammaQ, const std::vector<Swing>& swings = {});
}
