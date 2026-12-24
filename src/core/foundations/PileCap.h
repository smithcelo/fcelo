#pragma once
#include "core/foundations/FootingDesign.h"

// Blocos rígidos sobre 1 a 5 estacas pelo método das bielas (Blévot).
namespace viga::foundations {

// Fórmulas do método para a carga n igual em todas as estacas. side: lado do pilar (nos de 3 a
// 5, a raiz da área). e: entre eixos; no de 5, entre as estacas de fora.
struct Struts {
    double slope = 0;                    // tangente do ângulo da biela com a horizontal
    double column = 0, pile = 0;         // tensões na biela junto ao pilar e à estaca
    double limitColumn = 0, limitPile = 0;
    double tie = 0;                      // força no tirante, por lado (2 estacas: na direção delas)
    double leastDepth = 0, mostDepth = 0;
};
Struts struts(int piles, double n, double e, double side, double columnArea, double pileArea, double d, double fcd);

FootingDesign designCap(const model::StructuralModel& m, const model::Footing& f, const Loads& loads);
std::optional<model::Footing> sizeCap(const model::StructuralModel& m, model::Footing f, const Loads& loads,
                                      std::string* error);
}
