#pragma once
#include "core/concrete/Params.h"
#include "core/model/StructuralModel.h"
#include "core/results/Results.h"
#include "core/results/Results3d.h"
#include "core/steel/CompositeBeam.h"
#include "core/steel/Strength.h"

#include <memory>
#include <optional>

#include <string>
#include <vector>

// Verificação das barras de aço do modelo: junta os trechos em linha, mede os comprimentos sem travamento e
// compara os esforços de todas as combinações com as resistências (core/steel/Strength).
namespace viga::metal {

struct Check {
    std::string name;       // "Compressão", "Flexão em torno de x"...
    double demand = 0, capacity = 0;  // N, N·m, m ou número puro, conforme unit
    enum class Unit { Force, Moment, Length, Plain } unit = Unit::Force;
    double ratio = 0;
    std::string where;      // combinação e posição
    std::string mode;       // estado-limite que manda
    std::vector<std::pair<std::string, double>> steps;
};

struct MemberDesign {
    std::vector<int> elements;  // em linha, do começo ao fim
    std::string name, section, material;
    int sectionId = 0;
    double length = 0, mass = 0;       // m e kg
    double lx = 0, ly = 0, lb = 0;     // os maiores usados (m)
    bool slab = false;                 // laje em cima trava a mesa de cima
    double fy = 0, fu = 0;
    std::vector<Check> checks;         // da mais solicitada à menos
    double ratio = 0;                  // a maior delas; a flecha entra
    std::vector<std::string> failures, notes;
    std::string skipped;               // por que não foi verificada
    std::optional<CompositeDesign> composite;  // trabalhando com a laje
    bool verified() const { return skipped.empty(); }
    bool ok() const { return verified() && failures.empty(); }
};

// Vãos com flecha já verificada pelo cálculo; e o tipo de análise, que decide se o momento da barra é amplificado.
struct Settings {
    std::vector<solver::DeflectionWarning> spans;
    bool secondOrder = false;
    std::shared_ptr<const Stages> stages;  // fases das vigas mistas; nulo se não há
    double sagRatio = 250;                 // o vão/n do projeto
};

bool isSteel(const model::StructuralModel& m, model::ElementId element);
// Pedestal: o concreto em pé entre a sapata e a placa de base de um pilar de aço, sem viga no alto. Mais alto que isto, já é pilar.
inline constexpr double kPedestal = 3.05;
// O nó da placa de base, dado o nó do apoio embaixo dele; 0 se não há pedestal.
model::NodeId pedestalHead(const model::StructuralModel& m, model::NodeId support);
// Trechos em linha com a mesma seção, o mesmo aço e ligação contínua.
std::vector<std::vector<int>> steelMembers(const model::StructuralModel& m);
Rules rulesOf(const model::StructuralModel& m, const std::vector<int>& elements);

template <class R>
std::vector<MemberDesign> designMembers(const model::StructuralModel& m, const std::vector<concrete::LoadCase<R>>& cases, const Settings& settings);

// O perfil mais leve da lista que atende a todas as barras dadas, com os esforços de agora. Nulo se nenhum atende.
template <class R>
const model::Section* lightest(const model::StructuralModel& m, const std::vector<concrete::LoadCase<R>>& cases, const Settings& settings,
                               const std::vector<std::vector<int>>& members, const std::vector<model::Section>& list);

double massPerMetre(const model::Section& section);  // kg/m
}
