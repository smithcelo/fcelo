#pragma once
#include "core/foundations/FootingDesign.h"

// Radier: laje de espessura constante sobre solo de Winkler que não traciona, sob um ou mais
// pilares.
namespace viga::foundations {
FootingDesign designRaft(const model::StructuralModel& m, const model::Footing& f, const Loads& loads);
std::optional<model::Footing> sizeRaft(const model::StructuralModel& m, model::Footing f, const Loads& loads, std::string* error);
}
