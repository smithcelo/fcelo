#pragma once
#include "core/model/Ids.h"

#include <array>

namespace viga::model {

// Escada de laje maciça, com degraus sobre a laje. O 1º lance parte de uma viga (ou do
// solo) e o último chega a outra. Medidas em planta pelos eixos das vigas. Unidades SI.
enum class StairShape { Straight, LShape, UShape };

struct Stair {
    int id = 0;
    // Partida: o canto direito do 1º lance, para quem sobe, no eixo da viga de partida.
    // Fica a (dx, dy) deste nó, que dá também a cota de saída.
    NodeId node = 0;
    double dx = 0, dy = 0;
    int direction = 0;          // para onde sobe o 1º lance: 0 = +X, 1 = +Y, 2 = -X, 3 = -Y
    StairShape shape = StairShape::Straight;
    bool left = true;           // L e U: vira para a esquerda de quem sobe
    double rise = 3.0;          // desnível total
    int risers1 = 17, risers2 = 0;  // espelhos de cada lance; reta sem patamar: risers2 = 0
    double tread = 0.28;        // piso do degrau
    double start = 0, end = 0;  // trechos planos entre o eixo da viga e o primeiro ou o último espelho
    double width1 = 1.2, width2 = 1.2;  // largura dos lances
    double landing = 1.2;       // comprimento do patamar (reta e U); na L ele é width2 × width1
    double gap = 0.1;           // U: folga entre os lances
    int carrier = 1;            // L: lance que segue pelo patamar até a viga; o outro se apoia nele
    bool ground = false;        // a partida se apoia no solo, e não numa viga
    int material = 0;
    double thickness = 0.15;
    double finishes = 1000, live = 3000;  // N/m² em planta
    double cover = 0.025;
    double psi2 = 0.4;
    double phi = 0;             // bitola principal; 0 = o programa escolhe
    int group = 0;              // grupo de exibição
    std::vector<int> moreGroups = {};  // os outros grupos dela
    bool operator==(const Stair&) const = default;
};

// Poço de elevador: vão sem laje, cercado de vigas, com as cargas do equipamento no topo.
struct Elevator {
    int id = 0;
    std::array<NodeId, 4> corners{};  // no piso que recebe as cargas
    double height = 0;          // altura do poço abaixo desse piso; 0 = até a cota mais baixa
    double machine = 0;         // N: máquina e quadro, permanente e sem impacto
    double suspended = 0;       // N: cabina, contrapeso e cabos, permanente
    double capacity = 0;        // N: passageiros ou carga, acidental
    double impact = 2;          // multiplica o que se move (suspended e capacity)
    int bearing = 0;            // 0 = quatro lados; 1 = os dois paralelos a X; 2 = os dois paralelos a Y
    int group = 0;
    std::vector<int> moreGroups = {};  // os outros grupos dela
    bool operator==(const Elevator&) const = default;
};
}
