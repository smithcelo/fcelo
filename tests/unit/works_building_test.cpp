// Muro, reservatório e consolo dentro do projeto: cargas no prédio, arquivo, lista de aço, materiais e pranchas.
#include "core/combinations/Combinations.h"
#include "core/concrete/Bill.h"
#include "core/concrete/Takeoff.h"
#include "core/drawing/Sheets.h"
#include "core/solver/Solver.h"
#include "core/solver/Spatial.h"
#include "core/works/Building.h"
#include "core/works/Fields.h"
#include "core/works/TankAnalysis.h"
#include "core/works/WorkDesign.h"
#include "helpers/Building.h"
#include "persistence/ProjectSerializer.h"
#include "visualization/Solids.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>

using namespace viga;
using viga::tests::Building;

namespace {
// Soma das reações e dos momentos delas em torno da origem.
std::array<double, 6> resultant(const model::StructuralModel& m, const solver::Results3d& r) {
    std::array<double, 6> out{};
    for (const auto& s : r.reactions) {
        const auto p = m.point3d(s.node);
        const std::array<double, 3> f{s.value[0], s.value[1], s.value[2]}, t{s.value[3], -s.value[4], s.value[5]};  // o de frente é em torno de −Y
        for (std::size_t i = 0; i < 3; ++i) out[i] += f[i];
        out[3] += t[0] + p.y * f[2] - p.z * f[1], out[4] += t[1] + p.z * f[0] - p.x * f[2], out[5] += t[2] + p.x * f[1] - p.y * f[0];
    }
    return out;
}
model::Work corbelAt(const Building& b, int column, int direction) {
    model::Work w;
    model::Corbel c;
    c.dead = 80e3, c.live = 30e3, c.column = direction % 2 ? 0.2 : 0.4, c.distance = 0.2;
    w.data = c, w.node = b.m.elements().at(column).start, w.dz = 2, w.direction = direction, w.material = b.concrete;
    return w;
}
model::Work tankOn(const Building& b, int cells) {
    model::Work w;
    model::Tank t;
    t.cells = cells, t.wall = t.bottom = 0.2, t.lx = 5 - 0.2, t.ly = 4 - 0.2;
    w.data = t, w.node = b.node.at({0, 0, b.floors}), w.material = b.concrete;
    return w;
}
solver::Options plain() {
    solver::Options o;
    o.selfWeight = false, o.combinations.enabled = false;
    return o;
}
}

TEST(WorksInBuilding, CorbelsLoadTheColumnWithForceAndMoment) {
    for (int direction : {0, 1, 2, 3}) {
        Building b;
        b.x = {0, 5}, b.y = {0, 4}, b.floors = 1, b.slabs = false;
        b.build();
        auto w = corbelAt(b, b.column.at({1, 1, 1}), direction);
        ASSERT_FALSE(b.m.putWork(w));
        const auto a = solver::analyze(b.m, plain());
        ASSERT_TRUE(a.spatial) << (a.errors.empty() ? "" : a.errors.front());
        const auto r = resultant(b.m, *a.spatial);
        const double force = 110e3, arm = (direction % 2 ? 0.1 : 0.2) + 0.2;
        const double x = 5 + (direction == 0 ? arm : direction == 2 ? -arm : 0), y = 4 + (direction == 1 ? arm : direction == 3 ? -arm : 0);
        EXPECT_NEAR(r[2], force, 1) << direction;
        EXPECT_NEAR(r[3], y * force, 5) << direction << ": a força cai fora do eixo do pilar";
        EXPECT_NEAR(r[4], -x * force, 5) << direction;
        EXPECT_NEAR(r[0], 0, 1);
        // Desligado, nada chega ao prédio.
        b.m.removeWork(1);
        w.toBuilding = false;
        ASSERT_FALSE(b.m.putWork(w));
        const auto off = solver::analyze(b.m, plain());
        ASSERT_TRUE(off.spatial);
        EXPECT_NEAR(resultant(b.m, *off.spatial)[2], 0, 1e-3);
    }
}

TEST(WorksInBuilding, ElevatedTanksReachTheColumns) {
    for (int cells : {1, 2}) {
        Building b;
        b.x = {0, 5, 10}, b.y = {0, 4}, b.floors = 1, b.slabs = false;
        b.build();
        const auto w = tankOn(b, cells);
        ASSERT_FALSE(b.m.putWork(w));
        const auto& t = std::get<model::Tank>(w.data);
        auto o = plain();
        const double inside = cells * t.lx * t.ly, roof = (cells * t.lx + (cells + 1) * 0.2) * (t.ly + 0.4);
        const double water = 10e3 * t.water * inside, live = t.live * roof, finishes = t.finishes * (inside + roof);
        const auto bare = solver::analyze(b.m, o);
        ASSERT_TRUE(bare.spatial) << (bare.errors.empty() ? "" : bare.errors.front());
        EXPECT_NEAR(resultant(b.m, *bare.spatial)[2], water + live + finishes, 1) << "sem peso próprio";
        o.selfWeight = true;
        const auto full = solver::analyze(b.m, o);
        ASSERT_TRUE(full.spatial);
        auto empty = b.m;
        empty.removeWork(1);
        const double own = resultant(b.m, *full.spatial)[2] - resultant(empty, *solver::analyze(empty, o).spatial)[2] - water - live - finishes;
        EXPECT_NEAR(own, works::tankWeight(t, 25e3), 0.001 * own);
        // Seis pilares com duas células: os do meio levam mais.
        const auto all = works::deliveries(b.m, w);
        ASSERT_EQ(all.size(), cells == 2 ? 6u : 4u);
        if (cells == 2) {
            EXPECT_NEAR(all[2].live, 2 * all[0].live, 1);
        }
        // A água é acidental: combina como tal, e a massa da vibração conta com o reservatório.
        solver::VibrationSettings v;
        EXPECT_GT(solver::vibrate(b.m, v).totalMass, solver::vibrate(empty, v).totalMass + 0.9 * own / 9.81);
        // Sem pilar embaixo, o cálculo recusa e diz onde.
        auto lost = w;
        lost.id = 1, lost.dx = 1;
        ASSERT_FALSE(b.m.putWork(lost));
        const auto refused = solver::analyze(b.m, o);
        ASSERT_FALSE(refused.errors.empty());
        EXPECT_NE(refused.errors.front().find("RES1"), std::string::npos);
    }
}

TEST(WorksInBuilding, WindOnTheTankPushesAndTiltsTheColumns) {
    for (int direction : {0, 1})
        for (int cells : {1, 2}) {
            // Girado 90°, o comprimento X do reservatório fica ao longo de Y do prédio.
            Building b;
            if (direction == 0) b.x = {0, 5, 10}, b.y = {0, 4};
            else b.x = {0, 4}, b.y = {0, 5, 10};
            b.floors = 1, b.slabs = false;
            b.build();
            auto w = tankOn(b, cells);
            w.direction = direction;
            if (direction == 1) w.node = b.node.at({1, 0, 1});
            auto& t = std::get<model::Tank>(w.data);
            t.wind = 1.2e3;
            ASSERT_FALSE(b.m.putWork(w));
            ASSERT_EQ(works::landingError(b.m, w), "");
            auto o = plain();
            o.combinations.enabled = true, o.combinations.alternate = false;
            const auto all = solver::analyzeCombinations(b.m, o);
            ASSERT_TRUE(all.solved()) << (all.failures.empty() ? "" : all.failures.front());
            const double tall = t.height + t.bottom + t.lid, wide = cells * t.lx + (cells + 1) * t.wall, deep = t.ly + 2 * t.wall;
            bool seenX = false, seenY = false;
            for (std::size_t i = 0; i < all.list.size(); ++i) {
                const auto& c = all.list[i];
                const auto r = resultant(b.m, *all.analyses[i].spatial);
                const double x = c.factors[2] - c.factors[3], y = c.factors[4] - c.factors[5];
                const double areaX = tall * (direction == 0 ? deep : wide), areaY = tall * (direction == 0 ? wide : deep);
                EXPECT_NEAR(r[0], -x * 1.2e3 * areaX, 2);
                EXPECT_NEAR(r[1], -y * 1.2e3 * areaY, 2);
                seenX = seenX || x != 0, seenY = seenY || y != 0;
                // Momento na base: a força no meio da altura do reservatório, que começa a 3 m.
                const double vertical = c.factors[0] * t.finishes * (cells * t.lx * t.ly + wide * deep) + c.factors[1] * (10e3 * t.water * cells * t.lx * t.ly + t.live * wide * deep);
                const auto middle = [&](std::size_t axis) { return (axis == 0) == (direction == 0) ? cells * 2.5 : 2.0; };
                EXPECT_NEAR(r[2], vertical, 5);
                EXPECT_NEAR(r[4], -vertical * middle(0) - x * 1.2e3 * areaX * (3 + tall / 2), 1e-4 * vertical * 10) << c.name();
                EXPECT_NEAR(r[3], vertical * middle(1) + y * 1.2e3 * areaY * (3 + tall / 2), 1e-4 * vertical * 10) << c.name();
            }
            EXPECT_TRUE(seenX && seenY) << "o vento entra nas combinações";
        }
}

TEST(WorksInBuilding, OnlyWhatLoadsTheBuildingChangesItsAnalysis) {
    Building b;
    b.x = {0, 5}, b.y = {0, 4}, b.floors = 1;
    b.build();
    const auto before = b.m;
    model::Work wall;
    wall.material = b.concrete;
    ASSERT_FALSE(b.m.putWork(wall));
    EXPECT_TRUE(b.m.sameAnalysis(before)) << "o muro não mexe no prédio";
    ASSERT_FALSE(b.m.putWork(corbelAt(b, b.column.at({0, 0, 1}), 0)));
    EXPECT_FALSE(b.m.sameAnalysis(before));
    // Excluir o nó de referência leva a peça junto.
    b.m.remove({b.m.works().at(2).node}, {});
    EXPECT_EQ(b.m.works().size(), 1u);
}

TEST(WorksFile, EveryFieldSurvivesSavingAndOpening) {
    Building b;
    b.x = {0, 5}, b.y = {0, 4}, b.floors = 1;
    persistence::Project p;
    p.model = b.build();
    const std::string without = persistence::toJson(p);
    EXPECT_EQ(without.find("\"works\""), std::string::npos) << "projeto sem as peças não muda";
    model::Work wall, tank, corbel;
    model::Tank t;
    t.place = 2, t.buried = 2, t.lx = 3.5, t.groundwater = 1;
    tank.data = t, corbel.data = model::Corbel{};
    int seed = 0;
    for (auto* w : {&wall, &tank, &corbel}) {
        w->material = b.concrete, w->node = b.node.at({0, 0, 0}), w->dx = 1.5, w->dy = -2, w->dz = 0.25, w->direction = 1 + seed % 3, w->cover = 0.035;
        w->toBuilding = false;
        // Muda cada número um pouco, para que um campo esquecido apareça.
        for (auto& field : works::fieldsOf(*w))
            if (auto* const* value = std::get_if<double*>(&field.at); value && field.key != "phi" && field.key != "distance") **value *= 1 + 0.001 * ++seed;
            else if (auto* const* flag = std::get_if<bool*>(&field.at)) **flag = !**flag;
        const auto error = p.model.putWork(*w);
        ASSERT_FALSE(error) << *error;
    }
    const std::string saved = persistence::toJson(p);
    EXPECT_NE(saved.find("\"18.0\""), std::string::npos) << "versões anteriores perderiam as peças";
    const auto back = persistence::fromJson(saved);
    ASSERT_EQ(back.model.works().size(), 3u);
    for (const auto& [id, w] : p.model.works()) EXPECT_EQ(back.model.works().at(id), w) << id;
    EXPECT_EQ(persistence::toJson(back), saved);
    // A lista de campos cobre a estrutura inteira: mudar tudo por ela não deixa nada igual ao padrão.
    EXPECT_EQ(works::fieldsOf(wall).size(), 35u);
    EXPECT_EQ(works::fieldsOf(tank).size(), 25u);
    EXPECT_EQ(works::fieldsOf(corbel).size(), 16u);
    // Projeto da 0.47: sem o campo da abertura, a tampa continua sem o reforço.
    auto older = saved;
    const auto at = older.find("\"hatch\"");
    ASSERT_NE(at, std::string::npos);
    older.erase(at, older.find('\n', at) + 1 - at);
    EXPECT_EQ(std::get<model::Tank>(persistence::fromJson(older).model.works().at(2).data).hatch, 0);
    auto broken = saved;
    broken.replace(broken.find("\"corbel\""), 8, "\"tower\"");
    EXPECT_THROW(persistence::fromJson(broken), std::runtime_error);
}

TEST(WorksOutput, SteelConcreteAndSheetsAgreeWithTheDesign) {
    model::StructuralModel m;
    int concrete = 0;
    for (const auto& item : model::presetMaterials())
        if (!concrete && item.name.find("C30") != std::string::npos) ASSERT_FALSE(m.putMaterial(item, &concrete));
    for (int kind = 0; kind < 3; ++kind) {
        model::Work w;
        w.material = concrete;
        if (kind == 1) w.data = model::Tank{};
        if (kind == 2) w.data = model::Corbel{};
        if (kind == 0) std::get<model::RetainingWall>(w.data).length = 25;
        ASSERT_TRUE(works::suggestWork(m, w));
        ASSERT_FALSE(m.putWork(w));
    }
    // Uma segunda peça igual sai no mesmo desenho; uma que não atende fica fora do aço.
    auto twin = m.works().at(3);
    twin.id = 0, twin.dx = 5;
    ASSERT_FALSE(m.putWork(twin));
    auto weak = m.works().at(1);
    weak.id = 0, std::get<model::RetainingWall>(weak.data).heel = 0.2;
    ASSERT_FALSE(m.putWork(weak));
    const auto designs = works::designWorks(m);
    ASSERT_EQ(designs.size(), 5u);
    EXPECT_FALSE(designs[4].ok());
    const auto t = concrete::takeoff(m, {}, {}, {}, {}, {}, concrete::kStockLength, designs);
    double steel = 0, volume = 0, laps = 0;
    for (const auto& d : designs) {
        volume += d.volume;
        if (d.ok()) steel += d.steelMass;
    }
    for (const auto& piece : t.pieces) laps += piece.lapMass();
    EXPECT_NEAR(t.volume, volume, 1e-9);
    EXPECT_GT(laps, 0) << "as barras de 25 m são emendadas";
    EXPECT_NEAR(t.steelMass - laps, steel, 1e-6 * steel);
    EXPECT_EQ(t.worksFailing, std::vector<std::string>{"MA5"});
    // Lista de materiais: concreto, aço e fôrma na parte própria.
    const auto bill = concrete::billOf(m, t, {}, {}, {}, {}, {}, designs);
    double cubic = 0, forms = 0, net = 0;
    for (const auto& i : bill.items) {
        EXPECT_EQ(i.part, concrete::BillPart::Works);
        if (i.kind == concrete::BillKind::Concrete) cubic += i.quantity;
        if (i.kind == concrete::BillKind::Form) forms += i.quantity;
        if (i.kind == concrete::BillKind::Steel) net += i.net;
    }
    EXPECT_NEAR(cubic, volume, 1e-9);
    EXPECT_NEAR(net, t.steelMass, 1e-6 * net);
    EXPECT_GT(forms, 100);
    // Pranchas: cada posição da lista aparece no desenho.
    const std::map<int, concrete::Design> beams;
    const std::map<int, concrete::ColumnDesign> columns;
    const std::vector<slabs::SlabDesign> floors;
    const std::map<int, foundations::FootingDesign> feet;
    drawing::SheetData data;
    data.beams = &beams, data.columns = &columns, data.slabs = &floors, data.footings = &feet;
    data.model = &m, data.works = &designs, data.pieces = &t.pieces;
    const auto sheets = drawing::reinforcementSheets(data);
    ASSERT_FALSE(sheets.empty());
    std::string written;
    for (const auto& sheet : sheets)
        for (const auto& text : sheet.drawing.texts) written += text.text + "\n";
    EXPECT_NE(written.find("MUROS, RESERVATÓRIOS E CONSOLOS"), std::string::npos);
    EXPECT_NE(written.find("CON3 = CON4 (2×)"), std::string::npos) << "iguais num desenho só";
    EXPECT_EQ(written.find("MA5"), std::string::npos);
    for (const auto& bar : designs[0].bars) EXPECT_NE(written.find(bar.label), std::string::npos) << bar.label;
}

TEST(WorksOutput, SolidsHaveTheVolumeOfThePieces) {
    model::StructuralModel m;
    const auto volumeOf = [](const view::Solid& s) {
        // Divergência: cada face contribui com (área orientada · centro) / 3, com o sinal pelo lado de fora da peça convexa.
        double low = 1e30, high = -1e30;
        for (const auto& f : s.faces)
            for (const auto& q : f.corners) low = std::min(low, q.z), high = std::max(high, q.z);
        return high - low;
    };
    model::Work wall;
    EXPECT_NEAR(volumeOf(view::workSolid(m, wall)), 3, 1e-12);
    std::get<model::RetainingWall>(wall.data).keyDepth = 0.4, std::get<model::RetainingWall>(wall.data).keyWidth = 0.3;
    EXPECT_NEAR(volumeOf(view::workSolid(m, wall)), 3.4, 1e-12);
    model::Work tank;
    tank.data = model::Tank{}, tank.direction = 1, tank.dx = 10;
    double x0 = 1e30, x1 = -1e30;
    for (const auto& f : view::workSolid(m, tank).faces)
        for (const auto& q : f.corners) x0 = std::min(x0, q.x), x1 = std::max(x1, q.x);
    EXPECT_NEAR(x1, 10 + 0.075, 1e-12) << "girado, a largura vai para −X";
    EXPECT_NEAR(x0, 10 - 3.225, 1e-12);
}
