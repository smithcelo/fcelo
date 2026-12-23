#pragma once
#include "core/model/StructuralModel.h"
#include "core/results/Results.h"
#include "core/results/Results3d.h"
#include "core/solver/Options.h"

#include <array>
#include <optional>
#include <string>
#include <vector>

// Análise de vigas e pórticos planos pelo método da rigidez direta
// (Euler-Bernoulli, três graus de liberdade por nó: u, v e rotação): linear,
// segunda ordem, grandes deslocamentos e flambagem. Não depende da interface.
// Unidades SI. Sinais: ver docs/convencoes.md.
namespace viga::solver {

// Ou há resultados, ou há pelo menos um motivo para não haver.
// Barra que participa de um modo de flambagem já ultrapassado.
struct Overload {
    model::ElementId element = 0;
    double axial = 0;     // N de compressão aplicada, positivo
    double critical = 0;  // N em que a barra flamba com este padrão de cargas
};

// As cargas passam da carga crítica de flambagem elástica (fator <= 1).
struct Stability {
    double factor = 0;  // menor fator crítico
    std::vector<Overload> bars;
};

struct Analysis {
    std::optional<Results> results;
    std::vector<std::string> errors;
    // Estrutura 3D: os resultados vêm aqui, e "results" fica vazio.
    std::optional<Results3d> spatial;
    // Verificado em todo tipo de análise, mesmo que ela não chegue a resultados.
    std::optional<Stability> overload;
};

// Parte de flexão, 4x4 por linhas, na ordem v1, θ1, v2, θ2 (eixos locais).
std::array<double, 16> elementStiffness(double ei, double length);

Analysis analyze(const model::StructuralModel& model, const Options& options = {});
}
