#pragma once
#include "core/model/StructuralModel.h"

#include <string>
#include <vector>

// Pavimento-tipo: pisos com as mesmas vigas, lajes e cargas. Mexer em um deles muda os outros. Os
// pilares, as escadas, os poços de elevador, os apoios e o vento ficam de fora.
namespace viga::building {

struct FloorInfo {
    double z = 0;
    int beams = 0, slabs = 0, loads = 0;
    int type = 0;  // 0 = nenhum
};
// Cotas com vigas ou lajes, de baixo para cima.
std::vector<FloorInfo> floors(const model::StructuralModel& m);

// O que muda num piso para ele ficar igual a outro.
struct FloorChange {
    int beamsAdded = 0, beamsRemoved = 0, beamsChanged = 0;
    int slabsAdded = 0, slabsRemoved = 0, slabsChanged = 0;
    int loadsAdded = 0, loadsRemoved = 0;
    int details = 0;  // detalhamentos de viga
    bool any() const { return beamsAdded || beamsRemoved || beamsChanged || slabsAdded || slabsRemoved || slabsChanged || loadsAdded || loadsRemoved || details; }
};
FloorChange difference(const model::StructuralModel& m, double from, double to);
// Deixa o piso "to" igual ao "from". O que já é igual continua com o mesmo número.
FloorChange copyFloor(model::StructuralModel& m, double from, double to, std::vector<std::string>& problems);

// Depois de uma mudança, leva para os outros pisos de cada tipo o que foi mexido em um deles. Se
// vários foram mexidos, as mudanças se somam; na mesma viga, fica a maior seção.
struct Synced {
    int floors = 0;                     // pisos que acompanharam
    std::vector<std::string> notes;     // piso que saiu do tipo, por exemplo
    std::vector<std::string> problems;  // o que não pôde ser repetido, e por quê
};
Synced syncFloors(const model::StructuralModel& before, model::StructuralModel& next);

// Vigas iguais em outros pisos do mesmo tipo, com as barras na mesma ordem das de "bars"; vazio se o
// tipo tem armadura separada por piso, a não ser que steelOnly seja falso.
struct Twin {
    double z = 0;
    std::vector<model::ElementId> bars;
};
std::vector<Twin> twins(const model::StructuralModel& m, const std::vector<model::ElementId>& bars, bool steelOnly = true);
}
