#pragma once
#include "core/concrete/Params.h"

#include <vector>

// Fórmulas de concreto armado da ABNT NBR 6118:2023 para seção retangular em
// flexão simples, cortante pelo modelo I (estribos verticais) e ancoragem.
// Unidades SI (N, m, Pa). A Emenda 1:2026, que revisou o modelo I, os apoios e
// a suspensão, não foi incorporada: seu texto não foi consultado.
namespace viga::concrete {

inline constexpr double kMaxFck = 50e6;
// Bitolas de barras longitudinais e de estribos (m).
const std::vector<double>& barDiameters();
const std::vector<double>& stirrupDiameters();
double barArea(double diameter);
double barMass(double diameter);  // kg/m

double fcd(const Params& p);
double fyd(const Params& p);
double fywd(const Params& p);  // limitado a 435 MPa
double fctm(double fck);
double fctd(const Params& p);  // fctk,inf / γc
// Tensão no bloco retangular de compressão: αc ηc fcd.
double blockStress(const Params& p);
double minimumRatio(double fck);  // ρmin de flexão

// Área de aço para o momento de cálculo md >= 0; negativa se x/d passar de 0,45.
double requiredSteel(const Params& p, double bw, double d, double md);
// Momento resistente com a área dada, limitado a x/d = 0,45.
double resistingMoment(const Params& p, double bw, double d, double area);
double neutralAxisRatio(const Params& p, double bw, double d, double area);  // x/d

double shearConcrete(const Params& p, double bw, double d);    // Vc
double shearCrushing(const Params& p, double bw, double d);    // VRd2
double minimumStirrups(const Params& p, double bw);            // Asw/s mínimo (m²/m)
double requiredStirrups(const Params& p, double bw, double d, double vd);  // Asw/s (m²/m)

// Comprimento de ancoragem básico; boa = boa situação de aderência.
double anchorageLength(const Params& p, double diameter, bool good);
}
