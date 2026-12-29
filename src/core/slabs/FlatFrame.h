#pragma once
#include "core/model/StructuralModel.h"

#include <array>
#include <memory>
#include <vector>

// Laje lisa no pórtico: a rigidez da placa vista pelos pilares sem viga que a seguram. Entre eles, a
// laje trabalha como a viga de um pórtico e trava o prédio contra o vento (NBR 6118, 14.7.8). A placa é
// a mesma de Plate.h, com o pilar como um bloco rígido do tamanho da seção dele e as demais bordas
// soltas: as vigas que houver não contam aqui, porque já estão no pórtico.
namespace viga::slabs {

// Fração de EI da laje, já fissurada (15.7.3). Vale sempre: com a laje mais mole, os pilares levam mais.
inline constexpr double kSlabCracked = 0.3;

struct FlatFrame {
    double z = 0;
    std::vector<model::NodeId> nodes;  // os pilares, em ordem
    // 3n × 3n por linhas, já com kSlabCracked, em (w para baixo, dw/dX, dw/dY) de cada nó.
    std::vector<double> stiffness;
};
using FlatFrames = std::shared_ptr<const std::vector<FlatFrame>>;

// Os pisos com pelo menos dois pilares sem viga.
std::vector<FlatFrame> flatFrames(const model::StructuralModel& m);

// O que o vento faz num piso, numa combinação última: os movimentos dos pilares que a laje segura, na
// ordem de FlatFrame, e o que a combinação tem de permanente e de acidental.
struct Swing {
    std::string title;
    double z = 0;
    double dead = 1.4, live = 1.4;  // fatores, para a punção
    double scale = 1;               // o que falta para os movimentos serem de cálculo
    std::vector<double> moved;      // 3n
};

// Momentos por metro (de cálculo, em módulo, já com o de torção) para as barras paralelas a X e a Y, o
// pior de todos os casos. Sobre um pilar e na linha dele, o da face mais solicitada.
struct SwingField {
    std::vector<double> xs, ys;
    std::vector<std::array<double, 2>> peak;  // (nx + 1) × (ny + 1), linha a linha em x
    std::array<double, 2> at(double x, double y) const;
    struct Pillar { std::array<double, 4> box; };  // x0, x1, y0, y1
    std::vector<Pillar> pillars;
    // Força para baixo e força × excentricidade em X e Y que a laje passa a mais a cada pilar.
    std::vector<model::NodeId> nodes;
    std::vector<std::vector<std::array<double, 3>>> given;  // por caso e por pilar
};
SwingField swingField(const model::StructuralModel& m, double z, const std::vector<const Swing*>& cases);
}
