#pragma once
#include "core/model/Ids.h"

#include <array>
#include <optional>
#include <string>
#include <vector>

// Resultados da análise. Unidades SI. Sinais: ver docs/convencoes.md.
namespace viga::solver {

struct Reaction {
    model::NodeId node = 0;
    bool hasForce = false, hasMoment = false;  // vertical e rotação restringidas
    double force = 0;                          // N, + para cima
    double moment = 0;                         // N·m, + anti-horário
    bool hasForceX = false;
    double forceX = 0;                         // N, + para a direita
};

struct Displacement {
    model::NodeId node = 0;
    double v = 0;                                 // m, + para cima
    double rotationLeft = 0, rotationRight = 0;   // rad; só diferem em ligações liberadas
    double u = 0;                                 // m, + para a direita
};

// Esforços e deslocamentos ao longo da barra, nos eixos locais.
enum class Quantity { Axial, Shear, Moment, Rotation, Deflection, AxialDisplacement };

// Trecho sem descontinuidades: cargas lineares, portanto tudo é polinômio.
// s é a distância desde o início da barra.
struct Piece {
    model::ElementId element = 0;
    double x0 = 0, x1 = 0;          // X global das pontas do trecho
    double s0 = 0, s1 = 0;
    double ox = 0, oy = 0;          // início da barra
    double cx = 1, cy = 0;          // direção da barra (cosseno e seno)
    double n0 = 0, p = 0, dp = 0;   // normal (tração +) e carga axial p(s) = p + dp·h
    double v0 = 0, q = 0, dq = 0;   // cortante e carga transversal q(s) = q + dq·h
    double m0 = 0;                  // momento fletor em s0
    double u0 = 0, w0 = 0, th0 = 0; // deslocamentos locais e rotação em s0
    double ea = 1, ei = 1;

    // Coeficientes em h = s - s0, do termo constante ao de grau 5.
    std::array<double, 6> polynomial(Quantity quantity) const;
    double value(Quantity quantity, double s) const;
    double axial(double s) const { return value(Quantity::Axial, s); }
    double shear(double s) const { return value(Quantity::Shear, s); }
    double moment(double s) const { return value(Quantity::Moment, s); }
    double rotation(double s) const { return value(Quantity::Rotation, s); }
    double deflection(double s) const { return value(Quantity::Deflection, s); }
    double axialDisplacement(double s) const { return value(Quantity::AxialDisplacement, s); }
};

// Raízes de um polinômio em (0, h), em ordem.
std::vector<double> roots(const std::array<double, 6>& polynomial, double h);
double evaluate(const std::array<double, 6>& polynomial, double h);

struct Extreme {
    double value = 0, x = 0;        // x: X global
    model::ElementId element = 0;
    double s = 0, y = 0;            // posição na barra e Y global
};

struct Results {
    std::vector<Reaction> reactions;          // em ordem de X
    std::vector<Displacement> displacements;  // em ordem de X
    std::vector<Piece> pieces;                // por barra, em ordem de X
    Extreme maxShear, minShear, maxMoment, minMoment, maxAxial, minAxial;
    Extreme maxDeflection, minDeflection, maxRotation, minRotation;
    // Tensão normal nas fibras extremas (N + M). Vazio sem seção calculável.
    std::optional<Extreme> maxStress, minStress;
    bool horizontal = true;                   // viga reta horizontal
    std::vector<std::string> notes;           // avisos que não impedem o cálculo
};

// Pontos em que o diagrama deve mostrar o valor: extremidades, saltos, mudanças
// de carga e extremos locais. side: -1 à esquerda de um salto, +1 à direita.
struct KeyPoint {
    double x = 0, value = 0;
    int side = 0;
    std::size_t piece = 0;
    double s = 0;
};
std::vector<KeyPoint> keyPoints(const Results& results, Quantity quantity);
inline std::vector<KeyPoint> keyPoints(const Results& results, bool moment) {
    return keyPoints(results, moment ? Quantity::Moment : Quantity::Shear);
}
}
