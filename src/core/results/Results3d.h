#pragma once
#include "core/model/Ids.h"
#include "core/results/Results.h"

#include <array>
#include <string>
#include <vector>

// Resultados do cálculo 3D (linear). Unidades SI.
namespace viga::solver {

// Esforços nos eixos locais da barra: x ao longo dela, y na altura da seção, z
// na largura. Mz é a flexão principal (positivo traciona a face de baixo, como
// no 2D), My a flexão lateral, T a torção.
enum class Effort { Axial, ShearY, ShearZ, Torsion, MomentY, MomentZ };
inline constexpr int kEfforts = 6;

// Trecho sem descontinuidades: polinômios em h = s − s0.
struct Piece3d {
    model::ElementId element = 0;
    double s0 = 0, s1 = 0;
    std::array<std::array<double, 6>, kEfforts> effort{};
    std::array<std::array<double, 6>, 3> displacement{};  // u, v, w (eixos locais)
    double at(Effort quantity, double s) const;
    std::array<double, 3> moved(double s) const;
};

// Componentes nos nós, nesta ordem: X, Y, Z (da tela) e giros/momentos em X, Y,
// Z. X e Z seguem a regra da mão direita; Y é positivo no sentido anti-horário
// visto de frente, como no desenho 2D.
using Six = std::array<double, 6>;
inline constexpr const char* kForceNames[] = {"FX", "FY", "FZ", "MX", "MY", "MZ"};

struct Reaction3d {
    model::NodeId node = 0;
    std::array<bool, 6> restrained{};
    Six value{};
};

struct Displacement3d {
    model::NodeId node = 0;
    Six value{};  // m e rad
};

struct Span {
    double max = 0, min = 0;
    double atMax = 0, atMin = 0;  // onde ocorrem, em m a partir do nó inicial
};

// Extremos de um elemento.
struct Member3d {
    model::ElementId element = 0;
    std::array<Span, kEfforts> effort{};
    double deflection = 0;  // maior deslocamento (m)
};

struct Results3d {
    std::vector<Reaction3d> reactions;          // em ordem de nó
    std::vector<Displacement3d> displacements;  // em ordem de nó
    std::vector<Member3d> members;              // em ordem de elemento
    std::vector<Piece3d> pieces;                // em ordem de elemento e de s
    double maxDisplacement = 0;                 // m
    model::ElementId maxDisplacementElement = 0;
    double selfWeight = 0;                      // N somados pelo peso próprio
    std::vector<std::string> notes;
    // Verificações de limites (core/results/Checks), como no plano.
    std::vector<StressWarning> stressWarnings;
    std::vector<DeflectionWarning> deflectionWarnings;
    std::vector<DeflectionWarning> spans;  // todos os vãos verificados
    int stressChecked = 0, spansChecked = 0;
};
}
