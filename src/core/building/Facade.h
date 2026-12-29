#pragma once
#include "core/building/Columns.h"

#include <array>
#include <string>
#include <vector>

// Onde o pilar está no prédio (interno, na fachada, no canto, junto ao poço do elevador), pelos pisos
// em volta dele, e o alinhamento que costuma servir: a face de fora no mesmo plano do térreo ao topo.
// É uma sugestão; o que pode enganar a conta vai em "doubts".
namespace viga::building {

enum class Place {
    Inside,       // laje dos dois lados: centralizado
    Edge,         // um lado sem laje: fachada
    Corner,       // dois lados vizinhos sem laje
    InnerCorner,  // quina de um prédio em L: só um dos quatro cantos sem laje
    Shaft,        // encostado no poço do elevador
    Unknown       // não há piso em volta para saber
};

struct Position {
    Place place = Place::Unknown;
    // Face que fica no mesmo plano, em planta: x para a direita, y para cima (−1, 0 ou 1).
    std::array<int, 2> plan{};
    std::array<int, 2> faces{};  // o mesmo nos eixos da seção (BeamDetail::alignB e alignH)
    std::vector<std::string> doubts;
};

// Na mesma ordem das linhas.
std::vector<Position> positions(const model::StructuralModel& m, const std::vector<ColumnLine>& lines);
}
