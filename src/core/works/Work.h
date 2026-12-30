#pragma once
#include "core/model/Ids.h"

#include <array>
#include <string>
#include <variant>

// Peças que não são barra, laje nem fundação do prédio: muro de arrimo, reservatório e consolo.
// Unidades SI; ângulos em graus.
namespace viga::model {

// Muro de arrimo em balanço (em L ou T invertido), com a terra de um lado.
struct RetainingWall {
    double length = 10;
    double height = 3;                 // do fundo da base ao topo do muro
    double top = 0.15, bottom = 0.25;  // espessura da parede em cima e embaixo
    bool frontBatter = false;          // a face inclinada é a livre, e não a da terra
    double toe = 0.60, heel = 1.20;    // da parede para fora (ponta) e para dentro da terra (talão)
    double base = 0.30;                // espessura da base
    double keyWidth = 0, keyDepth = 0; // dente sob a parede; 0 = sem
    double drop = 0;                   // topo do muro acima da terra
    double soil = 18e3, friction = 30, cohesion = 0;  // aterro: N/m³, graus e N/m²
    double slope = 0;                  // terreno acima do muro, em graus
    int pressure = 0;                  // 0 = ativo de Rankine, 1 = ativo de Coulomb, 2 = repouso
    double wallFriction = 0;           // δ de Coulomb
    double surcharge = 5e3;            // N/m² no terreno
    bool surchargeStays = false;       // permanente: também pesa sobre o talão nas verificações
    double line = 0;                   // N/m no topo do muro, permanente
    double water = 0, saturated = 20e3;  // altura da água atrás, do fundo da base; peso da terra encharcada
    bool uplift = true;                // a água também empurra a base para cima
    double baseFriction = 30, baseCohesion = 0;  // terreno sob a base
    double interface = 2.0 / 3;        // fração do ângulo de atrito que vale entre a base e o terreno
    double adhesion = 0;               // fração da coesão que vale ali
    double front = 0, passive = 0;     // terra na frente, do fundo da base, e fração do empuxo passivo que vale
    double frontSoil = 18e3;
    double bearing = 200e3;            // tensão admissível
    double safetyOver = 2.0, safetySlide = 1.5;
    double crack = 0.0003;
    double phi = 0;                    // bitola principal; 0 = automática
    bool operator==(const RetainingWall&) const = default;
};

// Reservatório de seção retangular, com uma ou duas células iguais lado a lado em X.
struct Tank {
    double lx = 3, ly = 3;             // por dentro, de cada célula
    double height = 2.5, water = 2.2;  // por dentro
    int cells = 1;
    bool middlePillars = true;         // com duas células: há pilares também sob a parede do meio
    double wall = 0.15, bottom = 0.15, lid = 0.10;
    bool covered = true;
    bool lidJoined = false;            // tampa concretada junto, engastada nas paredes
    int place = 0;                     // 0 = elevado sobre pilares, 1 = apoiado no solo, 2 = enterrado
    double hatch = 0.60;               // lado da abertura de visita na tampa, uma por célula; 0 = sem
    double wind = 0;                   // N/m²: pressão do vento × coeficiente de arrasto; só no elevado
    double finishes = 1e3, live = 1e3; // na tampa e no fundo (revestimento); na tampa (sobrecarga)
    double soil = 18e3, friction = 30, surcharge = 5e3;  // terra em volta
    double buried = 0;                 // altura de terra, do fundo da laje de baixo
    double groundwater = 0;            // altura do lençol, do fundo da laje de baixo
    double subgrade = 0, bearing = 150e3;  // kv; 0 = 120 × a tensão admissível
    double crack = 0.0002;
    double phi = 0;
    bool operator==(const Tank&) const = default;
};

// Consolo curto que sai de uma face do pilar.
struct Corbel {
    double width = 0.30;               // largura, a do pilar
    double column = 0.40;              // lado do pilar na direção do consolo
    double reach = 0.35;               // comprimento para fora do pilar
    double height = 0.45, edge = 0.25; // altura na face do pilar e na ponta
    double distance = 0.20;            // da face do pilar à força
    double plate = 0.15, plateWidth = 0.25;  // apoio, na direção do consolo e na largura
    double dead = 100e3, live = 40e3;  // N
    bool share = true;                 // força horizontal de 20% da vertical, sem outro valor
    double horizontal = 0;             // N, para fora, sem share
    bool hung = false;                 // a carga chega pendurada (indireta)
    int joint = 0;                     // com o pilar: 0 = concretado junto, 1 = junta rugosa, 2 = junta lisa
    double gammaN = 1.1;
    double phi = 0;
    bool operator==(const Corbel&) const = default;
};

enum class WorkKind { Wall, Tank, Corbel };

struct Work {
    int id = 0;
    // Posição: o nó de referência, se houver, mais o afastamento. Muro: fundo da base, na ponta, no
    // começo. Reservatório: canto do fundo, no eixo das paredes. Consolo: centro do pilar, no topo do
    // consolo.
    NodeId node = 0;
    double dx = 0, dy = 0, dz = 0;
    int direction = 0;                 // 0 = +X, 1 = +Y, 2 = −X, 3 = −Y: para onde fica a terra ou sai o consolo
    int material = 0;
    double cover = 0.03;
    bool toBuilding = true;            // reservatório elevado e consolo: a carga vai para a estrutura
    std::variant<RetainingWall, Tank, Corbel> data;
    WorkKind kind() const { return static_cast<WorkKind>(data.index()); }
    bool operator==(const Work&) const = default;
};
// "MA1", "RES1", "CON1".
std::string workName(const Work& w);
// Medidas e valores fora do que o programa cobre; vazio se estiver tudo certo.
std::string workError(const Work& w);
}
