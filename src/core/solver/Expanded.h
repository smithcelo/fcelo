#pragma once
#include "core/solver/Solver.h"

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
    bool slabs = false, weighted = false;
    std::vector<std::string> errors;
};

// O que fazer além dos esforços e deslocamentos.
struct SolveScope {
    bool stability = true;  // procurar flambagem abaixo das cargas atuais
    bool limits = true;     // avisos de tensão e flecha
    bool gammaZ = true;
};

Expanded expand(const model::StructuralModel& model, const Options& options);
Analysis solveExpanded(const Expanded& expanded, const Options& options, const SolveScope& scope = {});
}
