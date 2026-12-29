#pragma once
#include "core/materials/Presets.h"
#include "core/model/StructuralModel.h"

#include <gtest/gtest.h>

#include <cmath>
#include <map>
#include <string>
#include <tuple>
#include <vector>

// Prédio de malha regular para os testes: pilares em x[i], y[j], vigas nos dois sentidos e laje em
// cada vão, em todos os pisos. Engastado na base.
namespace viga::tests {
struct Building {
    std::vector<double> x{0, 5, 10, 15}, y{0, 4, 8};
    int floors = 3;
    double height = 3;
    double columnB = 0.2, columnH = 0.4, beamB = 0.2, beamH = 0.5, slab = 0.12;
    // Vão (i, j) sem laje no piso k (1 = o primeiro acima da base), e pilar que não existe acima de k.
    std::vector<std::tuple<int, int, int>> holes;
    std::map<std::pair<int, int>, int> stops;  // pilar (i, j) para no piso k
    bool slabs = true;

    model::StructuralModel m;
    std::map<std::tuple<int, int, int>, int> node;                // (i, j, k)
    std::map<std::tuple<int, int, int>, int> column, alongX, alongY, plate;  // barra que sobe ao piso k; vigas e laje do piso k
    int concrete = 0;

    int section(double b, double h) {
        const std::string name = std::to_string(std::lround(b * 100)) + "x" + std::to_string(std::lround(h * 100));
        for (const auto& [id, s] : m.sections())
            if (s.name == name) return id;
        int id = 0;
        EXPECT_FALSE(m.putSection({0, name, 0, 0, "cm2", "cm4", "rectangle", {b, h}, "cm"}, &id));
        return id;
    }
    bool reaches(int i, int j, int k) const {
        const auto stop = stops.find({i, j});
        return stop == stops.end() || k <= stop->second;
    }
    bool hole(int i, int j, int k) const {
        for (const auto& h : holes)
            if (h == std::tuple{i, j, k} || h == std::tuple{i, j, 0}) return true;
        return !reaches(i, j, k) || !reaches(i + 1, j, k) || !reaches(i, j + 1, k) || !reaches(i + 1, j + 1, k);
    }
    int bar(int a, int b, int s) {
        int id = 0;
        EXPECT_FALSE(m.addElement(a, b, &id));
        EXPECT_FALSE(m.assign({id}, concrete, s));
        return id;
    }
    model::StructuralModel& build() {
        for (const auto& item : model::presetMaterials())
            if (!concrete && item.name.find("C30") != std::string::npos) EXPECT_FALSE(m.putMaterial(item, &concrete));
        const int c = section(columnB, columnH), v = section(beamB, beamH);
        const int nx = static_cast<int>(x.size()), ny = static_cast<int>(y.size());
        for (int k = 0; k <= floors; ++k)
            for (int i = 0; i < nx; ++i)
                for (int j = 0; j < ny; ++j) {
                    if (!reaches(i, j, k)) continue;
                    int id = 0;
                    EXPECT_FALSE(m.addNode3d({x[static_cast<std::size_t>(i)], y[static_cast<std::size_t>(j)], k * height}, false, &id));
                    node[{i, j, k}] = id;
                    if (!k) EXPECT_FALSE(m.setSupport(id, model::kFixed3d));
                    else column[{i, j, k}] = bar(node[{i, j, k - 1}], id, c);
                }
        for (int k = 1; k <= floors; ++k) {
            for (int i = 0; i < nx; ++i)
                for (int j = 0; j < ny; ++j) {
                    if (!node.count({i, j, k})) continue;
                    if (node.count({i + 1, j, k})) alongX[{i, j, k}] = bar(node[{i, j, k}], node[{i + 1, j, k}], v);
                    if (node.count({i, j + 1, k})) alongY[{i, j, k}] = bar(node[{i, j, k}], node[{i, j + 1, k}], v);
                }
            for (int i = 0; slabs && i + 1 < nx; ++i)
                for (int j = 0; j + 1 < ny; ++j) {
                    if (hole(i, j, k)) continue;
                    model::Slab s;
                    s.corners = {node[{i, j, k}], node[{i + 1, j, k}], node[{i + 1, j + 1, k}], node[{i, j + 1, k}]};
                    s.material = concrete, s.thickness = slab;
                    int id = 0;
                    EXPECT_FALSE(m.putSlab(s, &id));
                    plate[{i, j, k}] = id;
                }
        }
        EXPECT_TRUE(m.validate().empty());
        return m;
    }
};
}
