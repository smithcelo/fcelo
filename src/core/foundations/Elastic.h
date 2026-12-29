#pragma once
#include "core/slabs/Plate.h"

#include <memory>
#include <optional>
#include <vector>

// Vigas e placas sobre solo de Winkler (tensão = coeficiente de reação × recalque), que só
// comprime: onde a base subiria, a mola some. Os cantos são livres. Recalque positivo para baixo e
// momentos positivos quando tracionam a face de baixo. Unidades SI.
namespace viga::foundations::elastic {

// Pilar em planta, com a origem à escolha de quem chama, e o que ele aplica na base: força para
// baixo e força × excentricidade em X e em Y.
struct Column {
    double x = 0, y = 0, ap = 0, bp = 0;
};
struct Force {
    double n = 0, mx = 0, my = 0;
};
// Uma combinação: as forças na ordem dos pilares e o peso por área (ou por metro, na viga).
struct LoadCase {
    std::vector<Force> forces;
    double weight = 0;
};

struct PlateField {
    std::vector<double> w, mx, my, mxy;  // nos nós, linha a linha em x; momentos por metro
    double share = 1;                    // área comprimida / área total
};

class Plate {
public:
    // xs e ys: linhas da malha, da borda à borda.
    Plate(std::vector<double> xs, std::vector<double> ys, const slabs::PlateStiffness& stiffness, double subgrade);
    ~Plate();
    Plate(Plate&&) noexcept;
    // Vazio se a base tomba ou sobe inteira.
    std::optional<PlateField> solve(const std::vector<Column>& columns, const LoadCase& load) const;
    // Flexibilidade com o solo colado: recalque e inclinações médios sob cada pilar (w, dw/dx, dw/dy) para
    // força e momentos unitários (n, mx, my) em cada um. Matriz quadrada de 3 × pilares, linha a linha.
    std::vector<double> flexibility(const std::vector<Column>& columns) const;
    const std::vector<double>& xs() const;
    const std::vector<double>& ys() const;
    // Área de influência de cada nó.
    double tributary(std::size_t i, std::size_t j) const;

private:
    struct Parts;
    std::unique_ptr<Parts> parts_;
};

struct BeamField {
    std::vector<double> w;
    double share = 1;
};
// Viga de rigidez EI nas posições ts; line: coeficiente de reação × largura (N/m²). Em Column só
// contam x e ap, e em Force, n e mx.
std::optional<BeamField> solveBeam(const std::vector<double>& ts, double ei, double line, const std::vector<Column>& columns,
                                   const LoadCase& load);

// O mesmo que Plate::flexibility para a viga: recalque e inclinação ao longo dela (n, mx). Matriz de
// 2 × pilares.
std::vector<double> beamFlexibility(const std::vector<double>& ts, double ei, double line, const std::vector<Column>& columns);
// Giro em torno do eixo da viga: rigidez à torção gj sobre molas de giro turn (N·m/rad por metro).
std::vector<double> twistFlexibility(const std::vector<double>& ts, double gj, double turn, const std::vector<Column>& columns);

// Linhas de malha de a até b, passando pelos pontos marcados, com passo de no máximo size.
std::vector<double> grid(double a, double b, std::vector<double> marks, double size);
}
