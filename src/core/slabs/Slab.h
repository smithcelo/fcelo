#pragma once
#include "core/model/Ids.h"

#include <array>

namespace viga::model {

// Laje maciça retangular, apoiada em vigas nos quatro lados e definida pelos
// quatro nós de canto. Unidades SI (m, N/m²).
struct Slab {
    int id = 0;
    std::array<NodeId, 4> corners{};
    int material = 0;
    double thickness = 0.10;
    double finishes = 1000;  // cargas permanentes além do peso próprio
    double live = 1500;      // sobrecarga de uso (NBR 6120)
    double cover = 0.025;
    double psi2 = 0.3;       // parcela da sobrecarga quase permanente
    double phi = 0;          // bitola das armaduras; 0 = o programa escolhe
    int group = 0;           // grupo de exibição
    bool operator==(const Slab&) const = default;
};
}
