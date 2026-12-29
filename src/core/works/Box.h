#pragma once
#include "core/slabs/Plate.h"

#include <array>
#include <functional>
#include <map>
#include <string>
#include <vector>

// Caixa de placas: paredes, fundo e tampa ligados pelas arestas. Cada aresta comum não sai do lugar
// (a placa vizinha a segura no plano dela) e gira igual para todas as placas que chegam nela. Apoiada
// no solo, a caixa afunda como corpo rígido e o fundo se deforma sobre as molas. Unidades SI.
namespace viga::works::box {

using Vector = std::array<double, 3>;

struct Panel {
    std::string name;
    int origin[3] = {0, 0, 0};     // índices nas malhas de X, Y e Z
    int axisU = 0, axisV = 1;      // 0 = X, 1 = Y, 2 = Z; a normal é u × v
    int cellsU = 0, cellsV = 0;    // elementos em cada direção
    slabs::PlateStiffness stiffness;
    // Lados v = 0, u = fim, v = fim e u = 0: presos pela placa vizinha, e girando junto com ela.
    std::array<bool, 4> held{true, true, true, true}, joined{true, true, true, true};
    double spring = 0;             // N/m³, contra a normal; só no fundo
};

struct Node {
    double u = 0, v = 0;           // da origem do painel
    double w = 0, mu = 0, mv = 0, muv = 0;  // na direção da normal; momento positivo traciona a face para onde ela aponta
};
struct Field {
    std::vector<Node> nodes;       // (cellsU + 1) por linha
    // Força por metro que o painel faz em cada lado preso, no sentido da normal. Nos cantos vale a do vizinho.
    std::array<std::vector<double>, 4> edge;
    std::array<double, 4> total{}; // N, somando o lado e sem as forças de canto
    std::vector<double> soil;      // Pa, para cima, em cada nó
};
struct Loading {
    // Pressão no sentido da normal do painel i, no ponto (u, v).
    std::function<double(std::size_t, double, double)> pressure;
    double weight = 0;             // N verticais, para baixo, fora das pressões: só no solo
    Vector moment{};               // e o momento deles em X e Y (força × posição), em [0] e [1]
};
struct Model {
    std::array<std::vector<double>, 3> grid;  // coordenadas em X, Y e Z
    std::vector<Panel> panels;
};
// Uma solução por carregamento; vazio se a caixa não se equilibra.
std::vector<std::vector<Field>> solve(const Model& model, const std::vector<Loading>& loads);
}
