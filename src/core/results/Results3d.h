#pragma once
#include "core/model/Ids.h"
#include "core/results/Results.h"

#include <array>
#include <optional>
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

// Uma forma de flambagem: só os deslocamentos dos trechos têm sentido, com o
// maior deles igual a 1.
struct Mode3d {
    double factor = 0;
    std::vector<Piece3d> pieces;
};

// Deslocamento lateral médio de um nível, em relação ao de baixo.
struct Storey3d {
    double z = 0, height = 0;
    double ux = 0, uy = 0;
    double driftX = 0, driftY = 0;
};

// Tração (N) que um piso rígido leva no corte mais puxado, na direção dada: é o que os pilares seguram
// quando ele quer encurtar.
struct FloorPull {
    double z = 0;
    int axis = 0;  // 0 = X, 1 = Y
    double force = 0, width = 0;  // width: do piso, na outra direção
    std::array<double, 4> box{};  // x0, x1, y0, y1: há mais de um piso separado na mesma cota
};

// Movimento dos pilares que uma laje lisa segura, além do que as cargas verticais já dão: por pilar de
// slabs::FlatFrame, w para baixo e as inclinações em X e Y.
struct FloorSwing {
    double z = 0;
    std::vector<double> moved;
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
    AnalysisType type = AnalysisType::Linear;
    bool rigidJoints = false;  // com a largura dos pilares: as vigas valem na face deles
    std::vector<Mode3d> modes;           // só na análise de flambagem
    std::vector<Compressed> compressed;  // idem
    std::vector<Storey3d> storeys;
    std::vector<FloorSwing> swings;      // só com as lajes lisas no pórtico
    std::vector<FloorPull> pulls;        // só com temperatura e retração
    std::optional<Results::FirstOrder> firstOrder;  // nas análises de 2ª ordem
    std::array<std::optional<GammaZ>, 2> gammaZ;
    // Flambagem do conjunto com estas cargas, se o fator crítico fica perto (SpatialSettings::lean); só as barras que mandam.
    std::optional<Stability> lean;
};
}
