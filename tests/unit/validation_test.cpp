// Compara cada caso de tests/beams com os valores esperados e gera o relatório,
// e confere a compatibilidade dos deslocamentos com o diagrama de momento.
#include "core/solver/Solver.h"
#include "core/units/Number.h"
#include "persistence/ProjectSerializer.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>

namespace fs = std::filesystem;
namespace units = viga::units;
using viga::model::StructuralModel;
using viga::solver::Results;

namespace {
std::vector<std::string> cases() {
    std::vector<std::string> out;
    for (const auto& entry : fs::directory_iterator(fs::path(VIGA_TESTS_DIR) / "beams"))
        if (entry.is_directory()) out.push_back(entry.path().filename().string());
    std::sort(out.begin(), out.end());
    return out;
}

// Valor obtido pelo programa, na unidade de exibição.
double obtained(const Results& r, const nlohmann::json& e) {
    const std::string what = e.at("grandeza");
    if (what == "momento_maximo") return units::toKilo(r.maxMoment.value);
    if (what == "momento_minimo") return units::toKilo(r.minMoment.value);
    if (what == "fator_flambagem") return r.modes.empty() ? NAN : r.modes.front().factor;
    if (what == "cortante_maximo") return units::toKilo(r.maxShear.value);
    if (what == "cortante_minimo") return units::toKilo(r.minShear.value);
    if (what == "momento_em") {
        const double x = e.at("x");
        for (const auto& p : r.pieces)
            if (x >= p.x0 - 1e-9 && x < p.x1 - 1e-9) return units::toKilo(p.moment(x - p.ox));
        return units::toKilo(r.pieces.back().moment(x - r.pieces.back().ox));
    }
    const int node = e.at("no");
    for (const auto& x : r.reactions) {
        if (x.node == node && what == "reacao_forca") return units::toKilo(x.force);
        if (x.node == node && what == "reacao_momento") return units::toKilo(x.moment);
    }
    for (const auto& d : r.displacements) {
        if (d.node == node && what == "deslocamento") return units::toMilli(d.v);
        if (d.node == node && what == "deslocamento_horizontal") return units::toMilli(d.u);
    }
    ADD_FAILURE() << "grandeza desconhecida ou ausente: " << what;
    return NAN;
}

std::string label(const nlohmann::json& e) {
    const std::string what = e.at("grandeza");
    const std::map<std::string, std::string> names{
        {"reacao_forca", "Reação (força)"}, {"reacao_momento", "Reação (momento)"},
        {"momento_maximo", "Momento máximo"}, {"momento_minimo", "Momento mínimo"},
        {"momento_em", "Momento"}, {"cortante_maximo", "Cortante máximo"},
        {"cortante_minimo", "Cortante mínimo"}, {"deslocamento", "Deslocamento vertical"},
        {"deslocamento_horizontal", "Deslocamento horizontal"}, {"fator_flambagem", "Fator crítico λ"}};
    std::string text = names.count(what) ? names.at(what) : what;
    if (e.contains("no")) text += " em N" + std::to_string(e.at("no").get<int>());
    if (e.contains("x")) text += " (x = " + std::to_string(e.at("x").get<int>()) + " m)";
    return text;
}

std::string number(double v) { return units::formatDecimal(std::abs(v) < 1e-9 ? 0 : v); }

std::string describeModel(const StructuralModel& m) {
    std::ostringstream out;
    out << (m.horizontal() ? "- Geometria: nós em x =" : "- Geometria: nós em (x | y) =");
    const char* separator = " ";
    for (const auto& [id, n] : m.nodes()) {
        out << separator << number(n.x);
        if (!m.horizontal()) out << " | " << number(n.y);
        separator = "; ";
    }
    out << " m\n";
    const auto& material = m.materials().at(m.elements().begin()->second.material);
    const auto& section = m.sections().at(m.elements().begin()->second.section);
    out << "- Material: " << material.name << " (E = " << number(material.e / units::unitFactor("GPa")) << " GPa)\n";
    out << "- Seção: " << section.name << " (I = " << number(section.inertia / units::unitFactor("cm4")) << " cm⁴)\n";
    out << "- Apoios (travas):";
    for (const auto& [node, s] : m.supports())
        {
        std::string locks = s.ux ? "X" : "";
        if (s.uy) locks += locks.empty() ? "Y" : ", Y";
        if (s.rz) locks += locks.empty() ? "rotação" : ", rotação";
        out << " N" << node << " (" << locks << ")";
    }
    for (int node : m.hinges()) out << "; rótula em N" << node;
    out << "\n- Cargas:";
    for (const auto& [id, load] : m.loads()) {
        const bool spread = load.type == viga::model::LoadType::Distributed;
        const bool moment = load.type == viga::model::LoadType::PointMoment;
        const auto [from, to] = m.loadEnds(id);
        const auto place = [&m](viga::model::Point point) {
            return m.horizontal() ? number(point.x) : "(" + number(point.x) + " | " + number(point.y) + ")";
        };
        out << " " << number(units::toKilo(load.value)) << (spread ? " kN/m de " : moment ? " kN·m em " : " kN em ")
            << place(from);
        if (spread) out << " a " << place(to);
        out << " m";
        if (load.direction == viga::model::LoadDirection::X) out << ", horizontal";
        out << ";";
    }
    out << (m.horizontal() ? " (positivo: para cima ou anti-horário)\n"
                           : " (positivo: para cima, para a direita ou anti-horário)\n");
    return out.str();
}

// Integra M/EI ao longo de cada elemento e compara com os deslocamentos nodais.
void expectCompatible(const StructuralModel& m, const std::string& name) {
    const auto a = viga::solver::analyze(m);
    ASSERT_TRUE(a.results) << name;
    const Results& r = *a.results;
    const auto at = [&r](int node) {
        for (const auto& d : r.displacements)
            if (d.node == node) return d;
        return viga::solver::Displacement{};
    };
    double scaleV = 1e-9, scaleR = 1e-9;
    for (const auto& d : r.displacements) {
        scaleV = std::max(scaleV, std::abs(d.v));
        scaleR = std::max({scaleR, std::abs(d.rotationLeft), std::abs(d.rotationRight)});
    }
    for (const auto& [id, e] : m.elements()) {
        const double ei = m.materials().at(e.material).e * m.sections().at(e.section).inertia;
        double v = at(e.start).v, rotation = at(e.start).rotationRight;
        for (const auto& p : r.pieces) {
            if (p.element != id) continue;
            const double h = p.s1 - p.s0;
            v += rotation * h + (p.m0 * h * h / 2 + p.v0 * h * h * h / 6 + p.q * h * h * h * h / 24) / ei;
            rotation += (p.m0 * h + p.v0 * h * h / 2 + p.q * h * h * h / 6) / ei;
        }
        EXPECT_NEAR(v, at(e.end).v, 1e-7 * std::max(scaleV, scaleR)) << name << " E" << id;
        EXPECT_NEAR(rotation, at(e.end).rotationLeft, 1e-7 * scaleR) << name << " E" << id;
    }
}
}

TEST(Validation, ReferenceCasesMatchExpectedValues) {
    std::ostringstream report;
    report << "# Relatório de validação\n\nGerado pelos testes automatizados. Cada valor obtido é o "
              "calculado pelo programa nesta execução.\n";
    ASSERT_GE(cases().size(), 9u);
    for (const auto& name : cases()) {
        const fs::path dir = fs::path(VIGA_TESTS_DIR) / "beams" / name;
        std::ifstream in(dir / "esperado.json");
        ASSERT_TRUE(in) << name;
        const auto spec = nlohmann::json::parse(in);
        const auto project = viga::persistence::load(dir / (name + ".viga"));
        const auto& model = project.model;
        const auto a = viga::solver::analyze(model, project.analysis);
        ASSERT_TRUE(a.results) << name;
        const double tolerance = spec.at("tolerancia_relativa");
        report << "\n## " << spec.at("descricao").get<std::string>() << "\n\nModelo: `" << name << ".viga`\n\n"
               << describeModel(model) << "- Fórmulas: " << spec.at("formulas").get<std::string>()
               << "\n- Tolerância relativa: " << tolerance << "\n\n"
               << "| Grandeza | Esperado | Obtido | Unidade | Situação |\n|---|---|---|---|---|\n";
        for (const auto& e : spec.at("esperado")) {
            const double want = e.at("valor"), got = obtained(*a.results, e);
            const double allowed = tolerance * std::max(1.0, std::abs(want));
            const bool ok = std::abs(got - want) <= allowed;
            EXPECT_NEAR(got, want, allowed) << name << ": " << label(e);
            report << "| " << label(e) << " | " << number(want) << " | " << number(got) << " | "
                   << e.at("unidade").get<std::string>() << " | " << (ok ? "confere" : "DIVERGE") << " |\n";
        }
    }
    report << "\n## Comparações externas\n\nFeitas à mão pelo usuário e registradas na auditoria (VAL-001).\n";
    if (const char* dir = std::getenv("VIGA_REPORT_DIR")) {
        std::ofstream out(fs::path(dir) / "validacao.md", std::ios::binary);
        out << report.str();
        EXPECT_TRUE(out.good());
    }
}

TEST(Validation, DisplacementsAreCompatibleWithMomentDiagram) {
    for (const auto& name : cases()) {
        const auto project = viga::persistence::load(fs::path(VIGA_TESTS_DIR) / "beams" / name / (name + ".viga"));
        // A integração de M/EI vale para vigas retas na análise linear.
        if (project.model.horizontal() && project.analysis.type == viga::solver::AnalysisType::Linear)
            expectCompatible(project.model, name);
    }
    // Caso com rótula, momento concentrado e carga parcial.
    expectCompatible(
        viga::persistence::load(fs::path(VIGA_TESTS_DIR) / "integration" / "exemplo_cargas.viga").model,
        "exemplo_cargas");
}
