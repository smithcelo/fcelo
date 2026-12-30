#pragma once
#include "core/materials/Presets.h"
#include "persistence/ProjectSerializer.h"

#include <gtest/gtest.h>

#include <cmath>
#include <string>
#include <vector>

// Galpão de aço: pórticos de alma cheia com duas águas, terças, vigas de beiral e contraventos de cantoneira.
namespace viga::tests {
struct Shed {
    double span = 15, bay = 5, eaves = 6, slope = 0.10;
    int bays = 3, purlins = 3;  // terças por água, além da do beiral
    model::StructuralModel m;
    int steel = 0;
    std::vector<int> columns, rafters, roof, braces;

    int section(const std::string& name) {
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
        EXPECT_FALSE(m.addNode3d({x, y, z}, false, &id));
        return id;
    }
    int bar(int a, int b, int s, bool hinged = false) {
        int id = 0;
        if (const auto error = m.addElement(a, b, &id)) ADD_FAILURE() << *error;
        EXPECT_FALSE(m.assign({id}, steel, s));
        if (hinged) EXPECT_FALSE(m.setReleases(id, model::kReleaseMoment, model::kReleaseMoment));
        return id;
    }
    persistence::Project build() {
        for (const auto& item : model::presetMaterials())
            if (item.name.find("A572") != std::string::npos) EXPECT_FALSE(m.putMaterial(item, &steel));
        const int column = section("W 310 x 52,0"), rafter = section("W 310 x 38,7"), purlin = section("W 150 x 13,0"), angle = section("L 76,2 x 6,4");
        const int half = purlins, total = 2 * half;
        std::vector<std::vector<int>> top(static_cast<std::size_t>(bays) + 1);
        std::vector<std::array<int, 2>> feet;
        for (int k = 0; k <= bays; ++k) {
            const double y = k * bay;
            feet.push_back({node(0, y, 0), node(span, y, 0)});
            for (int i = 0; i <= total; ++i) {
                const double x = span * i / total;
                top[static_cast<std::size_t>(k)].push_back(node(x, y, eaves + slope * std::min(x, span - x)));
            }
            const auto& line = top[static_cast<std::size_t>(k)];
            columns.push_back(bar(feet.back()[0], line.front(), column));
            columns.push_back(bar(feet.back()[1], line.back(), column));
            for (int i = 0; i < total; ++i) rafters.push_back(bar(line[static_cast<std::size_t>(i)], line[static_cast<std::size_t>(i) + 1], rafter));
            for (int foot : feet.back()) EXPECT_FALSE(m.setSupport(foot, model::kPinned3d));
        }
        for (int k = 0; k < bays; ++k)
            for (int i = 0; i <= total; ++i) {
                const int id = bar(top[static_cast<std::size_t>(k)][static_cast<std::size_t>(i)], top[static_cast<std::size_t>(k) + 1][static_cast<std::size_t>(i)], purlin, true);
                roof.push_back(id);
                const double width = span / total * (i == 0 || i == total ? 0.5 : 1);
                for (const auto& [value, action] : {std::pair{-250.0, model::Action::Permanent}, std::pair{-250.0, model::Action::Live}}) {
                    model::Load l;
                    l.type = model::LoadType::Distributed, l.value = value * width, l.action = action;
                    EXPECT_FALSE(m.addLoadOnElement(l, id, 0, bay));
                }
            }
        // Contraventos no primeiro vão: nas duas laterais.
        for (std::size_t side : {std::size_t(0), std::size_t(1)}) {
            const int a = feet[0][side], b = feet[1][side], c = side ? top[0].back() : top[0].front(), d = side ? top[1].back() : top[1].front();
            braces.push_back(bar(a, d, angle, true)), braces.push_back(bar(b, c, angle, true));
        }
        // Só trabalham à tração, presos um no outro no cruzamento.
        for (int id : braces) m.setSteelRules(id, {std::hypot(bay, eaves) / 2, std::hypot(bay, eaves) / 2, 0, 0.75, false, true});
        for (std::size_t k = 0; k < top.size(); ++k)
            for (const auto& [at, sign] : {std::pair{top[k].front(), 1.0}, std::pair{top[k].back(), 1.0}}) {
                const double share = k == 0 || k + 1 == top.size() ? 0.5 : 1;
                model::Load l;
                l.type = model::LoadType::PointForce, l.value = sign * 6e3 * share, l.direction = model::LoadDirection::X, l.action = model::Action::WindXPlus;
                EXPECT_FALSE(m.addLoadOnNode(l, at));
                if (k) continue;
                l.value = 8e3, l.direction = model::LoadDirection::Depth, l.action = model::Action::WindYPlus;
                EXPECT_FALSE(m.addLoadOnNode(l, at));
            }
        persistence::Project p;
        p.model = m;
        p.analysis.selfWeight = true;
        p.analysis.combinations.enabled = true;
        p.analysis.combinations.gammaQ = 1.5;
        return p;
    }
};
}
