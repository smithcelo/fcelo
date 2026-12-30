#pragma once
#include "core/concrete/Cutting.h"
#include "core/concrete/Purchase.h"
#include "core/concrete/Reference.h"
#include "core/concrete/Takeoff.h"

#include <optional>
#include <string>
#include <vector>

// Lista de materiais com custo, do elemento (lajes, vigas...) ao material, à classe e à bitola.
// Os volumes e o aço são os mesmos do quantitativo (Takeoff); a mais, a área de fôrma e a
// alvenaria das paredes lançadas pelo programa. Unidades SI; massa em kg.
namespace viga::concrete {

enum class BillPart { Slabs, Beams, Columns, Foundations, Stairs, Works, Walls, Joints };
enum class BillKind { Concrete, Steel, Masonry, Form, Other };
inline constexpr int kBillParts = 8, kBillKinds = 5;
const char* billPartName(BillPart p);
const char* billKindName(BillKind k);

// O que se compra com um preço só. Os preços ficam em Purchase: do aço, pela bitola; dos outros,
// pelo nome.
struct BillItem {
    BillPart part = BillPart::Slabs;
    BillKind kind = BillKind::Concrete;
    std::string grade;      // classe: o nome do concreto, "CA-50", o tipo de alvenaria
    std::string name;       // "φ10 mm"; igual à classe se não há mais o que separar
    double diameter = 0;    // só nas barras de aço
    int steel = 0;          // categoria da barra (500, 600)
    std::string unit;       // m³, kg, m², m ou un
    double quantity = 0;    // na unidade de compra; no aço, das barras inteiras, com as sobras
    double net = 0;         // aço: kg que ficam na obra pronta
    double mass = 0;        // aço: kg comprados, também do que se compra por metro ou unidade
    double length = 0;      // aço em barras: m cortados
    double bars = 0;        // aço em barras: parte das barras comerciais que cabe a este elemento
    std::optional<double> price;  // R$ por unidade
    std::optional<double> work;   // mão de obra à parte (concreto e barras), R$ por unidade
    std::string source;           // de onde vem o preço, se não é do usuário
    bool derived = false, own = false, ownWork = false;  // aproximado; preço e mão de obra do usuário
    // A sobra se compra, mas não se monta.
    double worked() const { return diameter > 0 ? net : quantity; }
    std::optional<double> cost() const { return price ? std::optional(*price * quantity + work.value_or(0) * worked()) : std::nullopt; }
};

// Todas as barras de mesma bitola e comprimento, na estrutura inteira.
struct BarLength {
    double diameter = 0;
    int steel = 500;
    int length = 0;         // cm, arredondado para cima
    int quantity = 0;
    double mass = 0;        // kg
};

struct Bill {
    std::vector<BillItem> items;       // por elemento, material, classe e bitola
    std::vector<BarLength> lengths;    // por categoria, bitola e, da maior para a menor, comprimento
    struct Bought {
        double diameter = 0;
        int steel = 500;
        int bars = 0;                  // inteiras, a comprar
    };
    std::vector<Bought> bought;
    double stock = 12;                 // m, da barra comercial
    int unknownWalls = 0;              // paredes sem o tipo gravado: área estimada pela carga
    int typedLoads = 0;                // cargas lineares digitadas sobre vigas
    double typedArea = 0;              // m² de parede que elas dariam
    double total = 0;                  // R$, do que tem preço
    int unpriced = 0;                  // preços que faltam (sem repetir)
};

Bill billOf(const model::StructuralModel& m, const Takeoff& t, const std::vector<CutGroup>& cuts, const Purchase& p,
            const std::vector<slabs::SlabDesign>& floors, const std::map<int, foundations::FootingDesign>& footings,
            const std::vector<stairs::StairDesign>& stairs, const std::vector<works::WorkDesign>& works = {});
}
