#include "core/concrete/Formulas.h"
#include "core/concrete/Purchase.h"
#include "core/concrete/Takeoff.h"
#include "core/slabs/Ribs.h"
#include "core/slabs/SlabDesign.h"
#include "core/solver/Solver.h"
#include "persistence/ProjectSerializer.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>

// Lajes treliçadas e nervuradas: seção T, peso, cargas e armaduras refeitos à mão; placa
// ortotrópica contra a série de Navier.
namespace {
using namespace viga;
using model::NodeId;
using model::Slab;
using model::SlabKind;
using model::StructuralModel;

StructuralModel frame(const std::vector<double>& xs, const std::vector<double>& ys) {
    StructuralModel m;
    int beam = 0, column = 0;
    EXPECT_FALSE(m.putMaterial({0, "C25", 25e9, "GPa", 2.6e6, 25e6, 25e3, 0.2}));
    EXPECT_FALSE(m.putSection({0, "V", 0, 0, "cm2", "cm4", "rectangle", {0.2, 0.5}, "cm"}, &beam));
    EXPECT_FALSE(m.putSection({0, "P", 0, 0, "cm2", "cm4", "rectangle", {0.2, 0.4}, "cm"}, &column));
    const auto node = [&](double x, double y, double z) {
        if (const auto found = m.nodeAtPoint({x, y, z})) return *found;
        NodeId id = 0;
        EXPECT_FALSE(m.addNode3d({x, y, z}, false, &id));
        return id;
    };
    const auto bar = [&](NodeId a, NodeId b, int section) {
        int id = 0;
        EXPECT_FALSE(m.addElement(a, b, &id));
        EXPECT_FALSE(m.assign({id}, 1, section));
    };
    for (double x : xs)
        for (double y : ys) {
            bar(node(x, y, 0), node(x, y, 3), column);
            EXPECT_FALSE(m.setSupport(node(x, y, 0), model::kFixed3d));
        }
    for (double y : ys)
        for (std::size_t i = 1; i < xs.size(); ++i) bar(node(xs[i - 1], y, 3), node(xs[i], y, 3), beam);
    for (double x : xs)
        for (std::size_t j = 1; j < ys.size(); ++j) bar(node(x, ys[j - 1], 3), node(x, ys[j], 3), beam);
    return m;
}
// H16 (12+4) com EPS, nervura de 10 a cada 50, TR automática.
Slab joist() {
    Slab s;
    s.kind = SlabKind::Joist, s.material = 1, s.thickness = 0.16, s.cover = 0.02, s.finishes = 1e3, s.live = 1.5e3;
    s.ribs.width = 0.10, s.ribs.spacing = 0.50, s.ribs.topping = 0.04, s.ribs.filler = 150, s.ribs.camber = 0.01;
    return s;
}
void fill(StructuralModel& m, Slab s) {
    for (const auto& corners : slabs::bays(m)) {
        s.id = 0, s.corners = corners;
        const auto refused = m.putSlab(s);
        EXPECT_FALSE(refused) << *refused;
    }
}
const slabs::SlabSteel* steel(const slabs::SlabDesign& d, slabs::SlabFace face) {
    for (const auto& s : d.steel)
        if (s.face == face) return &s;
    return nullptr;
}
bool says(const std::vector<std::string>& list, const char* text) {
    return std::any_of(list.begin(), list.end(), [&](const auto& t) { return t.find(text) != std::string::npos; });
}
void near(double value, double expected, double tolerance = 1e-3) { EXPECT_NEAR(value, expected, std::abs(expected) * tolerance + 1e-12); }
}

TEST(Ribs, SectionAndWeightMatchHandCalculation) {
    const auto r = slabs::ribSection(joist());
    // Mesa 50 × 4 e alma 10 × 12: A = 320 cm², yg = (200·14 + 120·6)/320 = 11 cm da base.
    near(r.area, 320e-4);
    near(r.down, 0.11);
    near(r.inertia, (50 * 64 / 12.0 + 200 * 9 + 10 * 1728 / 12.0 + 120 * 25) * 1e-8);
    auto m = frame({0, 3}, {0, 5});
    fill(m, joist());
    // Sem travamento (vão de 3 m): 0,064 m³/m² de concreto e 0,096 de EPS.
    near(slabs::selfLoad(m, m.slabs().begin()->second), 0.064 * 25e3 + 0.096 * 150);
    const auto v = slabs::slabVolumes(m.slabs().begin()->second, *slabs::region(m, m.slabs().begin()->second));
    near(v.concrete, 0.064 * 15);
    near(v.filler, 0.096 * 15);
    EXPECT_EQ(v.ribs, 10);
    near(v.trusses, 30);
    EXPECT_EQ(v.bracing, 0);
}

TEST(Ribs, BracingAndSolidBandsEnterTheVolume) {
    auto s = joist();
    s.ribs.solid = 0.25;
    const slabs::Region region{0, {{0, 0}, {6, 0}, {6, 8}, {0, 8}}, {}};
    const auto v = slabs::slabVolumes(s, region);
    EXPECT_EQ(v.bracing, 2);  // 6 m: uma a cada 2 m
    const double open = 48 - 8 * (2 * 0.25 + 2 * 0.10);
    near(v.filler, open * 0.8 * 0.12);
    near(v.concrete, 48 * 0.16 - v.filler);
}

TEST(Ribs, TrussFollowsTheHeight) {
    auto s = joist();
    EXPECT_EQ(slabs::trussFor(s).name, "TR 12645");
    s.thickness = 0.12;
    EXPECT_EQ(slabs::trussFor(s).name, "TR 8644");
    s.thickness = 0.30, s.ribs.topping = 0.05;
    EXPECT_EQ(slabs::trussFor(s).name, "TR 25856");
    s.ribs.truss = "TR 20756";
    EXPECT_EQ(slabs::trussFor(s).name, "TR 20756");
    near(slabs::trussFor(s).area(), 2 * std::numbers::pi * 0.006 * 0.006 / 4);
}

TEST(Ribs, SimpleJoistsMatchHandCalculation) {
    auto m = frame({0, 4}, {0, 6});
    fill(m, joist());
    const auto d = slabs::designSlabs(m, true).front();
    ASSERT_TRUE(d.ok()) << d.failures.front();
    EXPECT_TRUE(d.ribs.ways.x);
    EXPECT_FALSE(d.ribs.ways.y);
    const double q = d.load, moment = 1.4 * q * 16 / 8 * 0.5;  // por nervura
    const auto* bottom = steel(d, slabs::SlabFace::BottomX);
    ASSERT_NE(bottom, nullptr);
    EXPECT_EQ(steel(d, slabs::SlabFace::BottomY), nullptr);
    near(bottom->md * 0.5, moment, 0.005);
    // Armadura: z por σ = 0,85·fcd na mesa de 50 cm.
    const double depth = 0.16 - 0.02 - bottom->diameter / 2, stress = 0.85 * 25e6 / 1.4;
    const double y = depth * (1 - std::sqrt(1 - 2 * moment / (0.5 * depth * depth * stress)));
    EXPECT_LT(y, 0.04);
    const double area = moment / (500e6 / 1.15 * (depth - y / 2));
    near(bottom->required * 0.5, area, 0.01);
    // Os dois fios de 5 mm da treliça contam.
    near(bottom->provided * 0.5, 2 * concrete::barArea(0.005) + bottom->perRib * concrete::barArea(bottom->diameter));
    EXPECT_GE(bottom->provided, bottom->required);
    EXPECT_EQ(bottom->bars, 12 * bottom->perRib);
    // Cortante: q·l/2 por nervura, contra VRd1 com bw = 10 cm.
    near(d.ribs.vd, 1.4 * q * 2 * 0.5);
    const double rho = bottom->provided * 0.5 / (0.10 * depth), fctd = 0.7 * 0.3 * std::pow(25, 2.0 / 3) * 1e6 / 1.4;
    near(d.ribs.vrd, 0.25 * fctd * (1.6 - depth) * (1.2 + 40 * rho) * 0.10 * depth);
    // Flecha elástica 5ql⁴/384EI com a carga quase permanente.
    const auto r = slabs::ribSection(joist());
    near(d.elastic, 5 * d.quasi * 256 / (384 * 25e9 * r.inertia / 0.5), 0.005);
    near(d.limit, 4.0 / 250);
    // Capa: tela mínima nas duas direções.
    const auto* mesh = steel(d, slabs::SlabFace::Topping);
    ASSERT_NE(mesh, nullptr);
    EXPECT_GE(mesh->provided, 0.6e-4);
    EXPECT_LE(mesh->spacing, 1 / 3.0);
}

TEST(Ribs, OnlyTheCrossedBeamsReceiveTheLoad) {
    auto m = frame({0, 4}, {0, 6});
    fill(m, joist());
    const auto out = slabs::loaded(m, true);
    ASSERT_TRUE(out.errors.empty());
    const double q = slabs::totalLoad(m, m.slabs().begin()->second, true);
    near(out.total, q * 24);
    for (const auto& [id, l] : out.model.loads()) {
        const auto& e = m.elements().at(l.segments[0].element);
        EXPECT_NEAR(m.point3d(e.start).x, m.point3d(e.end).x, 1e-9);  // vigas ao longo de Y
    }
    const auto r = solver::analyze(m, solver::Options{});
    ASSERT_TRUE(r.spatial);
}

TEST(Ribs, ContinuousOneWaySpansFollowTheBeamFormulas) {
    auto m = frame({0, 5, 10}, {0, 20});
    auto s = joist();
    s.thickness = 0.25, s.ribs.topping = 0.05, s.ribs.continuous = true, s.ribs.way = 1;
    fill(m, s);
    const auto all = slabs::designSlabs(m, true);
    ASSERT_EQ(all.size(), 2u);
    const auto& d = all[0];
    EXPECT_TRUE(d.continuous[1]);
    EXPECT_FALSE(d.continuous[0]);  // paralelo às nervuras: não passa momento
    near(d.top[1], d.load * 25 / 8, 0.01);
    near(d.mxBottom, 9 * d.load * 25 / 128, 0.01);
    // Reação 5/8 no apoio do meio, dos dois lados.
    double middle = 0;
    const auto out = slabs::loaded(m, true);
    for (const auto& [id, l] : out.model.loads()) {
        const auto at = m.point3d(m.elements().at(l.segments[0].element).start);
        if (std::abs(at.x - 5) < 1e-6) middle -= l.value * (l.segments[0].b - l.segments[0].a);
    }
    near(middle, 2 * 0.625 * d.load * 5 * 20);
    // Sem contar com a continuidade, cada vão se resolve sozinho e em cima vai só o contra fissuras.
    auto alone = frame({0, 5, 10}, {0, 20});
    s.ribs.continuous = false;
    fill(alone, s);
    const auto simple = slabs::designSlabs(alone, true).front();
    near(simple.mxBottom, simple.load * 25 / 8, 0.005);
    const auto* top = steel(simple, slabs::SlabFace::Top);
    ASSERT_NE(top, nullptr);
    near(top->md, 0.15 * 1.4 * simple.load * 25 / 8);
}

TEST(Ribs, TwoWayGridMatchesTheNavierSeries) {
    // Grelha sem rigidez à torção, apoiada nos quatro lados.
    const double a = 8, b = 6, dx = 3e7, dy = 2e7, q = 8e3;
    slabs::PlatePanel panel{0, a, 0, b};
    panel.ribs = slabs::PlateStiffness{dx, dy, 0, dx * 1e-6};
    panel.load = {q, q};
    const auto f = slabs::solvePlates({panel}, 0.25).front();
    double w = 0, mx = 0, my = 0;
    const double pi = std::numbers::pi;
    for (int m = 1; m < 80; m += 2)
        for (int n = 1; n < 80; n += 2) {
            const double sign = ((m + n) / 2) % 2 ? 1 : -1;  // sen(mπ/2)·sen(nπ/2)
            const double term = 16 * q / (pi * pi * m * n) / (std::pow(pi, 4) * (dx * std::pow(m / a, 4) + dy * std::pow(n / b, 4))) * sign;
            w += term, mx += dx * std::pow(m * pi / a, 2) * term, my += dy * std::pow(n * pi / b, 2) * term;
        }
    const auto& c = f.at(f.nx / 2, f.ny / 2);
    near(c.w[0], w, 0.01);
    near(c.mx[0], mx, 0.015);
    near(c.my[0], my, 0.015);
}

TEST(Ribs, TwoWayRibShearMatchesTheNavierSeries) {
    auto m = frame({0, 6}, {0, 6});
    Slab s;
    s.kind = SlabKind::Ribbed, s.material = 1, s.thickness = 0.30, s.cover = 0.02, s.live = 2e3;
    s.ribs.width = 0.12, s.ribs.spacing = 0.60, s.ribs.topping = 0.05, s.ribs.way = 3, s.ribs.filler = 0;
    fill(m, s);
    const auto d = slabs::designSlabs(m, true).front();
    ASSERT_TRUE(d.ok()) << d.failures.front();
    // Qx no meio do lado de uma grelha quadrada sem torção: Σ D (mπ/a)³ w_mn cos(0) sen(nπ/2).
    double shear = 0, quarter = 0;
    const double pi = std::numbers::pi, a = 6, q = d.design;
    for (int i = 1; i < 400; i += 2)
        for (int j = 1; j < 400; j += 2)
            shear += 16 * q / (pi * pi * i * j) * std::pow(i * pi / a, 3) / (std::pow(pi / a, 4) * (std::pow(i, 4) + std::pow(j, 4))) * ((j / 2) % 2 ? -1 : 1);
    for (int i = 1; i < 400; i += 2)
        for (int j = 1; j < 400; j += 2)
            quarter += 16 * q / (pi * pi * i * j) * std::pow(i * pi / a, 3) / (std::pow(pi / a, 4) * (std::pow(i, 4) + std::pow(j, 4))) * ((j / 2) % 2 ? -1 : 1) * std::cos(i * pi / 4);
    EXPECT_GT((shear - quarter) / (a / 4), slabs::kTwoWayRelief * q);
    near(d.ribs.vd, shear * 0.6, 0.04);
    near(d.mxBottom, d.myBottom, 0.01);
}

TEST(Ribs, SidesThatAreNotJoinedTurnFreely) {
    slabs::PlatePanel left{0, 4, 0, 16}, right{4, 8, 0, 16};
    left.load = right.load = {1e4, 1e4};
    left.rigidity = right.rigidity = 1e7;
    left.poisson = right.poisson = 0;
    left.joined = right.joined = {false, false, false, false};
    const auto f = slabs::solvePlates({left, right}, 0.25);
    near(f[0].at(f[0].nx / 2, f[0].ny / 2).mx[0], 1e4 * 16 / 8, 0.02);
    EXPECT_NEAR(f[0].at(f[0].nx, f[0].ny / 2).mx[0], 0, 1e4 * 0.05);
}

TEST(Ribs, SolidBandIsAskedForAndThenAccepted) {
    auto m = frame({0, 6}, {0, 9});
    auto s = joist();
    s.thickness = 0.25, s.ribs.topping = 0.05, s.live = 5e3, s.ribs.width = 0.08;
    fill(m, s);
    const auto d = slabs::designSlabs(m, true).front();
    ASSERT_GT(d.ribs.wanted, 0);
    EXPECT_TRUE(says(d.failures, "faça faixa maciça de"));
    // À mão: V(e) = q·(l/2 − e)·s = VRd1.
    const double q = d.design, e = 3 - d.ribs.vrd / (q * 0.5);
    EXPECT_GE(d.ribs.wanted, e);
    EXPECT_LE(d.ribs.wanted, e + 0.10);
    s = m.slabs().begin()->second;
    s.ribs.solid = d.ribs.wanted;
    EXPECT_FALSE(m.putSlab(s));
    const auto again = slabs::designSlabs(m, true).front();
    EXPECT_EQ(again.ribs.wanted, 0);
    EXPECT_FALSE(says(again.failures, "faixa maciça"));
    EXPECT_LE(again.ribs.vd, again.ribs.vrd);
}

TEST(Ribs, ShapeLimitsAreChecked) {
    const auto failures = [](const std::function<void(Slab&)>& change) {
        auto m = frame({0, 4}, {0, 6});
        auto s = joist();
        change(s);
        fill(m, s);
        return slabs::designSlabs(m, true).front().failures;
    };
    EXPECT_TRUE(failures([](Slab&) {}).empty());
    EXPECT_TRUE(says(failures([](Slab& s) { s.ribs.topping = 0.03; }), "Capa abaixo do mínimo"));
    EXPECT_TRUE(says(failures([](Slab& s) { s.ribs.spacing = 0.75, s.ribs.width = 0.10; }), "mais de 65 cm"));
    EXPECT_TRUE(says(failures([](Slab& s) { s.ribs.spacing = 1.20, s.ribs.width = 0.20, s.ribs.topping = 0.07; }), "mais de 110 cm"));
    EXPECT_TRUE(says(failures([](Slab& s) { s.ribs.width = 0.045; }), "menos de 5 cm"));
    EXPECT_TRUE(says(failures([](Slab& s) { s.ribs.truss = "TR 25856"; }), "não cabe na altura"));
    EXPECT_TRUE(says(failures([](Slab& s) { s.ribs.camber = 0; }), "contraflecha"));
    EXPECT_TRUE(says(failures([](Slab& s) { s.ribs.camber = 0.02; }), "l/350"));
    // Dados sem sentido nem entram no modelo.
    auto m = frame({0, 4}, {0, 6});
    auto s = joist();
    s.corners = slabs::bays(m).front(), s.ribs.way = 3;
    EXPECT_TRUE(m.putSlab(s));
    s.ribs.way = 0, s.ribs.topping = 0.15;
    EXPECT_TRUE(m.putSlab(s));
}

TEST(Ribs, CrackedInertiaMatchesHandCalculation) {
    const auto r = slabs::ribSection(joist());
    const double d = 0.135, area = 1.5e-4, modulus = 25e9, n = 210.0 / 25;
    const double mr = 1.2 * concrete::fctm(25e6) * r.inertia / r.down;
    EXPECT_DOUBLE_EQ(slabs::ribCracking(r, d, 25e6, modulus, 0.9 * mr, area), 1);
    // Momento enorme: só o estádio II, com a linha neutra na mesa de 50 cm.
    const double x = n * area / 0.5 * (std::sqrt(1 + 2 * d * 0.5 / (n * area)) - 1);
    ASSERT_LT(x, 0.04);
    const double second = 0.5 * x * x * x / 3 + n * area * (d - x) * (d - x);
    near(slabs::ribCracking(r, d, 25e6, modulus, 1e3 * mr, area), r.inertia / second);
}

TEST(Ribs, MeshAndYieldLinesAgreeOnStiffBeams) {
    auto m = frame({0, 5}, {0, 12});
    auto beam = m.sections().at(1);
    beam.dimensions = {0.3, 3.0};
    EXPECT_FALSE(m.putSection(beam));
    fill(m, joist());
    const auto lines = slabs::designSlabs(m, true).front(), mesh = slabs::designSlabs(m, true, 1.4, 1.4, {true, 1e-6, false}).front();
    ASSERT_TRUE(mesh.meshed);
    near(mesh.mxBottom, lines.mxBottom, 0.05);  // a viga lateral segura a borda da capa
    near(mesh.ribs.vd, lines.ribs.vd, 0.05);
    near(mesh.elastic, lines.elastic, 0.05);
    near(slabs::loaded(m, true, {true}).total, slabs::loaded(m, true).total);
}

TEST(Ribs, CantileverNeedsContinuity) {
    auto m = frame({0, 5}, {0, 6});
    auto s = joist();
    s.thickness = 0.25, s.ribs.topping = 0.05, s.ribs.way = 1, s.ribs.camber = 0;
    fill(m, s);
    s.id = 0, s.corners = {*m.nodeAtPoint({5, 0, 3}), 0, 0, 0};
    s.outline = {{0, 0}, {1.2, 0}, {1.2, 6}, {0, 6}};
    int id = 0;
    EXPECT_FALSE(m.putSlab(s, &id));
    auto all = slabs::designSlabs(m, true);
    EXPECT_TRUE(all.back().cantilever);
    EXPECT_TRUE(says(all.back().failures, "continuidade"));
    for (int k : {1, id}) {
        auto fixed = m.slabs().at(k);
        fixed.ribs.continuous = true;
        EXPECT_FALSE(m.putSlab(fixed));
    }
    all = slabs::designSlabs(m, true);
    EXPECT_FALSE(says(all.back().failures, "continuidade"));
    double top = 0;
    for (const auto& t : all.front().steel)
        if (t.face == slabs::SlabFace::Top && std::abs(t.at - 5) < 1e-6) top = t.md;
    const double statics = 1.4 * all.back().load * 1.2 * 1.2 / 2;
    EXPECT_GT(top, statics * 0.95);
    EXPECT_LT(top, statics * 1.8);  // concentra junto dos pilares
}

TEST(Ribs, TakeoffListsTrussesAndFiller) {
    auto m = frame({0, 4}, {0, 6});
    const auto bare = concrete::takeoff(m, {});
    fill(m, joist());
    const auto designs = slabs::designSlabs(m, true);
    const auto t = concrete::takeoff(m, {}, {}, designs);
    ASSERT_EQ(t.supplies.size(), 2u);
    EXPECT_EQ(t.supplies[0].name, "Treliça TR 12645");
    near(t.supplies[0].quantity, 48);
    near(t.supplies[0].mass, 48 * 0.886);
    EXPECT_EQ(t.supplies[1].name, "Enchimento de EPS");
    near(t.supplies[1].quantity + t.slabVolume, 24 * 0.16);
    near(t.volume - bare.volume, t.slabVolume);
    // As barras do cálculo estão na relação de aço, sem a treliça.
    double mass = 0;
    for (const auto& p : t.pieces) mass += p.mass() - p.lapMass();
    near(mass, designs[0].steelMass, 0.01);
    concrete::Purchase prices;
    prices.materials["Treliça TR 12645"] = 10;
    near(concrete::supplyCost(t.supplies[0], prices).value_or(0), 480);
    EXPECT_FALSE(concrete::supplyCost(t.supplies[1], prices));
}

TEST(Ribs, FilesKeepEverythingAndOldOnesDoNotChange) {
    persistence::Project p;
    p.model = frame({0, 4}, {0, 6});
    auto s = joist();
    s.ribs.truss = "TR 12646", s.ribs.solid = 0.3, s.ribs.continuous = true, s.ribs.way = 1;
    fill(p.model, s);
    const auto text = persistence::toJson(p);
    EXPECT_NE(text.find("\"10.0\""), std::string::npos);
    EXPECT_EQ(persistence::fromJson(text).model.slabs(), p.model.slabs());
    Slab solid;
    solid.id = 1, solid.material = 1, solid.corners = p.model.slabs().begin()->second.corners;
    EXPECT_FALSE(p.model.putSlab(solid));
    const auto plain = persistence::toJson(p);
    EXPECT_EQ(plain.find("\"10.0\""), std::string::npos);
    EXPECT_EQ(plain.find("ribs"), std::string::npos);
    EXPECT_EQ(plain.find("slabEdgeSteel"), std::string::npos);
}

TEST(Slab, EdgeSteelIsAnOption) {
    auto m = frame({0, 4, 8}, {0, 5});
    Slab s;
    s.material = 1, s.thickness = 0.10, s.live = 2e3;
    fill(m, s);
    slabs::MeshOptions options;
    const auto before = slabs::designSlabs(m, true), same = slabs::designSlabs(m, true, 1.4, 1.4, options);
    EXPECT_EQ(before[0].steel.size(), same[0].steel.size());
    options.edgeSteel = true;
    const auto after = slabs::designSlabs(m, true, 1.4, 1.4, options);
    const auto tops = [](const slabs::SlabDesign& d) {
        return std::count_if(d.steel.begin(), d.steel.end(), [](const auto& t) { return t.face == slabs::SlabFace::Top; });
    };
    EXPECT_EQ(tops(before[0]), 1);
    EXPECT_EQ(tops(after[0]), 4);
    for (const auto& t : after[0].steel)
        if (t.face == slabs::SlabFace::Top && t.edge != 1) {
            near(t.required, 0.67 * 0.0015 * 0.10);
            near(t.length, 0.15 * 4 + 0.05);
        }
    // Embaixo e no apoio do meio nada muda.
    for (std::size_t i = 0; i < 2; ++i) near(after[0].steel[i].mass, before[0].steel[i].mass);
    EXPECT_GT(after[0].steelMass, before[0].steelMass);
}
