#pragma once
#include "core/concrete/Formulas.h"

#include <vector>

// Estados limites de serviço das vigas (NBR 6118:2023, 17.3.2 e 17.3.3): flecha com
// fissuração e fluência e abertura de fissuras. Unidades SI.
namespace viga::concrete {

inline constexpr double kSteelModulus = 210e9;
// Fluência a longo prazo, com a carga aplicada a 1 mês: Δξ = 2 − 0,68.
inline constexpr double kCreepGrowth = 1.32;

// Seção no estádio II (concreto só comprimido). A mesa, se houver, é a do lado
// comprimido; d e d2 medidos da face comprimida.
struct CrackedSection {
    double x = 0;        // linha neutra
    double inertia = 0;  // homogeneizada em concreto
};
CrackedSection crackedSection(double bw, Flange flange, double d, double steel, double d2, double steel2,
                              double alphaE);

// Branson: inércia equivalente com o momento de serviço ma e o de fissuração mr.
double equivalentInertia(double gross, double cracked, double ma, double mr);

// Abertura característica: a menor das duas expressões de 17.3.3.2.
// ratio: aço / área de concreto que envolve as barras.
double crackWidth(double diameter, double stress, double ratio, double fctm);

// Um vão da viga em serviço (combinação quase permanente).
struct ServiceSpan {
    std::vector<int> elements;
    double x0 = 0, x1 = 0;
    bool cantilever = false;
    double elastic = 0;       // da análise, com a seção bruta
    double moment = 0, cracking = 0;  // no ponto crítico e o de fissuração
    double inertiaRatio = 1;  // Ic / Ieq
    double creep = kCreepGrowth;      // αf
    double total = 0, limit = 0;
    double camber = 0;        // contraflecha descontada (já limitada a vão/350)
    double net() const { return total - camber; }
    bool ok() const { return net() <= limit * (1 + 1e-6); }
};

struct Crack {
    double x = 0, moment = 0;  // de serviço (frequente)
    double stress = 0;         // no aço
    double width = 0;
};
}
