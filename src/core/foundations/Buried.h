#pragma once
#include "core/foundations/FootingDesign.h"

// O trecho enterrado do pilar. O nó do apoio é o topo da sapata; num galpão montado até a 0.63.0, ele ficava no nível do chão, com a
// base mais funda, e o momento da força horizontal nesse trecho não chegava à sapata.
namespace viga::foundations {

// Maior distância entre o apoio e o topo da sapata dele, com o chão na cota ground (0 se não passa de 12 cm), e as sapatas em que há
// trecho faltando.
struct Gap {
    double height = 0;
    std::vector<int> footings;
};
Gap buriedGap(const model::StructuralModel& m, double ground);

// Continua para baixo os pilares dessas sapatas, todos até a mesma cota, e leva junto apoio e sapata. Devolve o motivo se não der; aí o
// modelo não muda.
std::string lowerSupports(model::StructuralModel& m, const Gap& gap);

inline constexpr double kLeastHeight = 0.40;  // altura mínima das sapatas do galpão
// A menor sapata isolada que atende com a base uma altura abaixo do apoio, que está a buried do chão. Cresce até não escorregar
// sozinha; em slides, diz se precisou.
model::Footing fitFooting(const model::StructuralModel& m, model::Footing f, const Loads& loads, double buried, bool* slides = nullptr, double least = kLeastHeight);
}
