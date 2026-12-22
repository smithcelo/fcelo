#pragma once
#include "core/model/StructuralModel.h"

#include <array>
#include <optional>
#include <string>
#include <vector>

// Análise linear de vigas pelo método da rigidez direta (Euler-Bernoulli,
// dois graus de liberdade por nó: v e rotação). Não depende da interface.
// Unidades SI. Sinais: ver docs/convencoes.md.
namespace viga::solver {

struct Reaction {
    model::NodeId node = 0;
    bool hasForce = false, hasMoment = false;  // direções restringidas
    double force = 0;                          // N, + para cima
    double moment = 0;                         // N·m, + anti-horário
};

struct Displacement {
    model::NodeId node = 0;
    double v = 0;                                 // m
    double rotationLeft = 0, rotationRight = 0;   // rad; só diferem em rótulas
};

// Trecho sem descontinuidades: cortante linear e momento parabólico.
struct Piece {
    model::ElementId element = 0;
    double x0 = 0, x1 = 0;  // coordenadas globais
    double v0 = 0;          // cortante em x0
    double q = 0;           // carga distribuída no trecho, + para cima
    double m0 = 0;          // momento fletor em x0
    double shear(double x) const { return v0 + q * (x - x0); }
    double moment(double x) const { return m0 + v0 * (x - x0) + q * (x - x0) * (x - x0) / 2; }
};

struct Extreme {
    double value = 0, x = 0;
};

struct Results {
    std::vector<Reaction> reactions;          // em ordem de X
    std::vector<Displacement> displacements;  // em ordem de X
    std::vector<Piece> pieces;                // em ordem de X
    Extreme maxShear, minShear, maxMoment, minMoment;
    std::vector<std::string> notes;           // avisos que não impedem o cálculo
};

// Ou há resultados, ou há pelo menos um motivo para não haver.
struct Analysis {
    std::optional<Results> results;
    std::vector<std::string> errors;
};

// Pontos em que o diagrama deve mostrar o valor: extremidades, saltos, mudanças
// de carga e extremos locais. side: -1 à esquerda de um salto, +1 à direita.
struct KeyPoint {
    double x = 0, value = 0;
    int side = 0;
};
std::vector<KeyPoint> keyPoints(const Results& results, bool moment);

// Matriz 4x4 por linhas, na ordem v1, θ1, v2, θ2.
std::array<double, 16> elementStiffness(double ei, double length);

Analysis analyze(const model::StructuralModel& model);
}
