// Importação de arquivos do Robot (.rtd e .rtb).
#include "core/solver/Solver.h"
#include "helpers/RobotSample.h"
#include "persistence/CompoundFile.h"
#include "persistence/ProjectSerializer.h"
#include "persistence/RobotFile.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <random>

using namespace viga;
using tests::Bytes;
using tests::RobotSample;

namespace {
persistence::RobotImport import(const RobotSample& sample, std::size_t sector = 4096) {
    return persistence::importRobot(tests::compound(sample.files(), sector));
}
bool mentions(const std::vector<std::string>& lines, const std::string& text) {
    return std::any_of(lines.begin(), lines.end(), [&](const auto& l) { return l.find(text) != std::string::npos; });
}
solver::Results3d solve(const persistence::RobotImport& r) {
    solver::Options options;
    options.selfWeight = r.selfWeight;
    const auto a = solver::analyze(r.model, options);
    EXPECT_TRUE(a.spatial) << (a.errors.empty() ? "" : a.errors.front());
    return a.spatial.value_or(solver::Results3d{});
}
std::array<double, 6> at(const auto& list, int node) {
    for (const auto& q : list)
        if (q.node == node) return q.value;
    ADD_FAILURE() << "nó " << node;
    return {};
}
}

TEST(RobotImport, CompoundFileReadsSmallAndLargeParts) {
    Bytes small(100, 7), large(20000);
    for (std::size_t i = 0; i < large.size(); ++i) large[i] = static_cast<std::uint8_t>(i * 31 / 7);
    for (std::size_t sector : {512, 4096}) {
        const persistence::CompoundFile file(tests::compound({{"Raiz", small}, {"A/B/grande", large}, {"A/vazio", {}}}, sector));
        EXPECT_EQ(file.paths(), (std::vector<std::string>{"A/B/grande", "A/vazio", "Raiz"}));
        EXPECT_EQ(file.read("Raiz"), small);
        EXPECT_EQ(file.read("A/B/grande"), large);
        EXPECT_TRUE(file.read("A/vazio").empty());
        EXPECT_THROW(file.read("não há"), std::runtime_error);
    }
}

TEST(RobotImport, BringsGeometrySectionsMaterialAndSupports) {
    for (std::size_t sector : {512, 4096}) {
        const auto r = import({}, sector);
        const auto& m = r.model;
        EXPECT_TRUE(m.validate().empty());
        ASSERT_EQ(m.nodes().size(), 36u);
        ASSERT_EQ(m.elements().size(), 63u) << "a barra inteira e os pedaços dela não se somam";
        EXPECT_EQ(m.point3d(RobotSample::node(2, 1, 3)), (model::Point3{8, 4, 9}));
        ASSERT_EQ(m.supports().size(), 9u);
        for (const auto& [node, s] : m.supports()) {
            EXPECT_EQ(s, model::kFixed3d);
            EXPECT_DOUBLE_EQ(m.point3d(node).z, 0);
        }
        ASSERT_EQ(m.materials().size(), 1u);
        const auto& c = m.materials().begin()->second;
        EXPECT_EQ(c.name, "C30");
        EXPECT_DOUBLE_EQ(c.e, 27e9);
        EXPECT_DOUBLE_EQ(c.poisson, 0.2);
        EXPECT_DOUBLE_EQ(c.unitWeight, 25e3);
        EXPECT_DOUBLE_EQ(c.strengthCompression, 30e6);
        EXPECT_NEAR(c.strengthTension, 2.896e6, 1e3);  // 0,3·30^(2/3)
        for (const auto& [id, e] : m.elements()) {
            const auto& s = m.sections().at(e.section);
            EXPECT_EQ(s.shape, "rectangle");
            EXPECT_EQ(s.dimensions, m.vertical(id) ? (std::vector<double>{0.2, 0.3}) : (std::vector<double>{0.2, 0.5}));
        }
        // Os três trechos do pilar inteiro levam o número dele.
        EXPECT_EQ(std::count_if(r.bars.begin(), r.bars.end(), [](const auto& b) { return b.second == 25; }), 3);
        EXPECT_TRUE(r.selfWeight);
        EXPECT_TRUE(r.warnings.empty()) << r.warnings.front();
        EXPECT_TRUE(mentions(r.notes, "36 nós, 61 barras (63 trechos entre nós) e 9 apoios"));
    }
}

// Valores calculados pelo próprio Robot (versão 2027) nesta mesma estrutura, em cálculo linear com
// peso próprio, lidos do arquivo que ele gravou.
TEST(RobotImport, ResultsMatchTheOnesRobotSaved) {
    const auto r = import({});
    const auto s = solve(r);
    EXPECT_NEAR(s.selfWeight, 481500, 1e-6);
    const auto near6 = [](const std::array<double, 6>& got, const std::array<double, 6>& robot, double tolerance) {
        for (std::size_t i = 0; i < 6; ++i) EXPECT_NEAR(got[i], robot[i], tolerance) << solver::kForceNames[i];
    };
    // O giro e o momento em Y têm aqui o sinal contrário ao do Robot (convenção do 2D).
    near6(at(s.reactions, RobotSample::node(0, 0, 0)), {343.914, 201.969, 40049.5, -202.351, -345.263, 0}, 0.05);
    near6(at(s.reactions, RobotSample::node(1, 0, 0)), {0, 201.969, 59104.1, -202.351, 0, 0}, 0.05);
    near6(at(s.reactions, RobotSample::node(0, 1, 0)), {343.914, 0, 61346.4, 0, -345.263, 0}, 0.05);
    near6(at(s.reactions, RobotSample::node(1, 1, 0)), {0, 0, 80401.1, 0, 0, 0}, 0.05);
    near6(at(s.displacements, RobotSample::node(0, 0, 3)), {1.23898e-06, 7.19493e-07, -0.000135754, -7.53879e-05, -6.20829e-05, 0}, 1e-9);
    near6(at(s.displacements, RobotSample::node(1, 1, 3)), {0, 0, -0.000285436, 0, 0, 0}, 1e-9);
    // Esforços: pilar de canto do 1º andar e a viga da cobertura que sai dele.
    for (const auto& piece : s.pieces) {
        const auto& e = r.model.elements().at(piece.element);
        if (piece.s0 != 0) continue;
        if (e.start == RobotSample::node(0, 0, 0)) {
            EXPECT_NEAR(piece.at(solver::Effort::Axial, 0), -40049.5, 0.05);
            EXPECT_NEAR(std::abs(piece.at(solver::Effort::MomentZ, 0)), 345.3, 0.05);
            EXPECT_NEAR(std::abs(piece.at(solver::Effort::MomentY, 0)), 202.4, 0.05);
        }
        if (e.start == RobotSample::node(0, 0, 3) && e.end == RobotSample::node(1, 0, 3)) {
            EXPECT_NEAR(piece.at(solver::Effort::Axial, 0), -836.3, 0.05);
            EXPECT_NEAR(piece.at(solver::Effort::ShearY, 0), 4437.5, 0.05);
            EXPECT_NEAR(piece.at(solver::Effort::MomentZ, 0), -1335.2, 0.05);
        }
    }
}

TEST(RobotImport, SaysWhenTheSectionNameDoesNotMatchTheSizes) {
    RobotSample sample;
    sample.columnName = "B R30x40";
    const auto r = import(sample);
    EXPECT_TRUE(mentions(r.warnings, "\"B R30x40\" mede 20 × 30 cm"));
    const auto& sections = r.model.sections();
    EXPECT_TRUE(std::any_of(sections.begin(), sections.end(), [](const auto& s) { return s.second.name == "B R30x40 (20x30)"; }));
    sample.columnName = "Pilar 300x200";  // em milímetros, e ao contrário: não engana
    EXPECT_TRUE(import(sample).warnings.empty());
}

TEST(RobotImport, OtherShapesKeepTheirStiffness) {
    RobotSample sample;
    sample.columnName = "W200";
    sample.column = {5.91e-3, 3e-3, 2e-3, 2.05e-7, 4.58e-5, 1.53e-5, 0.203, 0.203};
    auto r = import(sample);
    EXPECT_TRUE(mentions(r.warnings, "\"W200\" não é retangular nem circular"));
    const auto find = [&r](const std::string& name) {
        for (const auto& [id, s] : r.model.sections())
            if (s.name == name) return s;
        return model::Section{};
    };
    EXPECT_EQ(find("W200").shape, "custom");
    EXPECT_DOUBLE_EQ(find("W200").area, 5.91e-3);
    EXPECT_DOUBLE_EQ(find("W200").inertia, 4.58e-5);
    EXPECT_DOUBLE_EQ(find("W200").inertiaWeak, 1.53e-5);
    EXPECT_DOUBLE_EQ(find("W200").torsion, 2.05e-7);
    const double d = 0.4, pi = 3.14159265358979;
    sample.columnName = "C40", sample.column = {pi * d * d / 4, 0, 0, pi * std::pow(d, 4) / 32, pi * std::pow(d, 4) / 64, pi * std::pow(d, 4) / 64, d, d};
    r = import(sample);
    EXPECT_EQ(find("C40").shape, "circle");
    EXPECT_EQ(find("C40").dimensions, std::vector<double>{d});
}

TEST(RobotImport, WhatIsNotReadBecomesAWarning) {
    RobotSample sample;
    sample.turnedRow = 4;
    sample.supportName = "Rotulado", sample.supportFlag = 0x1234;
    std::vector<std::int32_t> release(70, 0);
    release[1] = 3;
    sample.extra["RV6STR/ELA04"] = RobotSample::column_(release);
    // Mais uma carga, de outro tipo.
    std::vector<double> loads(48, 0.0);
    loads[2] = -1, loads[3] = 1, loads[15] = 1, loads[32] = -5000;
    sample.extra["RV6STR/LDREC"] = RobotSample::column_(loads, 128);
    sample.extra["RV6STR/LDTYP"] = RobotSample::column_<std::int16_t>({7, 0, 5});
    sample.extra["RV6STR/LDNUM"] = RobotSample::column_<std::int32_t>({0, 1, 0});
    sample.extra["RV6STR/LDNUM.SBI"] = RobotSample::column_<std::uint32_t>({5});
    const auto r = import(sample);
    EXPECT_TRUE(r.selfWeight);
    EXPECT_TRUE(mentions(r.warnings, "1 carga do Robot não foi trazida"));
    EXPECT_TRUE(mentions(r.warnings, "seção girada no Robot (ângulo gama): 5"));
    EXPECT_TRUE(mentions(r.warnings, "outras características no Robot"));
    EXPECT_TRUE(mentions(r.warnings, "\"Rotulado\" como articulado"));
    for (const auto& [node, s] : r.model.supports()) EXPECT_EQ(s, model::kPinned3d);
    // Tipo desconhecido: entra como engaste, com aviso.
    sample.supportName = "Apoio 7";
    const auto other = import(sample);
    EXPECT_TRUE(mentions(other.warnings, "\"Apoio 7\" como engaste"));
    EXPECT_EQ(other.model.supports().begin()->second, model::kFixed3d);
    // Sem a carga de peso próprio, ele fica desligado.
    sample.extra["RV6STR/LDTYP"] = RobotSample::column_<std::int16_t>({5, 0, 5});
    EXPECT_FALSE(import(sample).selfWeight);
}

TEST(RobotImport, TheBackupFileOpensTheSameWay) {
    RobotSample backup;
    backup.library = "RV6STR.002/";
    EXPECT_EQ(import(backup).model, import({}).model);
}

TEST(RobotImport, TheProjectSavesAndOpensAgain) {
    const auto r = import({});
    persistence::Project p;
    p.model = r.model;
    EXPECT_EQ(persistence::fromJson(persistence::toJson(p)).model, r.model);
}

TEST(RobotImport, BadFilesAreRefusedWithoutHarm) {
    const auto why = [](const Bytes& bytes) -> std::string {
        try {
            persistence::importRobot(bytes);
        } catch (const std::runtime_error& e) {
            return e.what();
        }
        return "";
    };
    EXPECT_EQ(why({}), "Este arquivo não é do Robot (.rtd ou .rtb).");
    EXPECT_EQ(why(Bytes(5000, 'a')), "Este arquivo não é do Robot (.rtd ou .rtb).");
    EXPECT_EQ(why(tests::compound({{"WordDocument", Bytes(300)}})), "Este arquivo não tem uma estrutura do Robot.");
    EXPECT_THROW(persistence::importRobot(std::filesystem::path("não existe.rtd")), std::runtime_error);
    RobotSample odd;
    odd.extra["RV6STR/NDCOR"] = RobotSample::table(12, Bytes(120));
    EXPECT_NE(why(tests::compound(odd.files())).find("formato desconhecido"), std::string::npos);
    // Cortado ou com bytes trocados ao acaso: ou abre, ou recusa; nunca trava nem derruba o programa.
    const Bytes good = tests::compound(RobotSample().files(), 512);
    for (std::size_t n = 0; n < good.size(); n += good.size() / 60) why(Bytes(good.begin(), good.begin() + static_cast<std::ptrdiff_t>(n)));
    std::mt19937 random(7);
    for (int i = 0; i < 400; ++i) {
        Bytes bad = good;
        for (int k = 0; k < 1 + i % 20; ++k) bad[random() % bad.size()] = static_cast<std::uint8_t>(random());
        why(bad);
    }
}
