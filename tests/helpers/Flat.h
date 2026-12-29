#pragma once
#include "core/model/StructuralModel.h"

#include <gtest/gtest.h>

// Prédio de laje lisa: pilares quadrados numa malha regular, sem nenhuma viga.
namespace viga::tests {
struct FlatBuilding {
    model::StructuralModel m;
    int column = 0, slab = 0;
    double height = 3, stepX, stepY;
    int baysX, baysY, storeys;
    FlatBuilding(int bx, int by, double lx, double ly, double h, double sideX, double sideY, int storeys_ = 1, double live = 2e3, double over = 0,
                 double poisson = 0.2)
        : stepX(lx), stepY(ly), baysX(bx), baysY(by), storeys(storeys_) {
        EXPECT_FALSE(m.putMaterial({0, "C30", 27e9, "GPa", 2.6e6, 30e6, 25e3, poisson}));
        EXPECT_FALSE(m.putSection({0, "P", 0, 0, "cm2", "cm4", "rectangle", {sideY, sideX}, "cm"}, &column));
        for (int i = 0; i <= bx; ++i)
            for (int j = 0; j <= by; ++j)
                for (int k = 0; k < storeys; ++k) {
                    const int a = node(i, j, k), b = node(i, j, k + 1);
                    int bar = 0;
                    EXPECT_FALSE(m.addElement(a, b, &bar));
                    EXPECT_FALSE(m.assign({bar}, 1, column));
                    if (!k) EXPECT_FALSE(m.setSupport(a, model::kFixed3d));
                }
        for (int k = 1; k <= storeys; ++k) {
            model::Slab s;
            s.material = 1, s.thickness = h, s.finishes = 1e3, s.live = live, s.cover = 0.02;
            s.corners = {node(0, 0, k), 0, 0, 0};
            s.outline = {{-over, -over}, {bx * lx + over, -over}, {bx * lx + over, by * ly + over}, {-over, by * ly + over}};
            EXPECT_FALSE(m.putSlab(s, &slab));
        }
    }
    int node(int i, int j, int k) {
        const model::Point3 p{i * stepX, j * stepY, k * height};
        if (const auto found = m.nodeAtPoint(p)) return *found;
        int out = 0;
        EXPECT_FALSE(m.addNode3d(p, false, &out));
        return out;
    }
    // Vento +X ou +Y: a mesma força em todos os pilares da primeira linha, em todos os pisos.
    void wind(double perNode, bool alongX = true) {
        for (int k = 1; k <= storeys; ++k)
            for (int n = 0; n <= (alongX ? baysY : baysX); ++n) {
                model::Load load{0, model::LoadType::PointForce, perNode};
                load.direction = alongX ? model::LoadDirection::X : model::LoadDirection::Depth;
                load.action = alongX ? model::Action::WindXPlus : model::Action::WindYPlus;
                EXPECT_FALSE(m.addLoadOnNode(load, alongX ? node(0, n, k) : node(n, 0, k)));
            }
    }
};
}
