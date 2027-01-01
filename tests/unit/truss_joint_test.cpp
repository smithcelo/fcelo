// Tesouras de chapa dobrada: nó soldado dentro do banzo em U, gusset da mão-francesa, terça no banzo e o desenho 3D.
#include "core/joints/Fields.h"
#include "core/joints/JointDesign.h"
#include "core/joints/Parts.h"
#include "core/solver/Solver.h"
#include "core/steel/ColdFormed.h"
#include "helpers/TrussRoof.h"
#include "visualization/Solids.h"

#include <gtest/gtest.h>

#include <cmath>
#include <iostream>
#include <map>
#include <memory>
#include <numbers>
#include <set>

using namespace viga;
using namespace viga::joints;
using model::Joint;
using model::JointKind;

namespace {
struct Solved {
    tests::TrussRoof roof;
    model::StructuralModel m;
    std::shared_ptr<solver::Results3d> results;
    std::unique_ptr<Ends> ends;
    Solved() : m(roof.build().model) { solve(); }
    void solve() {
        const auto r = solver::analyze(m, {});
        EXPECT_TRUE(r.spatial) << (r.errors.empty() ? "" : r.errors.front());
        if (!r.spatial) return;
        results = std::make_shared<solver::Results3d>(*r.spatial);
        ends = std::make_unique<Ends>(m, std::vector<concrete::LoadCase<solver::Results3d>>{{results.get(), 1.4, "C1"}});
    }
    // Nó do banzo de baixo da segunda tesoura com um montante e uma diagonal.
    int node() const { return m.elements().at(roof.posts[9 + 1]).start; }
    Joint joint() const {
        Joint j;
        j.kind = JointKind::Truss, j.node = node(), j.weld = 0.004, j.offset = 0.010, j.width = 0, j.minimum = false;
        return j;
    }
    JointDesign design(const Joint& j) const { return designJoint(m, j, *ends); }
};
const Check* find(const JointDesign& d, const std::string& name) {
    for (const auto& c : d.checks)
        if (c.name.find(name) != std::string::npos) return &c;
    return nullptr;
}
struct Extent {
    double low = 1e9, high = -1e9;
};
Extent height(const model::StructuralModel& m, int bar) {
    Extent out;
    for (const auto& face : view::barSolid(m, bar).faces)
        for (const auto& p : face.corners) out.low = std::min(out.low, p.z), out.high = std::max(out.high, p.z);
    return out;
}
}

TEST(TrussJoint, FilletsInThinSheetByHand) {
    // Filete curto (L < 25 t), comprido, e a verificação do metal da solda só acima de 2,5 mm.
    EXPECT_NEAR(thinFillet(0.002, 0.040, 400e6, 0.004, 415e6), 0.002 * 0.040 * 400e6 * (1 - 0.01 * 20) / 1.65, 1e-6);
    EXPECT_NEAR(thinFillet(0.002, 0.100, 400e6, 0.004, 415e6), 0.75 * 0.002 * 0.100 * 400e6 / 2.00, 1e-6);
    EXPECT_NEAR(thinFillet(0.004, 0.200, 400e6, 0.003, 415e6), 0.75 * 0.7 * 0.003 * 0.200 * 415e6 / 1.65, 1e-6);
    EXPECT_EQ(thinFillet(0.002, 0, 400e6, 0.004, 415e6), 0);
}

TEST(TrussJoint, WeldAndEccentricityByHand) {
    const Solved s;
    const auto j = s.joint();
    const auto d = s.design(j);
    ASSERT_TRUE(d.errors.empty()) << d.errors.front();
    ASSERT_EQ(d.bars.size(), 3u) << d.place;
    // A diagonal: seno pelo ângulo com o banzo deitado; a força é a do modelo (as pontas são rotuladas).
    const int post = s.roof.posts[10], brace = d.bars[0] == post ? d.bars[1] : d.bars[0];
    const auto& e = s.m.elements().at(brace);
    const auto a = s.m.point3d(e.start), b = s.m.point3d(e.end);
    const double sine = std::abs(b.z - a.z) / s.m.length(brace);
    const double n = std::abs(s.ends->at(brace, j.node).front().n);
    const auto* weld = find(d, s.m.elementName(brace) + ", solda");
    ASSERT_TRUE(weld);
    EXPECT_NEAR(weld->demand, n, 0.02 * n);
    // Filete na borda das duas mesas, em toda a largura (45 mm / seno), com a excentricidade do eixo da barra na mesa.
    const auto p = *metal::profileOf(s.m.sections().at(e.section));
    const double centre = sections::propertiesOf(metal::cold::foldedOf(p)).centre, off = std::abs(p.bf / 2 - centre) / p.bf, share = std::sqrt(1 + 4 * off * off) - 2 * off;
    EXPECT_NEAR(weld->capacity, 2 * share * thinFillet(0.00265, 0.045 / sine, 400e6, 0.004, 415e6), 0.005 * weld->capacity);
    // Só as mesas presas: escoamento e ruptura da área das duas mesas.
    const bool pulls = s.ends->at(brace, j.node).front().n > 0;
    EXPECT_NEAR(find(d, s.m.elementName(brace) + (pulls ? ", ruptura" : ", esmagamento"))->capacity, 2 * 0.045 * 0.00265 * (pulls ? 400e6 / 1.65 : 250e6 / 1.20), 1);
    // Afastar as barras aumenta o momento no banzo.
    auto wide = j;
    wide.offset = 0.080;
    const auto apart = s.design(wide);
    const auto *near = find(d, "momento da excentricidade"), *far = find(apart, "momento da excentricidade");
    ASSERT_TRUE(far);
    EXPECT_GT(far->ratio, near ? near->ratio : 0);
    EXPECT_EQ(find(apart, s.m.elementName(brace) + ", solda")->capacity, weld->capacity);
    // Mais filete ao longo da barra, mais resistência; força mínima de metade da resistência.
    auto longer = j;
    longer.width = 0.015;
    EXPECT_GT(find(s.design(longer), s.m.elementName(brace) + ", solda")->capacity, weld->capacity);
    auto least = j;
    least.minimum = true;
    const double length = s.m.length(brace);
    const double half = 0.5 * (pulls ? metal::tension(p, {250e6, 400e6}, 1).value : metal::compression(p, {250e6, 400e6}, length, length, length).value);
    EXPECT_NEAR(find(s.design(least), s.m.elementName(brace) + ", solda")->demand, std::max(half, n), 0.02 * half);
    EXPECT_EQ(d.views.size(), 2u);
}

TEST(TrussJoint, WrongPiecesSayWhatToDo) {
    Solved s;
    const auto j = s.joint();
    const auto ok = s.design(j);
    ASSERT_TRUE(ok.errors.empty());
    const int post = s.roof.posts[10];
    // Banzo de costas para as diagonais.
    auto m = s.m;
    for (int id : s.roof.bottom) ASSERT_FALSE(m.setRoll(id, std::numbers::pi / 2));
    auto d = designJoint(m, j, *s.ends);
    ASSERT_FALSE(d.errors.empty());
    EXPECT_NE(d.errors.front().find("180°"), std::string::npos) << d.errors.front();
    // Montante atravessado.
    m = s.m;
    ASSERT_FALSE(m.setRoll(post, 0));
    d = designJoint(m, j, *s.ends);
    ASSERT_FALSE(d.errors.empty());
    EXPECT_NE(d.errors.front().find("de lado"), std::string::npos);
    // Altura que não entra no banzo e altura que sobra dentro dele.
    const auto with = [&](double height) {
        auto q = s.m;
        int id = 0;
        EXPECT_FALSE(q.putSection({0, "U", 0, 0, "cm2", "cm4", "ud", {height, 0.045, 0.00265}, "mm"}, &id));
        EXPECT_FALSE(q.assign({post}, std::nullopt, id));
        return designJoint(q, j, *s.ends);
    };
    EXPECT_FALSE(with(0.095).ok());
    EXPECT_NE(with(0.095).failures.front().find("não entra"), std::string::npos);
    EXPECT_FALSE(with(0.080).ok());
    EXPECT_NE(with(0.080).failures.front().find("folgada"), std::string::npos);
    EXPECT_TRUE(with(0.090).failures.empty() || with(0.090).failures.front().find("folgada") == std::string::npos);
    // Um nó sem treliça.
    auto lost = j;
    lost.node = s.m.elements().at(s.roof.ties.front()).end;  // a ponta de uma mão-francesa, no meio da terça
    EXPECT_FALSE(s.design(lost).errors.empty());
}

TEST(TrussJoint, ProposedAtEveryNodeAndSuggestedWithinTheRules) {
    Solved s;
    const auto proposed = proposeJoints(s.m);
    std::map<JointKind, int> kinds;
    for (const auto& j : proposed) ++kinds[j.kind];
    EXPECT_EQ(kinds[JointKind::Truss], 4 * 2 * 9);
    EXPECT_EQ(kinds[JointKind::Purlin], 4 * 9);
    EXPECT_EQ(kinds[JointKind::Seat], 8) << "as duas pontas de cada tesoura";
    EXPECT_EQ(kinds[JointKind::Gusset], 24 + 20) << "12 na terça e 12 no montante das mãos-francesas, e os contraventos nos nós das tesouras";
    for (auto j : proposed) {
        ASSERT_TRUE(suggestJoint(s.m, j, *s.ends)) << kindName(j.kind) << " no nó " << j.node;
        const auto d = s.design(j);
        EXPECT_TRUE(d.ok()) << d.place << " " << (d.failures.empty() ? d.errors.empty() ? "" : d.errors.front() : d.failures.front());
        ASSERT_FALSE(s.m.putJoint(j));
    }
    EXPECT_TRUE(proposeJoints(s.m).empty()) << "nada fica por criar";
    // Papéis e perfis que servem.
    EXPECT_EQ(trussRole(s.m, {s.roof.bottom[1]}), 1);
    EXPECT_EQ(trussRole(s.m, {s.roof.braces[1]}), 2);
    EXPECT_EQ(trussRole(s.m, {s.roof.roof[1]}), 0);
    const auto webs = trussSections(s.m, {s.roof.braces[1]}), chords = trussSections(s.m, {s.roof.bottom[1]});
    ASSERT_FALSE(webs.empty());
    ASSERT_FALSE(chords.empty());
    for (const auto& w : webs) EXPECT_TRUE(w.dimensions[0] <= 0.1 - 2 * 0.00375 + 0.0011 && w.dimensions[0] >= 0.1 - 2 * 0.00375 - 0.0071) << w.name;
    for (const auto& c : chords) EXPECT_NEAR(c.dimensions[0], 0.1, 1e-9) << c.name;
    // Arquivo: volta igual, no formato novo; as mesmas ligações.
    persistence::Project p;
    p.model = s.m;
    const auto json = persistence::toJson(p);
    EXPECT_NE(json.find("\"27.0\""), std::string::npos) << "com o apoio de tesoura, 27.0";
    EXPECT_NE(json.find("\"truss\""), std::string::npos);
    EXPECT_TRUE(persistence::fromJson(json).model == p.model);
}

// Mão-francesa: no banzo de baixo a chapa vai na mesa do montante; em cima, na mesa de baixo da terça.
TEST(TrussJoint, KneeBraceGussetSitsOnThePost) {
    Solved s;
    int checked = 0;
    for (const auto& j : proposeJoints(s.m)) {
        if (j.kind != JointKind::Gusset || !j.bar || s.m.elements().at(j.bar).steel.tie) continue;
        const auto d = s.design(j);
        ASSERT_TRUE(d.errors.empty()) << d.errors.front();
        const bool post = std::find(s.roof.posts.begin(), s.roof.posts.end(), d.bars.back()) != s.roof.posts.end();
        const auto& e = s.m.elements().at(j.bar);
        const auto a = s.m.point3d(e.start), b = s.m.point3d(e.end);
        if (std::abs(a.x - b.x) > 1e-6 || std::abs(std::min(a.z, b.z) - s.roof.z) > 1e-6) continue;  // só as mãos-francesas
        ++checked;
        EXPECT_TRUE(post) << d.place;
        ASSERT_FALSE(d.blocks.empty());
        double low = 1e9;
        for (const auto& q : d.blocks.front().outline) {
            low = std::min(low, q.z);
            EXPECT_GT(std::abs(q.y - (a.z < b.z ? a.y : b.y)), 0.046 - 1e-6) << "fora da face do montante";
        }
        EXPECT_GT(low, s.roof.z + 0.030) << "acima da borda do banzo";
    }
    EXPECT_EQ(checked, 12);
}

// O que o 3D mostra é o que a ligação calcula.
TEST(TrussJoint, SolidsMeetEachOther) {
    Solved s;
    for (auto j : proposeJoints(s.m)) {
        suggestJoint(s.m, j, *s.ends);
        ASSERT_FALSE(s.m.putJoint(j));
    }
    // O banzo fica no eixo do nó e a ponta de cada barra para dentro dele, antes da alma.
    const auto chordP = *metal::profileOf(s.m.sections().at(s.m.elements().at(s.roof.bottom[1]).section));
    const double centre = sections::propertiesOf(metal::cold::foldedOf(chordP)).centre;
    const auto chord = height(s.m, s.roof.bottom[1]);
    EXPECT_NEAR(chord.low, s.roof.z - centre, 1e-4);
    EXPECT_NEAR(chord.high, s.roof.z - centre + 0.05, 1e-4);
    for (const auto* list : {&s.roof.posts, &s.roof.braces})
        for (int id : *list) {
            const auto h = height(s.m, id);
            EXPECT_GT(h.low, chord.low + 0.00375) << s.m.elementName(id);
            EXPECT_LT(h.low, chord.high) << s.m.elementName(id);
        }
    // Os trechos de uma mesma terça sobem juntos, mesmo os que não tocam em suporte nenhum, e a mão-francesa alcança.
    std::map<long, std::set<long>> levels;
    for (int id : s.roof.roof) levels[std::lround(1000 * s.m.point3d(s.m.elements().at(id).start).x)].insert(std::lround(1e4 * height(s.m, id).low));
    EXPECT_EQ(levels.size(), 9u);
    for (const auto& [x, set] : levels) EXPECT_EQ(set.size(), 1u) << "linha em x = " << x;
    int reached = 0;
    for (int id : s.roof.ties) {
        const auto& e = s.m.elements().at(id);
        const auto a = s.m.point3d(e.start), b = s.m.point3d(e.end);
        if (std::abs(a.x - b.x) > 1e-6 || std::abs(std::abs(a.y - b.y) - s.roof.reach) > 1e-6) continue;
        const auto line = levels.at(std::lround(1000 * a.x));
        EXPECT_GT(height(s.m, id).high, *line.begin() / 1e4) << "chega à mesa da terça";
        ++reached;
    }
    EXPECT_EQ(reached, 12);
}

TEST(TrussJoint, RandomMeasuresNeverBreakTheRules) {
    Solved s;
    std::vector<Joint> base;
    for (auto j : proposeJoints(s.m))
        if (j.kind == JointKind::Truss) {
            j.minimum = false;
            EXPECT_TRUE(suggestJoint(s.m, j, *s.ends));
            base.push_back(j);
        }
    ASSERT_EQ(base.size(), 72u);
    const Ends twice(s.m, std::vector<concrete::LoadCase<solver::Results3d>>{{s.results.get(), 2.8, "C1"}});
    unsigned seed = 77;
    const auto random = [&seed](double low, double high) {
        seed = seed * 1664525u + 1013904223u;
        return low + (high - low) * (seed >> 8) / 16777216.0;
    };
    int valid = 0, approved = 0;
    for (int i = 0; i < 1500; ++i) {
        auto j = base[static_cast<std::size_t>(random(0, 71.999))];
        for (auto& field : fieldsOf(j)) {
            if (random(0, 1) < 0.6) continue;
            if (auto* const* flag = std::get_if<bool*>(&field.at)) **flag = random(0, 1) < 0.5;
            else if (auto* const* choice = std::get_if<int*>(&field.at)) **choice = static_cast<int>(random(0, static_cast<double>(field.choices.size()) - 0.001));
            else if (double& v = **std::get_if<double*>(&field.at); v > 0) v *= std::exp(random(-0.5, 0.5));
            else v = random(0, 0.02);
        }
        const auto d = s.design(j);
        if (!d.errors.empty()) continue;
        ++valid;
        ASSERT_TRUE(std::isfinite(d.mass) && d.mass > 0) << i;
        for (const auto& c : d.checks) ASSERT_TRUE(std::isfinite(c.demand) && std::isfinite(c.capacity) && std::isfinite(c.ratio) && c.ratio >= 0) << i << " " << c.name;
        for (const auto& v : d.views)
            for (const auto& line : v.lines)
                for (const auto& q : line.points) ASSERT_TRUE(std::isfinite(q.x + q.y)) << i;
        ASSERT_EQ(d.ok(), designJoint(s.m, j, *s.ends, true).ok()) << "a conta rápida decide igual à completa " << i;
        approved += d.ok();
        EXPECT_GE(designJoint(s.m, j, twice).ratio, d.ratio - 1e-9) << i;
    }
    std::cout << "[nó de treliça] " << valid << " calculadas, " << approved << " atendem\n";
    EXPECT_GT(valid, 1000);
    EXPECT_GT(approved, 200);
}

// Só cargas verticais: o resto de arredondamento na horizontal não pode virar um γz (dava 100 nesta cobertura).
TEST(SpatialGammaZ, VerticalLoadsOnlyGiveNone) {
    const Solved s;
    ASSERT_TRUE(s.results);
    EXPECT_FALSE(s.results->gammaZ[0]);
    EXPECT_FALSE(s.results->gammaZ[1]);
}
