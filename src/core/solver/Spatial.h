#pragma once
#include "core/model/StructuralModel.h"
#include "core/results/Results3d.h"

#include <optional>
#include <string>
#include <vector>

// Pórtico espacial pelo método da rigidez direta: seis graus de liberdade por
// nó, Euler-Bernoulli nas duas flexões e torção de Saint-Venant. Só linear.
namespace viga::solver {

// Eixos locais de uma barra, em coordenadas da tela (X, Y, Z): x do início ao
// fim, y na altura da seção, z na largura.
struct LocalAxes {
    model::Point3 x, y, z;
};
LocalAxes localAxes(const model::StructuralModel& model, model::ElementId element);

struct SpatialAnalysis {
    std::optional<Results3d> results;
    std::vector<std::string> errors;
};

// O peso próprio, se pedido, já deve estar entre as cargas.
SpatialAnalysis analyzeSpatial(const model::StructuralModel& model, double torsionStiffness = 1.0);
}
