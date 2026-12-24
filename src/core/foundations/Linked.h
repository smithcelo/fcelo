#pragma once
#include "core/foundations/FootingDesign.h"

// Sapatas com viga: a de divisa, com viga de equilíbrio, e a associada, com viga de rigidez.
namespace viga::foundations {
FootingDesign designLinked(const model::StructuralModel& m, const model::Footing& f, const Loads& loads);
std::optional<model::Footing> sizeLinked(const model::StructuralModel& m, model::Footing f, const Loads& loads,
                                         std::string* error);
}
