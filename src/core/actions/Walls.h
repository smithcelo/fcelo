#pragma once
#include "core/model/StructuralModel.h"

#include <array>
#include <optional>
#include <string>
#include <vector>

// Paredes sobre vigas: peso por área da NBR 6120:2019 (tabela 2) vezes a altura.
namespace viga::actions {

struct Masonry {
    const char* name;
    double thickness;                // cm, do bloco
    std::array<double, 3> weight;    // N/m² com 0, 1 e 2 cm de revestimento por face
};
const std::vector<Masonry>& masonryTable();

struct WallSettings {
    double weight = 0;               // N/m² de parede
    double height = 0;               // m; 0 = até a viga do nível de cima
    double openings = 0;             // fração descontada por portas e janelas
    std::string name;                // tipo da alvenaria, para a lista de materiais
};

// Do topo desta viga ao fundo da viga do nível de cima; vazio no último nível.
std::optional<double> wallHeight(const model::StructuralModel& m, model::ElementId beam);

struct WallReport {
    std::vector<std::string> errors;
    int created = 0;
    double total = 0;                // N
};
// Troca a parede que o programa tenha posto nas vigas indicadas. Se alguma não
// puder receber a parede, nada muda.
WallReport applyWalls(model::StructuralModel& m, const std::vector<model::ElementId>& beams, const WallSettings& s);
// Tira as paredes postas pelo programa. Devolve quantas.
int removeWalls(model::StructuralModel& m, const std::vector<model::ElementId>& beams);
}
