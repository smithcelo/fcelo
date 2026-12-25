#pragma once
#include "core/foundations/FootingDesign.h"

// Sapata corrida sob pilares alinhados: viga de rigidez sobre solo de Winkler, com abas rígidas.
namespace viga::foundations {
FootingDesign designStrip(const model::StructuralModel& m, const model::Footing& f, const Loads& loads);
std::optional<model::Footing> sizeStrip(const model::StructuralModel& m, model::Footing f, const Loads& loads, std::string* error);
}
