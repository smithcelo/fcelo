#pragma once
#include "core/building/Length.h"
#include "core/slabs/Slabs.h"
#include "core/solver/Solver.h"
#include "core/solver/Spatial.h"

#include <map>
#include <memory>
#include <string>
#include <vector>

// Uso interno do cálculo e das combinações: o modelo com as cargas das lajes e
// do peso próprio já transformadas em cargas de barra.
namespace viga::solver {

struct Expanded {
    model::StructuralModel model;      // sem lajes
    double slabLoad = 0;               // N levados das lajes às vigas
    double slabWeight = 0;             // dos quais, peso próprio
    double barWeight = 0;              // peso próprio das barras (N)
    std::string withoutWeight;         // barras cujo material não tem peso específico
    double stairLoad = 0, stairWeight = 0, stairGround = 0;  // N: às vigas, peso próprio e direto no solo
    double elevatorLoad = 0;           // N, com o impacto
    double workLoad = 0, workWeight = 0;  // N: reservatórios elevados e consolos
    int meshed = 0;                    // lajes calculadas por malha
    int joints = 0;                    // pontas de viga com ligação flexibilizada
    bool slabs = false, stairs = false, weighted = false;
    std::vector<std::vector<model::NodeId>> diaphragms;  // vazio se a opção está desligada
    Beds beds;                         // radier e sapata corrida, com a opção ligada
    slabs::FlatFrames frames;          // lajes lisas, com a opção ligada
    building::LongFloor longest;         // o maior piso sem junta
    std::map<int, int> slabOf;         // carga acidental vinda de laje -> laje
    std::vector<std::string> errors;
};

// O que fazer além dos esforços e deslocamentos.
struct SolveScope {
    bool stability = true;  // procurar flambagem abaixo das cargas atuais
    bool limits = true;     // avisos de tensão e flecha
    bool gammaZ = true;
    double lean = 0;        // guarda a flambagem do conjunto se o fator crítico ficar abaixo deste; 0 = não procura
    Strain strain;          // temperatura e retração desta combinação
    std::shared_ptr<SpatialShared> shared;  // rigidez reaproveitada entre combinações
};

// Como as lajes entram neste cálculo.
slabs::MeshOptions meshOf(const Options& options);
Expanded expand(const model::StructuralModel& model, const Options& options);
Analysis solveExpanded(const Expanded& expanded, const Options& options, const SolveScope& scope = {});
}
