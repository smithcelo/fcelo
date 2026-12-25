#pragma once
#include "core/model/StructuralModel.h"

#include <array>
#include <string>
#include <vector>

// Onde a viga se apoia: o pilar ou a viga que a segura, com a largura real na direção dela.
// Unidades SI.
namespace viga::concrete {

enum class SupportKind { Point, Column, Beam };  // Point: apoio sem peça, de largura desconhecida

struct BeamSupport {
    double x = 0;            // ao longo da viga
    SupportKind kind = SupportKind::Point;
    model::ElementId element = 0;  // o pilar (o de baixo, se houver) ou a viga que segura
    // Do nó às faces do apoio, no sentido do começo e do fim da viga.
    double before = 0, after = 0;
    double side = 0;         // do eixo da viga à face lateral mais próxima do apoio; viga: muito
    double height = 0;       // altura da viga que segura; 0 em pilar
    double drop = 0;         // topo dela abaixo do piso
    bool through = false;    // do outro lado continua outra viga, no mesmo alinhamento
    double swing = 0;        // momento de cálculo que a viga passa ao nó (N·m)
    bool below = false;      // há pilar embaixo do nó
    double width() const { return before + after; }
};

// Contorno de um pilar em planta, a partir do prumo dos seus nós, já com o desvio de face
// alinhada. Vazio se a seção não tem medidas.
std::vector<std::array<double, 2>> columnPlan(const model::StructuralModel& m, model::ElementId column);

// O apoio no nó, para a viga "elements" que corre na direção way (unitária). width: largura da viga.
BeamSupport supportAt(const model::StructuralModel& m, model::NodeId node, const std::vector<model::ElementId>& elements,
                      const std::array<double, 2>& way, double width);

// Altura e topo (abaixo do piso) de uma viga; o topo vem do detalhamento gravado.
double beamDepth(const model::StructuralModel& m, model::ElementId beam);
double beamDrop(const model::StructuralModel& m, model::ElementId beam);
}
