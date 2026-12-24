#pragma once
#include "core/model/Ids.h"

#include <array>
#include <vector>

namespace viga::model {

// Ponto em planta, medido a partir do nó de referência da laje (corners[0]).
using PlanPoint = std::array<double, 2>;

// Laje maciça. A comum é um retângulo apoiado em vigas nos quatro lados, definido pelos
// quatro nós de canto. A de contorno livre (outline) pode ser em L, em balanço ou ter borda
// sem viga, com lados paralelos a X e Y; só corners[0] vale, como referência. Unidades SI
// (m, N/m²).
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
    std::vector<PlanPoint> outline;                // vazio: o retângulo dos quatro nós
    std::vector<std::vector<PlanPoint>> openings;  // vãos dentro da laje
    double edgeLoad = 0;     // permanente nas bordas sem viga (N/m): guarda-corpo, mureta
    bool freeform() const { return !outline.empty(); }
    // Só a malha calcula esta laje; as charneiras exigem o retângulo cheio.
    bool needsMesh() const { return freeform() || !openings.empty() || edgeLoad > 0; }
    void copyShape(const Slab& other) {
        corners = other.corners, outline = other.outline, openings = other.openings;
    }
    bool operator==(const Slab&) const = default;
};
}
