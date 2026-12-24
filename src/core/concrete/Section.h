#pragma once
#include "core/concrete/Params.h"

#include <array>
#include <optional>
#include <vector>

// Seção de concreto armado em flexão composta oblíqua, pelo equilíbrio de
// deformações da NBR 6118 (17.2.2): domínios de deformação e aço elastoplástico.
// Concreto: bloco retangular com a linha neutra paralela a um lado do retângulo;
// parábola-retângulo com ela inclinada, no L e no círculo. z é a largura e y a
// altura, com a origem no centro de gravidade do concreto. Mz positivo comprime
// o lado +y; My, o +z. Unidades SI; força normal positiva é compressão.
namespace viga::concrete {

struct SteelBar {
    double z = 0, y = 0, area = 0;
};

struct Section2d {
    std::vector<std::array<double, 2>> outline;  // contorno (z, y), em sequência
    std::vector<SteelBar> bars;
    // A largura diminui em direção à borda comprimida em alguma posição da linha neutra (seção
    // em L): sem o bloco retangular em nenhuma direção.
    bool narrowing = false;
    // Seção circular: diâmetro. A compressão é integrada pelo diagrama parábola-retângulo.
    double diameter = 0;
};

Section2d rectangleSection(double b, double h);
Section2d circleSection(double diameter);
// L com a aba vertical de altura h, a horizontal de largura b e a espessura t, encontrando-se
// no canto de baixo à esquerda.
Section2d angleSection(double b, double h, double t);

struct Resultant {
    double n = 0, mz = 0, my = 0;
};

// Esforços resistentes com a linha neutra a uma profundidade x da borda mais
// comprimida; angle vai de +y (0) para +z (π/2) e indica o lado comprimido.
Resultant resultant(const Params& p, const Section2d& section, double angle, double depth);

// Normal máxima (compressão) e mínima (tração, negativa) que a seção resiste.
std::array<double, 2> axialLimits(const Params& p, const Section2d& section);

// Contorno de interação Mz × My na normal dada. Vazio se a normal não cabe.
std::vector<std::array<double, 2>> interaction(const Params& p, const Section2d& section, double n,
                                               int points = 72);

// Atuante / resistente para (Nd, Mz, My): 1 é o limite. Valores grandes quando
// nem a normal cabe.
double capacityRatio(const Params& p, const Section2d& section, double n, double mz, double my,
                     int points = 144);
// O mesmo, mais rápido, para seção e armadura simétricas nos dois eixos.
double symmetricRatio(const Params& p, const Section2d& section, double n, double mz, double my);
// O mesmo para a seção circular com barras em anel, com o momento resultante.
double roundRatio(const Params& p, const Section2d& section, double n, double moment);

// O mesmo, com o contorno já calculado.
double contourRatio(const std::vector<std::array<double, 2>>& contour, double mz, double my);

// Contornos para uma faixa de normais. Entre dois níveis interpola em linha reta: o
// domínio de resistência é convexo, então o valor fica do lado seguro.
class InteractionTable {
public:
    InteractionTable(const Params& p, const Section2d& section, double least, double most, int points = 72);
    std::vector<std::array<double, 2>> at(double n) const;

private:
    std::vector<double> levels_;
    std::vector<std::vector<std::array<double, 2>>> contours_;
};

inline constexpr double kBeyond = 9.99;  // razão informada quando não há equilíbrio
}
