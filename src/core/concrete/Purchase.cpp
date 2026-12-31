#include "core/concrete/Purchase.h"

#include <cmath>

namespace viga::concrete {

SteelKey steelKey(double diameter, int grade) { return {static_cast<int>(std::lround(diameter * 1e4)), grade}; }

std::string checkPurchase(const Purchase& p) {
    if (!(p.stock >= 3 && p.stock <= 30)) return "O comprimento da barra comercial deve ficar entre 3 e 30 m.";
    if (!(p.profileStock >= 3 && p.profileStock <= 18)) return "O comprimento da barra dos perfis deve ficar entre 3 e 18 m.";
    if (!(p.useful >= 0 && p.useful < p.stock)) return "A sobra aproveitável deve ser menor que a barra.";
    const auto good = [](double v) { return v >= 0 && v <= 1e6; };
    for (const auto& [name, price] : p.materials)
        if (!good(price)) return "Preço inválido: " + name + ".";
    for (const auto& [name, price] : p.work)
        if (!good(price)) return "Preço da mão de obra inválido: " + name + ".";
    for (const auto* list : {&p.steel, &p.steelWork})
        for (const auto& [key, price] : *list)
            if (!good(price)) return "Preço inválido no aço.";
    return {};
}

bool pricedByVolume(const model::StructuralModel& m, int material) {
    const auto found = m.materials().find(material);
    return found == m.materials().end() || model::looksConcrete(found->second) || !(found->second.unitWeight > 0);
}

std::optional<double> materialCost(const model::StructuralModel& m, const MaterialVolume& item, const Purchase& p) {
    const auto price = p.materials.find(item.name);
    if (price == p.materials.end()) return {};
    return price->second * (pricedByVolume(m, item.material) ? item.volume : item.mass);
}

std::optional<double> supplyCost(const Supply& item, const Purchase& p) {
    const auto price = p.materials.find(item.name);
    if (price == p.materials.end()) return {};
    return price->second * item.quantity;
}

std::optional<double> steelCost(double diameter, int grade, double mass, const Purchase& p) {
    const auto price = p.steel.find(steelKey(diameter, grade));
    if (price == p.steel.end()) return {};
    return price->second * mass;
}
}
