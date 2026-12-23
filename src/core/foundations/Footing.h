#pragma once
#include "core/model/Ids.h"

namespace viga::model {

// Sapata isolada retangular, de altura constante, centrada no pilar que nasce no
// nó de apoio. O nó fica no topo da sapata. Unidades SI (m, N, Pa).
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
