#pragma once
#include "core/actions/Wind.h"

#include <set>

// Vento em galpões de planta retangular com telhado plano, de duas águas iguais ou de uma água só (NBR 6123): coeficientes
// das paredes, do telhado e de pressão interna, levados às terças, longarinas, vigas e pilares. Unidades SI.
namespace viga::actions {

// O galpão reconhecido no desenho. "u" é a direção da cumeeira e "c" a perpendicular a ela.
struct ShedShape {
    std::string reason;          // por que não é um galpão; vazio se for
    bool ridgeAlongX = false;
    double u0 = 0, u1 = 0, c0 = 0, c1 = 0;  // paredes, pelos pilares
    double roofU0 = 0, roofU1 = 0, roofC0 = 0, roofC1 = 0;  // telhado, com os beirais
    double ground = 0, eaves = 0, ridge = 0;  // cotas; eaves: o telhado na linha dos pilares
    bool plane = false;          // um pórtico só
    // Uma água só: ridge é a borda alta do telhado e eaves, a cota dele na linha dos pilares baixos.
    bool single = false, rising = false;  // rising: sobe de c0 para c1
    double length() const { return u1 - u0; }
    double span() const { return c1 - c0; }
    double height() const { return (single ? eaves + slope() * span() : eaves) - ground; }  // da parede mais alta de beiral
    double slope() const {  // tangente
        const double run = single ? (rising ? roofC1 - c0 : c1 - roofC0) : span() / 2;
        return run > 0 ? (ridge - eaves) / run : 0;
    }
    double degrees() const;
    double roofAt(double c) const;  // cota do telhado, fora dos pilares também
    explicit operator bool() const { return reason.empty(); }
};
ShedShape shedOf(const model::StructuralModel& m);
// Terças de aço: deitadas no telhado, paralelas à cumeeira, sem as da linha dos pilares.
std::set<model::ElementId> purlinsOf(const model::StructuralModel& m);
// Telhado inclinado, sem lajes: a janela já abre no modo galpão.
bool looksShed(const model::StructuralModel& m);

// Coeficientes de forma externos. Negativo: sucção.
struct WallCoefficients {
    double front = 0, back = 0;     // barlavento e sotavento
    double side1 = 0, side2 = 0, side3 = 0;  // paredes paralelas ao vento, em três partes
    double length1 = 0, length2 = 0;  // comprimento das duas primeiras; o resto é a terceira
    double peak = 0, strip = 0;     // cpe médio e a largura da faixa dele, junto ao barlavento
};
// across: largura da face que recebe o vento; along: o outro lado; height: até o beiral.
WallCoefficients wallCoefficients(double across, double along, double height);

struct RoofCoefficients {
    double windward = 0, leeward = 0;       // vento perpendicular à cumeeira
    double part1 = 0, part2 = 0, part3 = 0;  // vento paralelo a ela, por trechos
    double length1 = 0, length2 = 0;
    double peak = 0, strip = 0;             // o pior cpe médio da linha e a largura da faixa de borda
    // Uma água só: windward e leeward são as metades do vão, e o vento a 45° do mesmo lado também conta.
    double skewWindward = 0, skewLeeward = 0;
};
// span: perpendicular à cumeeira; length: paralelo; degrees: inclinação, até 60°.
RoofCoefficients roofCoefficients(double span, double length, double height, double degrees);
// Telhado de uma água, com altura de menos de 2 vezes o menor lado, até 30°. fromHigh: o vento bate na parede alta.
RoofCoefficients monoslopeCoefficients(double span, double length, double height, double degrees, bool fromHigh);

// Pressão interna para o vento num sentido (0 a 3: +X, −X, +Y, −Y): os casos a combinar, do maior ao menor.
std::vector<double> internalCoefficients(const ShedSettings& s, const ShedShape& shape, std::size_t direction);

struct ShedCase {
    std::size_t direction = 0;     // +X, −X, +Y, −Y
    bool alongRidge = false;
    char buildingClass = 'A';
    double s2Wall = 0, s2Roof = 0, wallPressure = 0, roofPressure = 0, localPressure = 0;  // N/m²
    WallCoefficients walls;
    RoofCoefficients roof;
    std::vector<double> internal;
    std::vector<bool> skew;        // por pressão interna: o telhado com os coeficientes do vento a 45° (uma água)
    std::vector<std::array<double, 3>> total;  // por pressão interna: forças em X, em Y e para cima (N)
};

struct ShedWind {
    std::vector<std::string> errors, notes;
    ShedShape shape;
    std::vector<ShedCase> cases;
    std::vector<model::Load> loads;  // prontas para entrar no modelo, sem número
    std::string roofBars, wallBars;  // quem recebe: "terças", "vigas do telhado"...
};
ShedWind computeShedWind(const model::StructuralModel& m, const WindSettings& settings);
// Troca as cargas de vento criadas pelo programa por estas. Devolve quantas criou.
int applyShedWind(model::StructuralModel& m, const ShedWind& wind);
// As cargas do modelo ainda são as que o cálculo daria com a geometria atual?
bool shedWindIsCurrent(const model::StructuralModel& m, const WindSettings& settings);
}
