#pragma once
#include "core/steel/Strength.h"

// Seção mista: perfil I de aço com a laje de concreto ligada a ele por pinos com cabeça (NBR 8800, anexo O da
// edição de 2008, como citado nos trabalhos de docs/conferencia.md). Momento positivo, viga biapoiada. Unidades SI.
namespace viga::metal {

inline constexpr double kGammaConcrete = 1.4, kGammaStud = 1.25, kGammaRebar = 1.15;

struct CompositeSection {
    Profile p;
    double fy = 250e6;
    double width = 0;    // largura efetiva
    double tc = 0;       // concreto acima da fôrma (a laje toda, se maciça)
    double hf = 0;       // altura das nervuras, entre o topo do aço e esse concreto
    double fck = 25e6;
    double modulus = 0;  // Ec secante; 0: 4760 √fck (MPa)
    double ec() const;
    double fcd() const { return fck / kGammaConcrete; }
    double steelForce() const { return p.area * fy / kGammaYield; }
    double slabForce() const { return 0.85 * fcd() * width * tc; }
    double full() const;  // Fhd: a força que os conectores passam com interação completa
};

// Um pino. rows: quantos numa mesma nervura, ou lado a lado na laje maciça.
struct StudFactors {
    double group = 1, place = 1;  // Rg e Rp
};
StudFactors studFactors(double deck, bool alongDeck, int rows);
double studCapacity(double diameter, double strength, double fck, double ec, const StudFactors& factors);

struct CompositeMoment {
    double value = 0;    // MRd
    double force = 0;    // no concreto
    double depth = 0;    // a: altura comprimida da laje
    double neutral = 0;  // yp: da face de cima do aço à linha neutra plástica; 0 se ela está na laje
    bool elastic = false;  // alma semicompacta: sem plastificar
    std::string error;
};
// shear: soma da resistência dos conectores entre a seção e o momento nulo.
CompositeMoment compositeMoment(const CompositeSection& s, double shear);
// Grau de interação mínimo para o vão dado (perfil de mesas iguais).
double minimumInteraction(double fy, double span);

struct Transformed {
    double inertia = 0;    // Itr, em aço
    double bottom = 0, top = 0;  // módulos na fibra de baixo do aço e na de cima do concreto, em aço
    double axis = 0;       // da face de baixo do aço à linha neutra
};
// slow: carga de longa duração, com a relação dos módulos vezes 3.
Transformed transformed(const CompositeSection& s, bool slow);
// Com interação parcial: Ia + √η (Itr − Ia).
double effectiveInertia(const CompositeSection& s, double interaction, bool slow);
double effectiveBottom(const CompositeSection& s, double interaction, bool slow);

// Corte ao longo da laje, junto à viga, por metro.
struct Sewing {
    double demand = 0;     // N/m
    double concrete = 0;   // o que o concreto leva sozinho
    double most = 0;       // esmagamento
    double steel = 0;      // m²/m de armadura atravessada, já com o mínimo
};
Sewing sewing(double force, double along, double thickness, double fck, double fyk = 500e6);
}
