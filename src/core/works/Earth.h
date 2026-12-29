#pragma once
#include "core/works/Work.h"

#include <vector>

// Empuxo de terra e de água num plano vertical. Unidades SI; ângulos em graus.
namespace viga::works {

inline constexpr double kWater = 10e3;  // N/m³

// Coeficientes sobre a tensão vertical efetiva. slope: terreno; friction: δ entre a terra e a parede.
double rankineActive(double phi, double slope = 0);   // ao longo do terreno
double coulombActive(double phi, double slope, double friction);  // parede vertical
double rankinePassive(double phi);
double atRest(double phi, double slope = 0);

struct Push {
    double coefficient = 0;  // K
    double tilt = 0;         // ângulo do empuxo com a horizontal, em graus
};
Push pushOf(const model::RetainingWall& w);

// Pressões horizontais por profundidade, medidas da superfície do terreno. Retas entre os pontos.
struct Depth {
    double z = 0, earth = 0, surcharge = 0, water = 0;
    double total() const { return earth + surcharge + water; }
};
// depth: até onde vai; water: altura da água acima desse fundo. A tração da coesão é desprezada.
std::vector<Depth> pressures(const model::RetainingWall& w, double depth, double water);

struct Thrust {
    double force = 0, moment = 0;  // N/m e, em relação ao fundo, N·m/m
};
enum class Share { Earth, Surcharge, Water, All };
// Do topo até a profundidade z, com o momento em relação a ela.
Thrust thrust(const std::vector<Depth>& diagram, double z, Share share = Share::All);
}
