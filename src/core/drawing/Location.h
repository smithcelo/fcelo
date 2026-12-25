#pragma once
#include "core/drawing/Sheets.h"

// Planta de locação: os pilares e as fundações em planta, com eixos, cotas entre eles, cotas
// acumuladas desde a origem e os quadros de coordenadas. A origem é o cruzamento do primeiro eixo
// de cada direção. Unidades das pranchas.
namespace viga::drawing {

struct Location {
    std::vector<Drawing> blocks;  // a planta e, depois, os quadros
    int scale = 50;               // 1:50, 1:100 ou 1:200, o que couber numa A1
    double x0 = 0, y0 = 0;        // a origem, no modelo (m)
    std::vector<double> axesX, axesY;  // a partir da origem (m)
};
// Sem blocos se nenhum pilar chega a um apoio.
Location locationPlan(const SheetData& data);
}
