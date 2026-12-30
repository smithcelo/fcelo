#pragma once
#include "core/concrete/Arrange.h"
#include "core/concrete/Design.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

// Interno do detalhamento de vigas: a armadura longitudinal de uma face, da escolha do arranjo na
// seção ao comprimento de cada barra e à ancoragem nos apoios extremos. Unidades SI.
namespace viga::concrete::detail {

// Esforços de cálculo de uma combinação em um ponto.
struct Acting {
    double m = 0, v = 0, n = 0;
    double t = 0, my = 0;  // torção e momento lateral (3D)
};

// Envoltória em um ponto da viga (valores de cálculo), com a combinação que manda.
struct Sample {
    double x = 0;
    double high = 0, low = 0;    // maior e menor momento (0 se não troca de sinal)
    double v = 0;                // o maior em módulo, com sinal
    double vHigh = 0, vLow = 0;
    double n = 0, tension = 0;   // n: o maior em módulo; tension: a maior tração
    double t = 0, my = 0;        // em módulo
    int highCase = 0, lowCase = 0, shearCase = 0;
    std::vector<Acting> cases;   // um por combinação
    double quasi = 0;                      // momentos de serviço
    double crackHigh = 0, crackLow = 0;
    double largest() const { return std::max(std::abs(high), std::abs(low)); }
    void add(const Acting& a) {
        const int index = static_cast<int>(cases.size());
        if (index == 0 || a.m > high) high = a.m, highCase = index;
        if (index == 0 || a.m < low) low = a.m, lowCase = index;
        if (index == 0 || std::abs(a.v) > std::abs(v)) v = a.v, shearCase = index;
        vHigh = index == 0 ? a.v : std::max(vHigh, a.v);
        vLow = index == 0 ? a.v : std::min(vLow, a.v);
        if (index == 0 || std::abs(a.n) > std::abs(n)) n = a.n;
        tension = std::max(tension, a.n);
        t = std::max(t, std::abs(a.t));
        my = std::max(my, std::abs(a.my));
        cases.push_back(a);
    }
};

struct Geometry {
    double length = 0, bw = 0, h = 0;
    double bf = 0, hf = 0;   // mesa (bf = bw em seção retangular)
    bool flangeTop = true;
    double beff = 0;         // largura colaborante
    double area = 0, inertia = 0, yBottom = 0, yTop = 0;
    bool slab = false;       // a mesa é a laje do piso: as barras continuam medidas pela alma
    double minimum = 0;      // área para a armadura mínima, se for outra que não area
    double model = 0;        // inércia da seção usada no cálculo dos esforços, se for outra
    bool flanged() const { return bf > bw * (1 + 1e-9); }
    double box() const { return slab ? bw : std::max(bf, bw); }
};

// Uma ponta da viga. known: apoiada em peça de largura conhecida, até onde as barras vão.
struct End {
    bool known = false;
    bool through = false;    // outra viga continua do outro lado
    double inner = 0, outer = 0;  // do nó às faces de dentro e de fora do apoio
    double lateral = 0;      // concreto ao lado do gancho, medido na normal ao plano dele
    double height = 0;       // altura da viga que segura; 0 em pilar
    double shear = 0, tension = 0, high = 0, low = 0;  // de cálculo, no apoio
    double from = 0, to = 0;  // vão extremo
    SupportKind kind = SupportKind::Point;
    model::ElementId element = 0;
};

struct Context {
    const Params& p;
    const std::vector<Sample>& samples;
    const Geometry& g;
    const std::vector<double>& torsion;  // m² por estação, em cada face (inferior e superior)
    double phiStirrup;
    double shift;       // al
    double endShear;    // maior Vd nas extremidades apoiadas de largura desconhecida
    double noise;       // momento desprezível (N·m)
    bool combined;      // normal alta ou momento lateral: flexão composta
    std::array<double, 2> extra;  // aço a mais, embaixo e em cima, pelas fissuras
    // Armadura dupla: o que a outra face pede de aço comprimido em cada estação, e a
    // distância do centro das barras de cada face à borda.
    std::array<std::vector<double>, 2> pressed;
    std::array<double, 2> edge;
    std::array<End, 2> ends;
    // Diagramas de momento já deslocados, embaixo e em cima: iguais para todas as bitolas.
    std::array<std::vector<double>, 2> moments;
    // Altura útil perdida pelas barras de baixo e de cima em cada estação; vazio se não há cruzamento.
    std::array<std::vector<double>, 2> sink;
    std::array<int, 2> most{};  // barras por camada, no máximo, embaixo e em cima; 0 = livre
};

// Uma face (inferior ou superior) armada com uma ou duas bitolas.
struct Layout {
    std::vector<Bar> bars;
    std::vector<double> required;  // m² por estação
    Option option;
    double d = 0;                  // altura útil no ponto mais armado
    std::vector<double> pressed;   // m² comprimidos que pede à outra face, por estação
    std::vector<EndAnchor> anchors;
    bool tight = false;            // nem duas barras deixam passar o vibrador
    bool anchored() const {
        return std::all_of(anchors.begin(), anchors.end(), [](const EndAnchor& a) { return a.ok; });
    }
};

inline constexpr double kHanger = 0.008;    // porta-estribos

int ceilCount(double area, double bar);
// Diagrama deslocado: em cada ponto vale o maior momento a até al de distância.
std::vector<double> shifted(const std::vector<Sample>& s, double al, bool positive);
// phi nos cantos; thin > 0: segunda bitola, mais fina.
Layout layout(const Context& c, Face face, double phi, double thin = 0);
}
