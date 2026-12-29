#pragma once
#include "core/model/Ids.h"
#include "core/solver/Options.h"

#include <array>
#include <map>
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
    double strain = 0;              // alongamento livre (temperatura, retração)
    // Análises não lineares e modos de flambagem: polinômios dados diretamente,
    // na ordem de Quantity.
    std::optional<std::array<std::array<double, 6>, 6>> fitted;
    bool continuation = false;  // continua o trecho anterior, sem mudança de carga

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

struct BucklingMode {
    double factor = 0;          // a carga atual multiplicada por este fator é crítica
    std::vector<Piece> pieces;  // forma do modo, com o maior deslocamento igual a 1
};

// Barra comprimida na análise de flambagem.
struct Compressed {
    model::ElementId element = 0;
    double axial = 0;            // N de compressão atual, positivo
    double critical = 0;         // N quando a estrutura flamba
    double effectiveLength = 0;  // comprimento de flambagem (m)
    double k = 0;                // comprimento de flambagem / comprimento da barra
};

// Deslocamento lateral de um nível (pavimento).
struct Storey {
    double y = 0, height = 0;
    double displacement = 0;  // média de u nos nós do nível, com sinal
    double drift = 0;         // diferença para o nível de baixo, com sinal
};

// Maiores tensões normais de um elemento, nas fibras extremas (módulos, Pa).
struct ElementStress {
    double tension = 0, compression = 0;
};

// Tensão acima da resistência do material.
struct StressWarning {
    model::ElementId element = 0;
    bool tension = true;          // falso: compressão
    double stress = 0, limit = 0; // Pa, positivos
};

// Flecha acima do limite em um vão (um ou mais elementos alinhados).
struct DeflectionWarning {
    std::vector<model::ElementId> elements;
    double deflection = 0, limit = 0;  // m, positivos
    double length = 0;                 // vão medido (m)
    bool cantilever = false;
    // Viga detalhada: deflection inclui fissuração e fluência, e elastic guarda a da
    // seção bruta. 0 nas demais.
    double elastic = 0;
};

// Barra que participa de um modo de flambagem já ultrapassado.
struct Overload {
    model::ElementId element = 0;
    double axial = 0;     // N de compressão aplicada, positivo
    double critical = 0;  // N em que a barra flamba com este padrão de cargas
};

// As cargas passam da carga crítica de flambagem elástica (fator <= 1).
struct Stability {
    double factor = 0;  // menor fator crítico
    std::vector<Overload> bars;
};

// Coeficiente γz (NBR 6118, 15.5.3) em uma direção horizontal.
struct GammaZ {
    double value = 0;       // γz
    double moment = 0;      // M1,tot,d: momento de tombamento das cargas horizontais (N·m)
    double increment = 0;   // ΔM,tot,d: cargas verticais × deslocamentos de 1ª ordem (N·m)
};

struct Results {
    std::vector<Reaction> reactions;          // em ordem de X
    std::vector<Displacement> displacements;  // em ordem de X
    std::vector<Piece> pieces;                // por barra, em ordem de X
    Extreme maxShear, minShear, maxMoment, minMoment, maxAxial, minAxial;
    Extreme maxDeflection, minDeflection, maxRotation, minRotation;
    // Tensão normal nas fibras extremas (N + M). Vazio sem seção calculável.
    std::optional<Extreme> maxStress, minStress;
    std::map<model::ElementId, ElementStress> stresses;  // vazio sem seção calculável
    // Verificações de limites (core/results/Checks).
    std::vector<StressWarning> stressWarnings;
    std::vector<DeflectionWarning> deflectionWarnings;
    std::vector<DeflectionWarning> spans;  // todos os vãos verificados, acima ou não do limite
    double selfWeight = 0;                 // peso próprio incluído nas cargas (N)
    int stressChecked = 0;      // elementos com tensão comparada à resistência
    int spansChecked = 0;       // vãos com flecha comparada ao limite
    bool horizontal = true;                   // viga reta horizontal
    AnalysisType type = AnalysisType::Linear;
    bool rigidJoints = false;  // com a largura dos pilares: as vigas valem na face deles
    std::vector<BucklingMode> modes;
    std::vector<Compressed> compressed;
    std::vector<Storey> storeys;              // só em estruturas com mais de um nível
    // Nas análises de segunda ordem: maiores valores da análise linear, para comparar.
    struct FirstOrder { double moment = 0, sway = 0; };
    std::optional<FirstOrder> firstOrder;
    std::vector<std::string> notes;           // avisos que não impedem o cálculo
    std::array<std::optional<GammaZ>, 2> gammaZ;  // em X e em Y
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
