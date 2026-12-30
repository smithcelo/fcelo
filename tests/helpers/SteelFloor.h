#pragma once
#include "core/materials/Presets.h"
#include "persistence/ProjectSerializer.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace viga::tests {
// Piso de um módulo: duas vigas principais em X e secundárias em Y, com lajes entre elas.
struct SteelFloor {
    persistence::Project p;
    int steel = 0, concrete = 0;
    std::vector<int> columns, girders, beams;
    int section(const std::string& name) {
        auto& m = p.model;
        for (const auto& [id, s] : m.sections())
            if (s.name == name) return id;
        for (const auto& s : model::presetSections())
            if (s.name == name) {
                int id = 0;
                EXPECT_FALSE(m.putSection(s, &id));
                return id;
            }
        ADD_FAILURE() << name;
        return 0;
    }
    int node(double x, double y, double z) {
        int id = 0;
        if (const auto known = p.model.nodeAtPoint({x, y, z})) return *known;
        EXPECT_FALSE(p.model.addNode3d({x, y, z}, false, &id));
        return id;
    }
    int bar(int a, int b, const std::string& name, bool hinged) {
        int id = 0;
        EXPECT_FALSE(p.model.addElement(a, b, &id));
        EXPECT_FALSE(p.model.assign({id}, steel, section(name)));
        if (hinged) EXPECT_FALSE(p.model.setReleases(id, model::kReleaseMoment, model::kReleaseMoment));
        return id;
    }
    explicit SteelFloor(const std::string& beam = "W 360 x 32,9", double thickness = 0.12, double span = 8, double step = 2.5) {
        auto& m = p.model;
        for (const auto& item : model::presetMaterials()) {
            if (item.name.find("A572") != std::string::npos) EXPECT_FALSE(m.putMaterial(item, &steel));
            if (item.name.find("C25") != std::string::npos) EXPECT_FALSE(m.putMaterial(item, &concrete));
        }
        const double width = 3 * step, z = 4;
        for (double x : {0.0, width})
            for (double y : {0.0, span}) {
                const int foot = node(x, y, 0);
                columns.push_back(bar(foot, node(x, y, z), "HP 250 x 62,0", false));
                EXPECT_FALSE(m.setSupport(foot, model::kFixed3d));
            }
        for (double y : {0.0, span})
            for (int i = 0; i < 3; ++i) girders.push_back(bar(node(i * step, y, z), node((i + 1) * step, y, z), "W 460 x 52,0", false));
        for (int i = 0; i <= 3; ++i) beams.push_back(bar(node(i * step, 0, z), node(i * step, span, z), beam, true));
        for (int i = 0; i < 3; ++i) {
            model::Slab s;
            s.corners = {node(i * step, 0, z), node((i + 1) * step, 0, z), node((i + 1) * step, span, z), node(i * step, span, z)};
            s.material = concrete, s.thickness = thickness, s.finishes = 1500, s.live = 3000, s.way = 2;
            const auto error = m.putSlab(s);
            EXPECT_FALSE(error) << (error ? *error : "");
        }
        p.analysis.selfWeight = true, p.analysis.combinations.enabled = true, p.analysis.combinations.gammaQ = 1.5;
    }
    void compose(int id, metal::Composite c = {}) {
        c.on = true;
        auto rules = p.model.elements().at(id).steel;
        rules.composite = c;
        p.model.setSteelRules(id, rules);
    }
};
}
