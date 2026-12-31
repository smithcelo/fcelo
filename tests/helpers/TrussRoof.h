#pragma once
#include "core/materials/Presets.h"
#include "persistence/ProjectSerializer.h"

#include <gtest/gtest.h>

#include <cmath>
#include <map>
#include <numbers>
#include <string>
#include <vector>

// Cobertura com tesouras de chapa dobrada: banzos em U, diagonais em U soldadas dentro deles, terças Ue no nó de cima,
// contravento em X no plano das terças e travamento do banzo de baixo, no primeiro vão.
namespace viga::tests {
struct TrussRoof {
    double span = 12, bay = 5, low = 0.6, high = 1.2, z = 4, reach = 1;
    int panels = 8, bays = 3;
    std::string chord = "U dobrado 100 x 50 x 3,75", purlin = "Ue 200 x 75 x 20 x 2,25";
    std::vector<double> web{0.092, 0.045, 0.00265};
    model::StructuralModel m;
    int steel = 0;
    std::vector<int> top, bottom, braces, posts, roof, ties;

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
    int node(double x, double y, double at) {
        int id = 0;
        EXPECT_FALSE(m.addNode3d({x, y, at}, false, &id));
        return id;
    }
    int bar(int a, int b, int s, bool hinged, double degrees = 0) {
        int id = 0;
        if (const auto error = m.addElement(a, b, &id)) ADD_FAILURE() << *error;
        EXPECT_FALSE(m.assign({id}, steel, s));
        if (hinged) EXPECT_FALSE(m.setReleases(id, model::kReleaseMoment, model::kReleaseMoment));
        if (degrees != 0) EXPECT_FALSE(m.setRoll(id, degrees * std::numbers::pi / 180));
        return id;
    }
    persistence::Project build() {
        for (const auto& item : model::presetMaterials())
            if (item.name.find("A36") != std::string::npos) EXPECT_FALSE(m.putMaterial(item, &steel));
        const int chords = section(chord), purlins = section(purlin), angle = section("L 63,5 x 4,8"), knees = section("L 44,5 x 4,8");
        int inner = 0;
        EXPECT_FALSE(m.putSection({0, "U dobrado 92 x 45 x 2,65", 0, 0, "cm2", "cm4", "ud", web, "mm"}, &inner));
        std::vector<std::vector<int>> up, down;
        const double step = span / panels;
        for (int k = 0; k <= bays; ++k) {
            const double y = k * bay;
            up.emplace_back(), down.emplace_back();
            for (int i = 0; i <= panels; ++i) {
                const double x = i * step, rise = low + (high - low) * (1 - std::abs(x - span / 2) / (span / 2));
                down.back().push_back(node(x, y, z)), up.back().push_back(node(x, y, z + rise));
            }
            const auto &u = up.back(), &d = down.back();
            for (int i = 0; i < panels; ++i) top.push_back(bar(u[i], u[i + 1], chords, false, 90)), bottom.push_back(bar(d[i], d[i + 1], chords, false, -90));
            // Abertura das diagonais para cima: as mesas delas ficam mais longe das do montante, no nó.
            // Montantes e diagonais que descem para o meio: tracionadas com a carga para baixo.
            for (int i = 0; i <= panels; ++i) posts.push_back(bar(d[i], u[i], inner, true, 90));
            for (int i = 0; i < panels; ++i) braces.push_back(i < panels / 2 ? bar(u[i], d[i + 1], inner, true, -90) : bar(d[i], u[i + 1], inner, true, -90));
            auto left = model::kPinned3d, right = model::kPinned3d;
            right.ux = false;
            left.rx = right.rx = true;  // sentada na chapa do apoio, não gira em torno do próprio eixo
            EXPECT_FALSE(m.setSupport(d.front(), left));
            EXPECT_FALSE(m.setSupport(d.back(), right));
        }
        // Mãos-francesas: do banzo de baixo à terça, para ele não sair do plano quando o vento o comprime.
        const auto kneed = [&](int i) { return i == 2 || i == panels / 2 || i == panels - 2; };
        std::map<std::pair<int, int>, int> knee;  // nó na terça, por tesoura
        for (int k = 0; k < bays; ++k)
            for (int i = 0; i <= panels; ++i) {
                std::vector<int> line{up[k][i]};
                const auto at = m.point3d(up[k][i]);
                if (kneed(i)) {
                    line.push_back(knee[{k, i}] = node(at.x, at.y + reach, at.z));
                    if (k == bays - 1) line.push_back(knee[{bays, i}] = node(at.x, at.y + bay - reach, at.z));
                }
                line.push_back(up[k + 1][i]);
                for (std::size_t n = 0; n + 1 < line.size(); ++n) {
                    const int id = bar(line[n], line[n + 1], purlins, false);
                    EXPECT_FALSE(m.setReleases(id, n == 0 ? model::kReleaseMoment : 0u, n + 2 == line.size() ? model::kReleaseMoment : 0u));
                    roof.push_back(id);
                    auto rules = m.elements().at(id).steel;
                    rules.sheeted = true;
                    m.setSteelRules(id, rules);
                    const double width = step * (i == 0 || i == panels ? 0.5 : 1);
                    for (const auto& [value, action] : {std::pair{-150.0, model::Action::Permanent}, std::pair{-250.0, model::Action::Live}, std::pair{600.0, model::Action::WindYPlus}}) {
                        model::Load l;
                        l.type = model::LoadType::Distributed, l.value = value * width, l.action = action;
                        EXPECT_FALSE(m.addLoadOnElement(l, id, 0, m.length(id)));
                    }
                }
            }
        for (const auto& [where, at] : knee) ties.push_back(bar(down[where.first][where.second], at, knees, true));
        const auto tie = [&](int a, int b) {
            const int id = bar(a, b, angle, true);
            ties.push_back(id);
            auto rules = m.elements().at(id).steel;
            rules.tie = true, rules.lx = rules.ly = std::ceil(m.length(id) / 2 * 100) / 100;
            m.setSteelRules(id, rules);
        };
        // X no plano das terças, de dois em dois painéis, e nas pontas, em pé, entre os apoios e as terças da beirada.
        for (int i = 0; i + 2 <= panels; i += 2) tie(up[0][i], up[1][i + 2]), tie(up[0][i + 2], up[1][i]);
        for (int i : {0, panels}) tie(down[0][i], up[1][i]), tie(up[0][i], down[1][i]);
        persistence::Project p;
        p.model = m;
        p.analysis.selfWeight = true, p.analysis.combinations.enabled = true, p.analysis.combinations.gammaQ = 1.5;
        return p;
    }
};
}
