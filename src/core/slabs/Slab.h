#pragma once
#include "core/model/Ids.h"

#include <array>
#include <string>
#include <vector>

namespace viga::model {

// Ponto em planta, medido a partir do nó de referência da laje (corners[0]).
using PlanPoint = std::array<double, 2>;

// Maciça; treliçada (vigotas com treliça, enchimento e capa, numa direção); ou nervurada
// moldada no local, em uma ou duas direções.
enum class SlabKind { Solid, Joist, Ribbed };

// Nervuras das lajes que não são maciças. A altura total é Slab::thickness.
struct Ribs {
    double width = 0.10;      // bw
    double spacing = 0.50;    // entre eixos
    double topping = 0.04;    // capa (mesa)
    int way = 0;              // 0 = no menor vão, 1 = paralelas a X, 2 = a Y, 3 = nas duas (só moldada)
    double filler = 150;      // peso do enchimento (N/m³): EPS 150, lajota 5000, molde retirado 0
    double solid = 0;         // faixa maciça junto dos apoios que as nervuras cruzam
    double camber = 0;        // contraflecha no meio do vão
    bool continuous = false;  // conta com a continuidade sobre as vigas
    std::string truss;        // treliça das vigotas, pelo nome; vazio = a que cabe na altura
    bool operator==(const Ribs&) const = default;
};

// A comum é um retângulo apoiado em vigas nos quatro lados, definido pelos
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
    std::vector<int> moreGroups = {};  // os outros grupos dela
    std::vector<PlanPoint> outline;                // vazio: o retângulo dos quatro nós
    std::vector<std::vector<PlanPoint>> openings;  // vãos dentro da laje
    double edgeLoad = 0;     // permanente nas bordas sem viga (N/m): guarda-corpo, mureta
    SlabKind kind = SlabKind::Solid;
    Ribs ribs;               // só nas treliçadas e nervuradas
    // Só nas maciças: 0 = apoiada em todos os lados com viga; biapoiada, sem contar com as lajes
    // vizinhas: 1 = vence o menor vão, 2 = o vão em X, 3 = o vão em Y.
    int way = 0;
    bool ribbed() const { return kind != SlabKind::Solid; }
    bool freeform() const { return !outline.empty(); }
    // Só a malha calcula esta laje; as charneiras exigem o retângulo cheio.
    bool needsMesh() const { return freeform() || !openings.empty() || edgeLoad > 0; }
    void copyShape(const Slab& other) {
        corners = other.corners, outline = other.outline, openings = other.openings;
    }
    bool operator==(const Slab&) const = default;
};
}
