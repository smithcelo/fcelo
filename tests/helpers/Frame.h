#pragma once
#include "core/model/StructuralModel.h"

// Monta pórticos planos regulares para os testes (pilares, vigas, apoios, cargas).
namespace viga::model {

inline constexpr int kMaxBays = 20, kMaxStoreys = 30;

struct FrameSpec {
    std::vector<double> spans;    // vãos, da esquerda para a direita (m)
    std::vector<double> heights;  // alturas dos pavimentos, de baixo para cima (m)
    Support base = kFixed;
    int material = 0, columnSection = 0, beamSection = 0;  // 0 = não definido
    double beamLoad = 0;    // carga distribuída nas vigas, positiva para baixo (N/m)
    double floorForce = 0;  // força horizontal em cada pavimento, positiva para a direita (N)
};

// Substitui a geometria, os apoios, as rótulas e as cargas; mantém materiais e
// seções. Se o pedido for recusado, devolve o motivo e nada muda.
std::optional<std::string> buildFrame(StructuralModel& model, const FrameSpec& spec);
}
