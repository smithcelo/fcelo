#pragma once
#include "core/actions/Wind.h"
#include "core/building/TrussRoof.h"
#include "persistence/ProjectSerializer.h"

#include <functional>
#include <string>
#include <vector>

namespace viga::ui {

// Cobertura com tesouras pronta: monta, põe o vento, escolhe os perfis e cria as ligações, sem mexer no projeto aberto.
struct RoofRequest {
    building::TrussRoofPlan plan;
    bool wind = true;
    actions::WindSettings windSettings;
    bool size = true;    // escolher os perfis de aço
    bool joints = true;  // criar as ligações
    // Sapatas isoladas nos pilares de concreto, para a tensão admissível do solo (N/m²) e a profundidade da base (m).
    bool footings = true;
    double soil = 200e3, depth = 1.0;
};
struct RoofOutcome {
    std::string error;                 // vazio: project está pronto
    persistence::Project project;      // o projeto de partida com a cobertura
    building::TrussRoofBars bars;
    std::vector<std::string> notes;    // o que ficou por resolver, com o que fazer
    double steelMass = 0, jointMass = 0;  // kg
    int footings = 0;                  // criadas
    std::string footingSize;           // "S1 a S8: 1,20 x 1,60 m"
    int steelBars = 0, joints = 0, failing = 0;  // peças verificadas e as que não passam
    double worst = 0;                  // maior uso
    std::vector<std::pair<std::string, std::string>> sections;  // função e perfil escolhido
};
// Diz em que passo está; devolver falso para parar.
using RoofProgress = std::function<bool(const std::string&)>;
RoofOutcome makeRoof(const persistence::Project& base, const RoofRequest& request, const RoofProgress& progress = {});
}
