#pragma once
#include "core/model/Ids.h"

namespace viga::model {

// Isolated: sapata centrada no pilar. Boundary: sapata encostada na divisa, com viga de
// equilíbrio até um pilar interno. Combined: uma sapata para dois pilares, com viga de
// rigidez. PileCap: bloco sobre 1 a 5 estacas.
enum class FootingKind { Isolated, Boundary, Combined, PileCap };

// Fundação do pilar que nasce no nó de apoio. O nó fica no topo dela. Sapatas: retangulares,
// de altura constante. Unidades SI (m, N, Pa).
struct Footing {
    int id = 0;
    NodeId node = 0;
    int material = 0;
    double a = 1.0, b = 1.0;    // lados em X e em Y
    double h = 0.40;
    double depth = 1.0;         // da superfície do terreno até a base
    double soil = 200e3;        // tensão admissível, informada pelo usuário
    double soilWeight = 18e3;   // do aterro sobre a sapata (N/m³)
    double friction = 0.36;     // tan δ entre base e solo; 0 = não verificar o deslizamento
    double cover = 0.04;
    double phi = 0;             // bitola; 0 = o programa escolhe
    int group = 0;              // grupo de exibição
    // Coeficiente de reação vertical do solo (N/m³), para o recalque entrar no cálculo da
    // estrutura; 0 = apoio indeslocável.
    double subgrade = 0;

    FootingKind kind = FootingKind::Isolated;
    // Boundary: o pilar interno; a divisa fica do lado oposto a ele. Combined: o outro pilar.
    NodeId partner = 0;
    double gap = 0.025;     // folga entre a face do pilar e a divisa
    bool atLimit = false;   // Combined: o pilar do nó está na divisa, e a sapata não passa dele
    double shift = 0;       // Combined: do nó ao centro da sapata, no sentido do outro pilar
    // Viga de equilíbrio ou de rigidez. A altura vai do nó à base; h é a da aba.
    double beamWidth = 0.30, beamHeight = 0.60;
    // PileCap. Os lados a e b saem da disposição das estacas.
    int piles = 2;
    double pileDiameter = 0.30, pileLoad = 400e3;  // carga admissível de cada estaca
    double pileSpacing = 0.90;  // entre eixos; nas de 5, entre a central e as outras
    double pileEmbed = 0.05;    // quanto a estaca entra no bloco
    double pileMargin = 0.15;   // da face da estaca à face do bloco
    bool turned = false;        // gira a disposição 90°
    bool operator==(const Footing&) const = default;
};

// Molas que substituem as travas do apoio sobre a sapata (N/m e N·m/rad): base rígida
// sobre solo de Winkler. Só valem nas direções que o apoio trava.
struct SoilSpring {
    double vertical = 0;
    double aboutX = 0, aboutY = 0;
    bool operator==(const SoilSpring&) const = default;
};
}
