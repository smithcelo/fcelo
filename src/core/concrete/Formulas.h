#pragma once
#include "core/concrete/Params.h"

#include <string>
#include <vector>

// Fórmulas de concreto armado da ABNT NBR 6118:2023 para seção retangular em
// flexão simples, cortante pelo modelo I (estribos verticais) e ancoragem.
// Unidades SI (N, m, Pa). A Emenda 1:2026, que revisou o modelo I, os apoios e
// a suspensão, não foi incorporada: seu texto não foi consultado.
namespace viga::concrete {

inline constexpr double kMaxFck = 50e6;
// Dados fora dos limites cobertos; vazio se estiver tudo certo.
std::string paramError(const Params& p);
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

// Mesa do lado comprimido (seções T); bf = 0 ou bf <= bw é seção retangular.
struct Flange {
    double bf = 0, hf = 0;
};
// Área de aço para o momento de cálculo md >= 0; negativa se x/d passar de 0,45.
double requiredSteel(const Params& p, double bw, double d, double md, Flange flange = {});
// Momento resistente com a área dada, limitado a x/d = 0,45.
double resistingMoment(const Params& p, double bw, double d, double area, Flange flange = {});
// Armadura dupla: a seção trabalha em x/d = 0,45 e o que passa do momento desse limite
// vai para o aço dos dois lados. dc é a distância da armadura comprimida à face
// comprimida. Quando a simples basta, compression = 0.
struct DoubleSteel {
    double tension = 0, compression = 0;  // m²
};
DoubleSteel requiredDouble(const Params& p, double bw, double d, double dc, double md, Flange flange = {});
// Tensão na armadura comprimida com a linha neutra em x (0 se ela estiver acima do aço).
double compressedStress(const Params& p, double x, double dc);
// Momento resistente contando a armadura comprimida, limitado a x/d = 0,45.
double resistingDouble(const Params& p, double bw, double d, double area, double dc, double compressed,
                       Flange flange = {});
double neutralAxisRatio(const Params& p, double bw, double d, double area, Flange flange = {});  // x/d

// Torção (NBR 6118, 17.5): seção vazada equivalente ao retângulo bw × h.
// c1 é a distância do eixo da barra de canto à face.
struct Tube {
    double he = 0;    // espessura da parede
    double area = 0;  // Ae, dentro da linha média
    double width = 0, height = 0;  // lados da linha média (ue = 2 × soma)
    double perimeter() const { return 2 * (width + height); }
};
Tube torsionTube(double bw, double h, double c1);
double torsionCrushing(const Params& p, const Tube& tube);  // TRd2, bielas a 45°
double torsionRatioMinimum(const Params& p);                // ρ mínimo (estribo e longitudinal)

double shearConcrete(const Params& p, double bw, double d);    // Vc
double shearCrushing(const Params& p, double bw, double d);    // VRd2
double minimumStirrups(const Params& p, double bw);            // Asw/s mínimo (m²/m)
double requiredStirrups(const Params& p, double bw, double d, double vd);  // Asw/s (m²/m)

// Comprimento de ancoragem básico; boa = boa situação de aderência.
double anchorageLength(const Params& p, double diameter, bool good);
}
