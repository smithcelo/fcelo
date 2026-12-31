#pragma once
#include "core/concrete/Cutting.h"
#include "core/model/StructuralModel.h"

#include <set>
#include <string>
#include <vector>

// Para a serralheria: cada tesoura soldada com as suas posições e comprimentos de corte, as peças soltas e quantas
// barras de perfil comprar. Os comprimentos das tesouras são os reais, já com o recuo das diagonais dentro do banzo;
// os das outras barras vão de nó a nó, menos as terças, que descontam a folga entre as pontas. Unidades SI.
namespace viga::metal {

struct ShopPiece {
    std::string mark;             // "1", "2"... na tesoura; "TE1", "MF2", "CV1", "BR1" nas soltas
    std::string profile, material;
    int length = 0;               // mm
    int each = 0, total = 0;      // por tesoura e na obra toda
    double mass = 0;              // kg de uma
    std::string ends;             // como cortar as pontas, se não for no esquadro
    std::vector<int> segments;    // mm: a peça maior que a barra comercial sai em pedaços, soldados de topo
    std::vector<int> bars;        // do modelo, na primeira tesoura
};

struct ShopPoint {
    double x = 0, y = 0;          // no plano da tesoura: x ao longo do vão, y para cima
};
struct ShopLine {                 // uma peça no desenho
    int piece = 0;                // posição em pieces
    bool chord = false;
    ShopPoint a, b;               // o eixo, de ponta a ponta
    ShopPoint open;               // unitário para o lado aberto do U
    double back = 0, front = 0;   // do eixo à face da alma e às bordas das mesas
    double sheet = 0;
    std::vector<double> joints;   // emendas, a partir de a (m)
};
struct ShopNode {
    ShopPoint at;
    int node = 0;
    std::vector<std::string> links;  // ligações do nó: "LG3"
};
struct ShopTruss {
    std::string mark;             // "TS1"
    int count = 0;
    std::vector<std::string> places;  // onde ficam: "Y = 5,00"
    std::vector<std::vector<int>> bars;  // barras do modelo de cada uma; a primeira é a desenhada
    std::vector<ShopPiece> pieces;
    std::vector<ShopLine> lines;
    std::vector<ShopNode> nodes;
    double span = 0, height = 0;
    double mass = 0;              // kg de uma, sem as chapas
};
// O que comprar de um perfil.
struct ShopCut {
    std::string profile, material;
    int stock = 0;                // mm
    struct Line {
        int length = 0, quantity = 0;
        std::vector<std::string> marks;
    };
    std::vector<Line> lines;      // da maior para a menor
    concrete::CutPlan plan;       // comprimentos e sobras em mm
    double net = 0, bought = 0;   // kg
};
struct Shop {
    std::vector<ShopTruss> trusses;
    std::vector<ShopPiece> loose;
    std::vector<ShopCut> cuts;
    std::vector<std::string> notes;
    bool empty() const { return trusses.empty() && loose.empty(); }
};

inline constexpr int kSaw = 3;             // mm perdidos em cada corte
inline constexpr double kLongStock = 12;   // m: laminados, e o que não cabe na barra comum

// stock: barra comercial dos perfis de chapa dobrada, tubos e cantoneiras (m). failing: barras que não passam; a tesoura
// que tem uma delas fica de fora, com aviso.
Shop shopOf(const model::StructuralModel& m, double stock, const std::set<int>& failing = {});
}
