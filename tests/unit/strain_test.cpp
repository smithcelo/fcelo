// Temperatura e retração: deformação livre, esforços dos pilares e combinações.
#include "core/building/Length.h"
#include "core/combinations/Combinations.h"
#include "core/concrete/Formulas.h"
#include "core/concrete/Takeoff.h"
#include "core/slabs/SlabDesign.h"
#include "core/solver/Expanded.h"
#include "core/solver/Solver.h"
#include "helpers/Building.h"
#include "persistence/ProjectSerializer.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <cmath>

using namespace viga;
using model::StructuralModel;
using tests::Building;

namespace {
constexpr double kE = 25e9;
StructuralModel library() {
    StructuralModel m;
    model::Material c, s;
    c.name = "Concreto C25", c.e = kE, c.poisson = 0.2, c.strengthCompression = 25e6;
    s.name = "Aço", s.e = 200e9, s.poisson = 0.3;
    EXPECT_FALSE(m.putMaterial(c));
    EXPECT_FALSE(m.putMaterial(s));
    EXPECT_FALSE(m.putSection({0, "P", 0, 0, "cm2", "cm4", "square", {0.3}, "cm"}));
    return m;
}
double lift(const solver::Results3d& r, int node, std::size_t k) {
    for (const auto& d : r.displacements)
        if (d.node == node) return d.value[k];
    return 1e9;
}
solver::Analysis strained(const StructuralModel& m, solver::Strain strain, solver::Options o = {}) {
    solver::SolveScope scope;
    scope.strain = strain;
    return solver::solveExpanded(solver::expand(m, o), o, scope);
}
}

TEST(Strain, FreeBarsGrowAndHeldBarsPush) {
    for (const bool flat : {true, false}) {
        auto m = library();
        // Duas barras alinhadas de 4 m: concreto e aço; a ponta solta e, depois, presa.
        if (flat) {
            for (int i = 0; i < 3; ++i) ASSERT_FALSE(m.addNodeAt(4.0 * i, 0, false));
        } else {
            for (int i = 0; i < 3; ++i) ASSERT_FALSE(m.addNode3d({0, 4.0 * i, 0}, false));
        }
        ASSERT_FALSE(m.addElement(1, 2));
        ASSERT_FALSE(m.addElement(2, 3));
        ASSERT_FALSE(m.assign({1}, 1, 1));
        ASSERT_FALSE(m.assign({2}, 2, 1));
        ASSERT_FALSE(m.setSupport(1, flat ? model::kFixed : model::kFixed3d));
        const solver::Strain s{-25e-5, -10e-5};
        const double free = 4 * (-25e-5 - 10e-5);
        auto r = strained(m, s);
        ASSERT_TRUE(r.results || r.spatial) << flat;
        if (flat) {
            EXPECT_NEAR(r.results->displacements.back().u, free, 1e-12);
            EXPECT_NEAR(r.results->maxAxial.value, 0, 1e-3);
            EXPECT_NEAR(r.results->pieces.back().axialDisplacement(4), free, 1e-12) << "também ao longo da barra";
        } else {
            EXPECT_NEAR(lift(*r.spatial, 3, 1), free, 1e-12);
            EXPECT_NEAR(r.spatial->members[0].effort[0].max, 0, 1e-3);
            EXPECT_NEAR(r.spatial->pieces.back().moved(4)[0], free, 1e-12);
        }
        ASSERT_FALSE(m.setSupport(3, flat ? model::kFixed : model::kFixed3d));
        r = strained(m, s);
        const double pull = -free / (4 / (kE * 0.09) + 4 / (200e9 * 0.09));
        for (const auto type : {solver::AnalysisType::Linear, solver::AnalysisType::PDelta}) {
            solver::Options o;
            o.type = type;
            r = strained(m, s, o);
            const double n = flat ? r.results->maxAxial.value : r.spatial->members[1].effort[0].max;
            EXPECT_NEAR(n, pull, 1e-4 * pull) << flat << int(type);
        }
        if (flat) {
            solver::Options o;
            o.type = solver::AnalysisType::LargeDisplacement;
            EXPECT_NEAR(strained(m, s, o).results->maxAxial.value, pull, 1e-3 * pull);
        }
    }
}

TEST(Strain, EndColumnsBendWithTheShorteningFloor) {
    // Pisos rígidos: o topo do pilar da ponta anda ε·L/2 e, engastado embaixo e em cima, M = 6EIδ/h².
    Building b;
    b.x = {0, 6, 12, 18, 24, 30, 36}, b.y = {0, 5}, b.floors = 1, b.beamB = 0.6, b.beamH = 1.8;
    auto& m = b.build();
    solver::Options o;
    o.diaphragm = true;
    const double eps = -25e-5, e = m.materials().at(b.concrete).e, delta = -eps * 18, h = 3;
    const double inertia = 0.4 * std::pow(0.2, 3) / 12;  // o lado de 20 cm fica em X ou em Y
    const auto r = strained(m, {eps, -10e-5}, o).spatial;
    ASSERT_TRUE(r);
    EXPECT_NEAR(lift(*r, b.node.at({0, 0, 1}), 0), delta, 1e-3 * delta);
    EXPECT_NEAR(lift(*r, b.node.at({6, 1, 1}), 0), -delta, 1e-3 * delta);
    EXPECT_NEAR(lift(*r, b.node.at({3, 0, 1}), 0), 0, 1e-9);
    EXPECT_NEAR(lift(*r, b.node.at({3, 0, 1}), 1), -eps * 2.5, 1e-6) << "e a largura também encurta";
    const auto& column = *std::find_if(r->members.begin(), r->members.end(), [&](const auto& q) { return q.element == b.column.at({0, 0, 1}); });
    const double strong = 0.2 * std::pow(0.4, 3) / 12;
    double shear = 0;
    for (const auto& q : r->reactions)
        if (q.node == b.node.at({0, 0, 0})) shear = std::abs(q.value[0]);
    const double iX = std::abs(shear - 12 * e * inertia * delta / 27) < std::abs(shear - 12 * e * strong * delta / 27) ? inertia : strong;
    EXPECT_NEAR(shear, 12 * e * iX * delta / (h * h * h), 0.05 * shear) << "vigas quase rígidas, um pouco menos";
    const std::size_t weak = iX == strong ? 5 : 4;  // MomentZ no lado forte
    EXPECT_NEAR(std::max(column.effort[weak].max, -column.effort[weak].min), 6 * e * iX * delta / (h * h), 0.05 * 6 * e * iX * delta / (h * h));
    // A tração no meio do piso é a soma das cortantes de um lado.
    double side = 0;
    for (const auto& q : r->reactions)
        if (m.point3d(q.node).x < 17) side += q.value[0];
    ASSERT_EQ(r->pulls.size(), 2u);
    EXPECT_NEAR(r->pulls[0].force, std::abs(side), 1e-6 * std::abs(side));
    EXPECT_NEAR(r->pulls[0].width, 5, 1e-9);
    // Sem o piso rígido, vigas robustas dão quase o mesmo, e a tração aparece nelas.
    o.diaphragm = false;
    const auto loose = strained(m, {eps, eps}, o).spatial;
    ASSERT_TRUE(loose);
    EXPECT_NEAR(lift(*loose, b.node.at({0, 0, 1}), 0), delta, 0.02 * delta);
    double pull = 0;
    for (const auto& q : loose->members)
        if (q.element == b.alongX.at({2, 0, 1}) || q.element == b.alongX.at({2, 1, 1})) pull += q.effort[0].max;
    EXPECT_NEAR(pull, std::abs(side), 0.05 * std::abs(side));
}

TEST(Strain, CombinationsFollowTheNorm) {
    solver::CombinationOptions c;
    solver::StrainOptions s;
    const std::array<bool, model::kActions> present{true, true, true, true, false, false};
    const auto base = solver::combinationsFor(present, c), off = solver::combinationsFor(present, c, {}, s);
    ASSERT_EQ(base.size(), off.size());
    s.enabled = true;
    const auto all = solver::combinationsFor(present, c, {}, s);
    const auto count = [](const auto& list, solver::LimitState state) { return std::count_if(list.begin(), list.end(), [&](const auto& q) { return q.state == state; }); };
    for (std::size_t i = 0; i < base.size(); ++i) {
        EXPECT_EQ(all[i].formula(), base[i].formula()) << "as de sempre vêm primeiro e não mudam";
        EXPECT_FALSE(all[i].imposed());
        EXPECT_FALSE(static_cast<bool>(all[i].strain(s)));
    }
    using enum solver::LimitState;
    EXPECT_EQ(count(all, Ultimate), 3 * count(base, Ultimate));
    EXPECT_EQ(count(all, QuasiPermanent), 1);
    EXPECT_EQ(count(all, Frequent), count(base, Frequent) + 4);
    EXPECT_EQ(count(all, Rare), count(base, Rare) + 4);
    const auto has = [&](const std::string& formula) { return std::any_of(all.begin(), all.end(), [&](const auto& q) { return q.formula() == formula; }); };
    EXPECT_TRUE(has("1,4 G + 1,4 Q + 0,72 T− + 1,2 R"));
    EXPECT_TRUE(has("1,4 G + 1,4 Q + 0,72 T+"));
    EXPECT_TRUE(has("1 G + 1,4 W+X + 0,72 T− + 1,2 R"));
    EXPECT_TRUE(has("G + 0,3 Q + 0,5 T− + R"));
    for (const auto& q : all) {
        if (q.formula() == "1,4 G + 1,4 Q + 0,72 T− + 1,2 R") {
            EXPECT_NEAR(q.strain(s).concrete, -(0.72 * 10e-5 + 1.2 * 15e-5), 1e-12);
            EXPECT_NEAR(q.strain(s).other, -7.2e-5, 1e-12);
        }
        if (q.formula() == "1,4 G + 1,4 Q + 0,72 T+") {
            EXPECT_NEAR(q.strain(s).concrete, 7.2e-5, 1e-12);
        }
    }
    s.fall = 0, s.shrinkage = 0;
    EXPECT_EQ(count(solver::combinationsFor(present, c, {}, s), Ultimate), 2 * count(base, Ultimate)) << "sem encurtar, só o aquecimento";
}

TEST(Strain, LongBuildingsAreWarnedAndDesignedForIt) {
    Building b;
    b.x.clear();
    for (int i = 0; i <= 8; ++i) b.x.push_back(5.0 * i);
    auto& m = b.build();
    EXPECT_NEAR(building::longestFloor(m).length, 40, 1e-9);
    EXPECT_EQ(building::longestFloor(m).axis, 0);
    solver::Options o;
    o.selfWeight = true, o.diaphragm = true, o.combinations.enabled = true;
    const auto said = [](const solver::Combined& all, const char* text) {
        const auto& notes = all.characteristic.spatial->notes;
        return std::any_of(notes.begin(), notes.end(), [&](const auto& n) { return n.find(text) != std::string::npos; });
    };
    const auto off = solver::analyzeCombinations(m, o);
    ASSERT_TRUE(off.solved());
    EXPECT_TRUE(said(off, "40 m sem junta em X"));
    o.strain.enabled = true;
    const auto on = solver::analyzeCombinations(m, o);
    ASSERT_TRUE(on.solved());
    EXPECT_FALSE(said(on, "sem junta"));
    EXPECT_TRUE(said(on, "cm² de aço corrido"));
    const auto& pulls = on.characteristic.spatial->pulls;
    ASSERT_FALSE(pulls.empty());
    EXPECT_TRUE(std::is_sorted(pulls.begin(), pulls.end(), [](const auto& a, const auto& b) { return a.force > b.force; }));
    // As combinações sem temperatura são as mesmas, e o pilar da ponta passa a levar mais momento.
    for (std::size_t i = 0; i < off.list.size(); ++i)
        for (std::size_t k = 0; k < off.analyses[i].spatial->members.size(); ++k)
            ASSERT_EQ(off.analyses[i].spatial->members[k].effort[5].max, on.analyses[i].spatial->members[k].effort[5].max);
    const auto moment = [&](const solver::Combined& all, int bar) {
        double most = 0;
        for (const auto& e : all.envelope.bars)
            if (e.element == bar)
                for (std::size_t k : {4u, 5u}) most = std::max({most, e.max[k].value, -e.min[k].value});
        return most;
    };
    EXPECT_GT(moment(on, b.column.at({0, 1, 1})), 1.3 * moment(off, b.column.at({0, 1, 1})));
    // Com uma junta no meio, os dois lados são prédios à parte.
    Building half;
    half.x = {0, 5, 10, 15, 20};
    EXPECT_NEAR(building::longestFloor(half.build()).length, 20, 1e-9);
    // Sem as combinações, a opção avisa que não faz nada.
    o.combinations.enabled = false;
    const auto alone = solver::analyze(m, o).spatial;
    ASSERT_TRUE(alone);
    EXPECT_TRUE(std::any_of(alone->notes.begin(), alone->notes.end(), [](const auto& n) { return n.find("só entram nas combinações") != std::string::npos; }));
}

TEST(Strain, TheThreeSwitchesAreSaved) {
    persistence::Project p;
    p.model = library();
    const auto version = [](const persistence::Project& q) { return nlohmann::json::parse(persistence::toJson(q)).at("formatVersion").get<std::string>(); };
    const auto plain = persistence::toJson(p);
    EXPECT_EQ(plain.find("soilShared"), std::string::npos) << "projeto antigo não ganha campo";
    EXPECT_EQ(plain.find("strain"), std::string::npos);
    EXPECT_NE(version(p), "17.0");
    EXPECT_FALSE(persistence::fromJson(plain).analysis.soilShared);
    auto q = p;
    q.analysis.soilShared = q.analysis.slabFrames = q.analysis.strain.enabled = true;
    q.analysis.strain.rise = 12, q.analysis.strain.fall = 14, q.analysis.strain.shrinkage = 20e-5;
    EXPECT_EQ(version(q), "17.0");
    const auto back = persistence::fromJson(persistence::toJson(q));
    EXPECT_TRUE(back.analysis == q.analysis);
    auto text = persistence::toJson(q);
    const auto at = text.find("\"rise\": 12");
    ASSERT_NE(at, std::string::npos);
    text.replace(at, 10, "\"rise\": 99");
    EXPECT_THROW(persistence::fromJson(text), std::runtime_error);
}

// O aço corrido do piso: resiste à força inteira, metade em cada face, e emenda na laje vizinha.
TEST(Strain, SlabsCarryTheFloorTension) {
    Building b;
    b.x = {0, 5, 10}, b.y = {0, 4}, b.floors = 2;
    b.build();
    auto designs = slabs::designSlabs(b.m, true);
    const auto before = designs;
    slabs::addTension(b.m, designs, {{3, 0, 60e3}, {3, 1, 20e3}, {9, 0, 90e3}});
    for (std::size_t i = 0; i < designs.size(); ++i) {
        const auto& d = designs[i];
        const std::size_t extra = d.steel.size() - before[i].steel.size();
        if (std::abs(d.rect.z - 3) > 1e-6) {
            EXPECT_EQ(extra, 0u) << "só no piso tracionado";
            continue;
        }
        ASSERT_EQ(extra, 2u);
        const auto& x = d.steel[d.steel.size() - 2];
        EXPECT_EQ(x.face, slabs::SlabFace::Tension);
        EXPECT_TRUE(x.alongX);
        EXPECT_GE(x.provided * 500e6 / 1.15, 60e3);
        EXPECT_EQ(x.bars % 2, 0);
        EXPECT_EQ(x.layers, 2);
        EXPECT_EQ(d.steel.back().layers, 1) << "a menor cabe numa camada só";
        EXPECT_GE(d.steel.back().provided * 500e6 / 1.15, 20e3);
        EXPECT_GE(x.bars * concrete::barArea(x.diameter), 60e3 * d.rect.ly() / (500e6 / 1.15)) << "na largura inteira";
        EXPECT_GT(x.length, d.rect.lx() + 0.2 - 1e-9);
        EXPECT_NEAR(d.steelMass - before[i].steelMass, x.mass + d.steel.back().mass, 1e-9);
    }
    const auto t = concrete::takeoff(b.m, {}, {}, designs), plain = concrete::takeoff(b.m, {}, {}, before);
    double added = 0;
    for (std::size_t i = 0; i < designs.size(); ++i) added += designs[i].steelMass - before[i].steelMass;
    EXPECT_GT(added, 0);
    EXPECT_NEAR(t.steelMass - plain.steelMass, added, 1e-6 * added) << "vai para a lista de aço";
    // Tração desprezível: só o aviso.
    auto slight = before;
    slabs::addTension(b.m, slight, {{3, 0, 5e3}});
    EXPECT_EQ(slight.front().steel.size(), before.front().steel.size());
    EXPECT_NE(slight.front().notes.back().find("menos de 5%"), std::string::npos);
    // E a de um piso ao lado, na mesma cota, não é desta laje.
    auto beside = before;
    slabs::addTension(b.m, beside, {{3, 0, 60e3, {20, 30, 0, 4}}});
    EXPECT_EQ(beside.front().steel.size(), before.front().steel.size());
    // Força que não cabe reprova a laje, com o conselho.
    auto heavy = before;
    slabs::addTension(b.m, heavy, {{3, 0, 3e6}});
    EXPECT_FALSE(heavy.front().ok());
}
