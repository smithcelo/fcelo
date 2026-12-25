#pragma once
#include "core/model/Ids.h"
#include "core/slabs/Punching.h"

#include <array>
#include <string>
#include <vector>

// Resultado do radier: malhas de baixo e de cima, reforços onde elas não bastam e punção em cada
// pilar. Coordenadas a partir do nó da fundação. Unidades SI.
namespace viga::foundations {

// Malha de ponta a ponta, com as pontas dobradas.
struct RaftMesh {
    int bars = 0;
    double diameter = 0, spacing = 0;
    double straight = 0, hook = 0, lap = 0;   // lap: emenda das barras maiores que a comercial
    double length() const { return straight + 2 * hook; }
    double provided = 0, minimum = 0;         // m²/m
    double md = 0;                            // maior momento da face, por metro
    double required = 0;                      // para ele, m²/m
    std::string worst;
    double mass = 0;                          // com as emendas
};

// Barras retas a mais, uma em cada vão da malha.
struct RaftPatch {
    int face = 0, way = 0;                    // 0 embaixo e 1 em cima; paralelas a X (0) ou a Y (1)
    double x0 = 0, x1 = 0, y0 = 0, y1 = 0;    // onde estão
    int bars = 0;
    double diameter = 0, spacing = 0;
    double straight = 0;
    std::array<double, 2> hooks{};            // só na ponta que chega à borda
    double length() const { return straight + hooks[0] + hooks[1]; }
    double required = 0, provided = 0;        // m²/m, com a malha
    double mass = 0;
};

// Punção de um pilar, na ordem de Layout::pillars.
struct RaftPunching {
    slabs::PunchingInput input;
    slabs::PunchingResult result;
    std::vector<slabs::Point2> studs;                       // a partir do pilar
    std::vector<std::vector<slabs::Point2>> critical, outer;
};

struct RaftDesign {
    std::array<double, 2> d{};                // alturas úteis das barras paralelas a X e a Y
    std::array<std::array<RaftMesh, 2>, 2> mesh;  // [face][direção]
    std::vector<RaftPatch> patches;
    std::vector<RaftPunching> columns;
    // Na malha de cálculo, linha a linha em x: maior tensão de serviço, maior recalque e envoltória
    // dos momentos de cálculo por metro, por face e direção.
    std::vector<double> xs, ys, pressure, sunk;
    std::array<std::array<std::vector<double>, 2>, 2> moments;
    // Cortante numa seção de lado a lado, a d da face dos pilares (N/m).
    double shear = 0, shearLimit = 0;
    std::string shearCase;
    double studMass = 0;
    bool studs() const {
        for (const auto& c : columns)
            if (c.result.studs.layers) return true;
        return false;
    }
};
}
