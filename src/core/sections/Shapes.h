#pragma once
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Seções paramétricas: área e inércia calculadas a partir das medidas (metros).
namespace viga::sections {

struct Shape {
    const char* id;
    const char* label;
    std::vector<const char*> dimensions;  // nomes, na ordem usada no arquivo
};

struct Properties {
    double area = 0;     // m²
    double inertia = 0;  // m⁴, eixo horizontal pelo centro de gravidade
    double top = 0, bottom = 0;  // distância do centro às fibras extremas (m)
    double inertiaWeak = 0;      // m⁴, eixo vertical pelo centro de gravidade
    double torsion = 0;          // constante de torção de Saint-Venant J (m⁴)
    double width = 0;            // maior largura (m)
    // Braço da torção: a tensão máxima é aproximadamente T × thickness / J (m).
    double thickness = 0;
};

// "custom" (A e I digitados) é o primeiro item.
const std::vector<Shape>& shapes();

// Cantos mais afastados do centro de gravidade, como pares (y, z): y na altura
// (para cima), z na largura. Vazio em seções circulares, personalizadas e na
// cantoneira (eixos principais inclinados).
std::vector<std::pair<double, double>> corners(const std::string& id, const std::vector<double>& dimensions);
const Shape* findShape(const std::string& id);
// Constante de torção de um retângulo maciço de lados a e b.
double rectangleTorsion(double a, double b);
// Vazio se as medidas forem impossíveis; o motivo vai em error.
std::optional<Properties> compute(const std::string& id, const std::vector<double>& d,
                                  std::string* error = nullptr);
}
