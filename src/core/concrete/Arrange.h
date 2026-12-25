#pragma once
#include <vector>

// Onde fica cada barra longitudinal na seção da viga. Regras de obra: os cantos do estribo
// primeiro; a 2ª camada começa pelas pernas do estribo, onde há em que amarrar; as barras de cima
// ficam no prumo das de baixo; e sobra um vão para a agulha do vibrador. Unidades em metros.
namespace viga::concrete {

struct Slot {
    double diameter = 0;
    double across = 0;  // centro, da face esquerda da alma (negativo ou maior que bw: na mesa)
    double edge = 0;    // centro à face armada
    int layer = 1;
    bool web = true;
};

struct BarPattern {
    std::vector<Slot> bars;   // na ordem em que entram: as últimas são as primeiras a parar
    // Pares simétricos (ou uma barra no eixo): quantas barras e que área há até o fim de cada um.
    std::vector<int> count;
    std::vector<double> reach;
    double area = 0, edge = 0;  // edge: centro de gravidade à face
    int layers = 0;
    bool tight = false;         // nem duas barras deixam o vão do vibrador
};

struct BarSpace {
    double bw = 0, cover = 0, stirrup = 0, aggregate = 0.019;
    double passage = 0;   // vão livre para o vibrador
    double outstand = 0;  // barras também na mesa: quanto ela passa da alma de cada lado
    int most = 0;         // barras por camada na alma, no máximo; 0 = quantas couberem
    double clear(double diameter) const;     // entre barras de uma camada
    double between(double diameter) const;   // entre camadas
};

// Quantas barras de uma bitola cabem numa camada, dentro da alma; menos de 2: nenhuma.
int barsInRow(const BarSpace& space, double diameter);
// Arranjos com n barras iguais, do preferido ao último recurso: 5 onde cabem 4 dá 3 + 2 e, se
// faltar altura útil, 4 + 1. Vazio se passar de três camadas.
std::vector<BarPattern> patternsOf(const BarSpace& space, double diameter, int n);
// Arranjos com duas bitolas (thick > thin): as finas entre as grossas ou na 2ª camada, em ordem
// crescente de área.
std::vector<BarPattern> mixedPatterns(const BarSpace& space, double thick, double thin);
}
