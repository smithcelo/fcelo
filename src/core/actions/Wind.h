#pragma once
#include "core/model/StructuralModel.h"

#include <array>
#include <string>
#include <vector>

// Forças do vento em edifícios de planta retangular (NBR 6123:2023), como forças
// nos nós de cada nível. Unidades SI.
namespace viga::actions {

// Vento em galpão: paredes e telhado, com pressão interna (ShedWind.h).
struct ShedSettings {
    bool on = false;
    enum class Openings { AllFaces, TwoFacesX, TwoFacesY, Dominant, Sealed, Given } openings = Openings::AllFaces;
    int face = 0;          // Dominant: a face da abertura, pelo lado do prédio: −X, +X, −Y, +Y
    double ratio = 3;      // Dominant: área dela sobre a soma das outras aberturas
    std::array<double, 2> given{0.2, -0.3};  // Given: maior e menor cpi
    bool peaks = true;     // terças com o cpe médio nas faixas de borda
    // Vão de portão numa parede: ali não há telha nem longarina, e o vento no portão fechado vai para os pilares dos dois lados.
    struct Gate {
        int wall = 2;      // −X, +X, −Y, +Y
        double from = 0, to = 0, height = 0;  // coordenada ao longo da parede; do chão à verga
        bool operator==(const Gate&) const = default;
    };
    std::vector<Gate> gates;
    double below = 0;      // m do chão até o ponto mais baixo do modelo, quando os pilares não foram desenhados
    bool operator==(const ShedSettings&) const = default;
};

struct WindSettings {
    double v0 = 40;       // velocidade básica (m/s), do mapa de isopletas
    double s1 = 1.0;      // fator topográfico
    int category = 4;     // rugosidade do terreno, de 1 a 5
    double s3 = 1.0;      // fator estatístico
    // Coeficiente global da força em X e em Y; 0 = pelas tabelas de Ce das paredes.
    std::array<double, 2> drag{};
    // Só no pórtico plano: faixa de fachada que descarrega nele e largura total do
    // prédio nessa direção (0 = igual à faixa).
    double influence = 5, facade = 0;
    // Sentidos a gerar: +X, −X, +Y, −Y.
    std::array<bool, 4> directions{true, true, true, true};
    ShedSettings shed;
    bool operator==(const WindSettings&) const = default;
};

struct WindLevel {
    double z = 0;                       // cota
    double above = 0;                   // altura acima da base
    double s2 = 0, speed = 0, pressure = 0;  // Vk (m/s) e q (N/m²)
    double width = 0, height = 0;       // fachada que descarrega neste nível: largura × altura = área
    std::vector<model::NodeId> nodes;   // os nós do nível
    double force = 0;                   // N
};

struct WindCase {
    bool alongX = true;
    char buildingClass = 'A';
    double across = 0, along = 0;       // lados em planta
    double windward = 0, leeward = 0;   // Ce de barlavento e sotavento, em módulo
    double coefficient = 0;             // usado: a soma deles, ou o informado
    bool given = false;                 // coeficiente informado pelo usuário
    std::vector<WindLevel> levels;      // de baixo para cima
    double total = 0, moment = 0;       // N e N·m na base
};

struct Wind {
    std::vector<std::string> errors, notes;
    double height = 0;                  // da base ao topo
    std::vector<WindCase> cases;        // X e, no 3D, Y
};

// S2 = bm·Fr·(z/10)^p. Abaixo de 5 m (10 m na categoria V) vale o valor desse nível.
double s2Factor(int category, char buildingClass, double z);
// Ce de barlavento e de sotavento das fachadas; vazio fora da tabela da norma.
std::vector<double> facadeCoefficients(double across, double along, double height);

Wind computeWind(const model::StructuralModel& m, const WindSettings& settings);
// Troca as cargas de vento que o programa criou pelas novas. As desenhadas pelo
// usuário ficam. Devolve quantas criou.
int applyWind(model::StructuralModel& m, const Wind& wind, const WindSettings& settings);
}
