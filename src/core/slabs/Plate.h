#pragma once
#include <array>
#include <optional>
#include <vector>

// Placas retangulares de Kirchhoff apoiadas em todo o contorno, por elementos
// finitos retangulares de 12 graus de liberdade (Adini-Clough-Melosh). Painéis
// vizinhos ficam contínuos sobre o apoio. Flecha positiva para baixo; momentos
// por metro positivos quando tracionam a face de baixo.
namespace viga::slabs {

// Rigidez por metro de largura. Mx = dx·kx + dc·ky, My = dc·kx + dy·ky, Mxy = 2·g·kxy, com k as
// curvaturas. Na placa maciça, dx = dy = D, dc = ν·D e g = D (1 − ν) / 2.
struct PlateStiffness {
    double dx = 1, dy = 1, dc = 0.2, g = 0.4;
    static PlateStiffness isotropic(double rigidity, double poisson) {
        return {rigidity, rigidity, rigidity * poisson, rigidity * (1 - poisson) / 2};
    }
};

struct PlatePanel {
    double x0 = 0, x1 = 0, y0 = 0, y1 = 0;
    double rigidity = 1;  // D = E h³ / (12 (1 − ν²))
    double poisson = 0.2;
    std::optional<PlateStiffness> ribs;  // no lugar de rigidity e poisson
    // Lados (y0, x1, y1, x0) em que a laje gira junto com a vizinha.
    std::array<bool, 4> joined{true, true, true, true};
    // Lados apoiados. Um lado solto só pertence a este painel: é o paralelo às nervuras, onde a
    // viga não recebe a laje.
    std::array<bool, 4> held{true, true, true, true};
    PlateStiffness stiffness() const { return ribs ? *ribs : PlateStiffness::isotropic(rigidity, poisson); }
    std::array<double, 2> load{};  // N/m², dois carregamentos
};

struct PlatePoint {
    double x = 0, y = 0;
    std::array<double, 2> w{}, mx{}, my{}, mxy{};
};

struct PlateField {
    int nx = 0, ny = 0;               // divisões do painel
    std::vector<char> active;         // elementos dentro da laje; vazio = todos
    bool covers(int i, int j) const { return active.empty() || active[static_cast<std::size_t>(j * nx + i)]; }
    std::vector<PlatePoint> points;   // (nx + 1) × (ny + 1), linha a linha em x
    const PlatePoint& at(int i, int j) const { return points[static_cast<std::size_t>(j * (nx + 1) + i)]; }
};

// Elemento retangular de lados lx e ly, para outras malhas. Cantos na ordem (-,-), (+,-),
// (+,+), (-,+) e, em cada um, w, dw/dx e dw/dy. Vetores e matrizes por linhas.
struct PlateElement {
    std::array<double, 144> stiffness{};
    std::array<double, 12> load{};             // carga unitária (1 N/m²)
    // Momentos (mx, my, mxy) em cada canto = moments[canto][m] · deslocamentos.
    std::array<std::array<std::array<double, 12>, 3>, 4> moments{};
};
PlateElement plateElement(double lx, double ly, const PlateStiffness& d);

// Todos os painéis de um mesmo piso. size: lado máximo do elemento.
std::vector<PlateField> solvePlates(const std::vector<PlatePanel>& panels, double size = 0.25);
}
