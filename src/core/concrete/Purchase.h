#pragma once
#include "core/concrete/Takeoff.h"

#include <map>
#include <optional>
#include <string>
#include <utility>

// Preços informados pelo usuário e custo do quantitativo. O que ele não informa vem da tabela do
// estado escolhido (Reference.h).
namespace viga::concrete {

// Bitola em décimos de milímetro e categoria (500 = CA-50).
using SteelKey = std::pair<int, int>;
SteelKey steelKey(double diameter, int grade);

struct Purchase {
    double stock = 12;     // comprimento da barra comercial (m)
    double profileStock = 6;  // e a dos perfis de chapa dobrada, tubos e cantoneiras (m)
    double useful = 0.5;   // sobra que ainda serve para outro uso (m)
    std::map<std::string, double> materials;  // pelo nome: R$/m³, ou R$/kg nos que não são concreto
    std::map<SteelKey, double> steel;         // R$/kg
    std::string region = "SP";                // tabela que completa os preços; vazia = nenhuma
    std::map<std::string, double> work;       // concreto: lançamento, R$/m³
    std::map<SteelKey, double> steelWork;     // corte, dobra e montagem, R$/kg da obra pronta
    int wallType = 2;                         // alvenaria das paredes sem o tipo gravado (Walls.h)
    bool typedWalls = false;                  // as cargas lineares digitadas sobre vigas são paredes
    bool operator==(const Purchase&) const = default;
};
// Mensagem se algum valor não serve.
std::string checkPurchase(const Purchase& p);

// Concreto se compra por volume; aço e madeira de perfis, por massa.
bool pricedByVolume(const model::StructuralModel& m, int material);

std::optional<double> materialCost(const model::StructuralModel& m, const MaterialVolume& item, const Purchase& p);
// Treliças e enchimento, pelo nome: R$/m ou R$/m³.
std::optional<double> supplyCost(const Supply& item, const Purchase& p);
// mass: a comprada, com as sobras.
std::optional<double> steelCost(double diameter, int grade, double mass, const Purchase& p);
}
