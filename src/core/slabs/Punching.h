#pragma once
#include <array>
#include <functional>
#include <string>
#include <vector>

// Punção em lajes sem vigas e em radiers (NBR 6118:2023, 19.5): tensões no contorno do pilar (C), a
// 2d dele (C') e a 2d da última linha de conectores (C''). Os perímetros e os módulos plásticos saem
// por integração ao longo do contorno, o que serve para qualquer pilar e para as aberturas.
// Origem no centro do pilar, eixos X e Y do modelo. Unidades SI.
namespace viga::slabs {

using Point2 = std::array<double, 2>;

// Pilar em planta: polígono convexo (o circunscrito, no L) crescido de radius; o circular é um
// ponto só, com radius = raio.
struct PunchingColumn {
    std::vector<Point2> hull;
    double radius = 0;
    bool round() const { return hull.size() == 1; }
    std::array<double, 2> low() const;   // menor x e menor y
    std::array<double, 2> high() const;
    double side(int axis) const { return high()[static_cast<std::size_t>(axis)] - low()[static_cast<std::size_t>(axis)]; }
};

struct PunchingCase {
    std::string name;
    double force = 0;                  // de cálculo, da laje para o pilar (N)
    std::array<double, 2> moment{};    // força × excentricidade em X e em Y (N·m)
    // Radier: pressão de cálculo do solo, menos o peso da base, que já segura a força dentro do contorno.
    double relief = 0;
};

struct PunchingInput {
    PunchingColumn column;
    double h = 0, d = 0, fck = 0, cover = 0.025;
    double rho = 0;                    // √(ρx·ρy) das barras tracionadas, na faixa do pilar mais 3d
    std::vector<PunchingCase> cases;
    std::function<bool(double, double)> inside;  // há laje neste ponto? vazio: em todo lugar
    std::vector<std::vector<Point2>> openings;   // só contam as que ficam a menos de 8d do pilar
};

// Um contorno, com o que sobra dele perto de bordas livres e aberturas.
struct Contour {
    double distance = 0;               // até a face do pilar
    double length = 0;                 // u, ou u* nas bordas
    std::array<double, 2> modulus{};   // Wp para o momento em X e em Y, no contorno sem redução
    std::array<double, 2> offset{};    // e*: do centro do pilar ao centro de u*
    double cut = 0;                    // perdido para aberturas
};

struct StudLayout {
    double diameter = 0;
    int layers = 0, each = 0;          // linhas em volta do pilar e conectores em cada uma
    double first = 0, spacing = 0;     // s0 e sr
    double height = 0;                 // de cabeça a cabeça
    double fywd = 0, required = 0, provided = 0;  // m² por linha
    double reach() const { return first + (layers - 1) * spacing; }
    int count() const { return layers * each; }
    double mass() const;               // hastes e cabeças, kg
};

enum class ColumnPlace { Inner, Edge, Corner };

struct PunchingResult {
    ColumnPlace place = ColumnPlace::Inner;
    std::array<bool, 4> freeSides{};   // −X, +X, −Y, +Y
    double d = 0, rho = 0, size = 0;   // size: ξ = 1 + √(20/d), até 2
    Contour face, critical, outer;
    double force = 0;                  // da pior combinação em C'
    std::array<double, 2> moment{};
    std::array<double, 2> share{};     // K em X e em Y
    std::string worst;
    double tauFace = 0, limitFace = 0;         // C: τSd e τRd2
    double tau = 0, plain = 0;                 // C': τSd e τRd1
    // Radier: com o alívio do solo, um contorno mais perto que 2d pode mandar. Lá o concreto resiste
    // mais, na razão 2d/a (Eurocode 2, 6.4.4), e tau é o equivalente a 2d. 0: manda o de 2d.
    double nearer = 0;
    // Com laje além do pilar de borda (pelo menos d/2), o contorno pode ir reto até ela, com o momento em
    // torno do centro dele (Eurocode 2, figura 6.15). Vale o que der a menor tensão.
    bool open = false;
    double bare = 0;                           // τSd no contorno que decide se há conectores
    double tauStuds = 0;                       // τRd3 com os conectores
    double tauOuter = 0;                       // C'': τSd, contra o mesmo τRd1
    bool needsStuds() const { return bare > plain * (1 + 1e-9); }
    StudLayout studs;                          // vazio se não precisa
    std::vector<std::string> failures;
    double worstRatio() const;                 // maior τSd/τRd já com os conectores
};

// K da tabela 19.2: parcela do momento que passa por cisalhamento, com c1 na direção do momento.
double momentShare(double c1, double c2);
// τRd1 (Pa), com ρ em razão e d em metros.
double plainPunching(double fck, double d, double rho);
// Resistência de cálculo dos conectores pela espessura: 300 MPa até 15 cm e 435 a partir de 35 cm.
double studStrength(double h);
Contour contourAt(const PunchingInput& in, double distance);
PunchingResult checkPunching(const PunchingInput& in);

// O que conta do contorno a esta distância, em pedaços, para desenhar.
std::vector<std::vector<Point2>> contourPath(const PunchingInput& in, double distance, bool open = false);
// Posição dos conectores em planta, a partir do centro do pilar.
std::vector<Point2> studPlaces(const PunchingInput& in, const PunchingResult& result);
}
