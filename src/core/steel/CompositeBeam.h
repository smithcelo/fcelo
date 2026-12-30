#pragma once
#include "core/model/StructuralModel.h"
#include "core/solver/Options.h"
#include "core/steel/Composite.h"
#include "core/steel/Rules.h"

#include <map>
#include <memory>
#include <string>
#include <vector>

// Viga mista no projeto: a laje de cada lado, os momentos de cada fase e as escolhas (conectores, armadura).
namespace viga::metal {

// Momentos em serviço ao longo de cada barra, por fase. Vêm de cálculos lineares à parte.
struct Stage {
    double at = 0;         // m, do nó inicial da barra
    double wet = 0;        // peso do aço e do concreto fresco
    double workers = 0;    // sobrecarga de obra, 1 kN/m²
    double permanent = 0;  // toda a permanente
    double live = 0;       // acidental
};
struct Stages {
    std::map<int, std::vector<Stage>> bars;
    double psi2 = 0.3;     // parte da acidental que dura
    std::string error;
};
// Alguma viga pede cálculo misto?
bool anyComposite(const model::StructuralModel& m);
Stages stagesOf(const model::StructuralModel& m, const solver::Options& options);

// A laje sobre a viga.
struct SlabOver {
    double left = 0, right = 0;        // o que ela colabora de cada lado
    bool freeLeft = false, freeRight = false;  // borda sem mais laje
    double thickness = 0, fck = 0;     // a menor delas
    std::string error;
};
// line: as barras em sequência; cada ponto é testado no meio dos trechos.
SlabOver slabOver(const model::StructuralModel& m, const std::vector<int>& line, double span);

struct CompositeDesign {
    CompositeSection section;
    SlabOver slab;
    double span = 0;
    int studs = 0, lines = 0, rows = 1;  // total na viga; posições; por posição
    double spacing = 0, first = 0;     // entre posições; da ponta à primeira
    int studsBefore(double at) const;  // entre o ponto e a ponta mais próxima
    double stud = 0, height = 0;       // diâmetro e altura do pino, já soldado
    double each = 0;                   // QRd
    double interaction = 0, least = 0; // no meio do vão; mínimo
    CompositeMoment moment;            // no momento máximo
    double wetMoment = 0, wetCapacity = 0;
    double wetSag = 0, permanentSag = 0, liveSag = 0, creepSag = 0, camber = 0, sag = 0, limit = 0;  // m
    double stress = 0;                 // na mesa de baixo, em serviço
    double frequency = 0;              // Hz
    Sewing sew;
    double bar = 0, barSpacing = 0, barLength = 0;  // armadura de costura
    int bars = 0;
    bool hairpin = false;              // na borda não cabe a ancoragem: grampo em volta do conector, duas pernas
};
// Um ponto do diagrama: posição e maior momento positivo de cálculo.
struct Demand {
    double at = 0, moment = 0;
};
// Escolhe os conectores (ou usa os digitados) e devolve a peça. error: por que a viga não pode ser mista.
struct CompositeChoice {
    CompositeDesign design;
    std::string error;
    std::vector<std::string> failures;
};
CompositeChoice designComposite(const Profile& p, const Steel& steel, const Composite& rules, const SlabOver& slab, double span,
                                const std::vector<Demand>& demands, const std::vector<Stage>& stages, double psi2, double sagRatio);
// Resistência na posição dada, com os conectores entre ela e a ponta mais próxima.
CompositeMoment momentAt(const CompositeDesign& d, double at);
}
