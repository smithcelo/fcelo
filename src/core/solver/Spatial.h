#pragma once
#include "core/model/StructuralModel.h"
#include "core/results/Results3d.h"
#include "core/foundations/Beds.h"
#include "core/slabs/FlatFrame.h"

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// Pórtico espacial pelo método da rigidez direta: seis graus de liberdade por
// nó, Euler-Bernoulli nas duas flexões e torção de Saint-Venant. Linear,
// segunda ordem (P-Delta), flambagem elástica e vibração livre.
namespace viga::solver {

// Fundações elásticas ligadas ao prédio; vazio: apoios que não cedem.
using Beds = std::shared_ptr<const std::vector<foundations::Bed>>;

// Eixos locais de uma barra, em coordenadas da tela (X, Y, Z): x do início ao
// fim, y na altura da seção, z na largura.
struct LocalAxes {
    model::Point3 x, y, z;
};
LocalAxes localAxes(const model::StructuralModel& model, model::ElementId element);

// O que não depende das cargas (rigidez fatorada e a conferência de mecanismos),
// guardado entre cálculos do mesmo modelo: as combinações só trocam as cargas.
struct SpatialShared;
std::shared_ptr<SpatialShared> sharedSpatial();

struct SpatialSettings {
    AnalysisType type = AnalysisType::Linear;  // LargeDisplacement não existe em 3D
    double torsionStiffness = 1.0;
    bool planar = false;                 // estrutura 2D: trava Y e os giros fora do plano
    bool physicalNonlinearity = false;   // NBR 6118, 15.7.3
    double plumb = 0, bow = 0;           // imperfeições, só na P-Delta
    int plumbAxis = 0;                   // 0 = X, 1 = Y
    bool checkStability = true;          // procura flambagem abaixo das cargas atuais
    double lean = 0;                     // e a do conjunto abaixo deste fator, em Results3d::lean; 0 = não procura
    double gammaF = 1.4;                 // coeficiente das cargas no γz
    bool gammaZ = true;
    // Nós que se movem como um corpo rígido no plano horizontal (lajes).
    std::vector<std::vector<model::NodeId>> diaphragms;
    bool rigidJoints = false;            // trechos rígidos nos nós
    Beds beds;                           // radier e sapata corrida
    Strain strain;                       // temperatura e retração
    // Lajes lisas no pórtico: só contra o que não é carga vertical. O efeito das permanentes e
    // acidentais fica como sem elas, porque a malha da laje já o calculou.
    slabs::FlatFrames frames;
    std::shared_ptr<SpatialShared> shared;  // vazio: cada cálculo faz tudo
};

struct SpatialAnalysis {
    std::optional<Results3d> results;
    std::vector<std::string> errors;
    std::optional<Stability> overload;
};

// O peso próprio, se pedido, já deve estar entre as cargas.
SpatialAnalysis analyzeSpatial(const model::StructuralModel& model, const SpatialSettings& settings);
SpatialAnalysis analyzeSpatial(const model::StructuralModel& model, double torsionStiffness = 1.0);

struct VibrationSettings {
    int modes = 6;
    double loadsAsMass = 1.0;  // fração das cargas verticais para baixo que vira massa
    bool planar = false;
    double torsionStiffness = 1.0;
    bool physicalNonlinearity = false;
    bool diaphragm = false;    // as lajes como diafragma rígido
    bool slabMesh = false;     // cargas das lajes pela malha
    bool rigidJoints = false;
    Beds beds;
    slabs::FlatFrames frames;
};

struct VibrationMode {
    double frequency = 0;                 // Hz
    std::array<double, 3> massShare{};    // fração da massa em X, Y e Z
    std::vector<Piece3d> pieces;          // forma, com o maior deslocamento igual a 1
};

struct Vibration {
    std::vector<VibrationMode> modes;
    double totalMass = 0;  // kg
    std::vector<std::string> errors, notes;
};

// As barras têm sempre a massa do próprio peso; o modelo vem sem cargas de peso
// próprio somadas.
Vibration vibrate(const model::StructuralModel& model, const VibrationSettings& settings);
}
