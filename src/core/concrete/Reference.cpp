#include "core/concrete/Reference.h"

#include "core/actions/Walls.h"
#include "core/materials/Presets.h"
#include "core/slabs/Ribs.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace viga::concrete {
namespace {
using Pair = std::array<double, 2>;  // SP, RJ

int column(const std::string& region) { return region == "SP" ? 0 : region == "RJ" ? 1 : -1; }

// Concreto usinado bombeável, com a bomba e sem o lançamento; o lançamento é o 103673.
struct Concrete {
    int fck;
    Pair price;
    const char* code;
};
constexpr Concrete kConcretes[] = {
    {20, {527.02, 577.58}, "1524"}, {25, {543.76, 595.92}, "1527"}, {30, {560.48, 614.25}, "1525"}, {35, {577.22, 632.59}, "11145"},
    {40, {593.94, 650.92}, "34479"}, {45, {620.60, 680.14}, "34481"}, {50, {663.07, 726.68}, "34483"},
};
constexpr Pair kPouring{56.79, 60.47};

// Vergalhão e armação pronta de pilar ou viga; a diferença é corte, dobra, arame, espaçadores, perdas e montagem.
struct Bar {
    int diameter, grade;  // décimos de milímetro
    Pair bar, placed;
    const char *code, *placedCode;
    bool derived = false;
};
constexpr Bar kBars[] = {
    {50, 600, {6.33, 7.88}, {14.21, 16.25}, "43059", "92759"},  {63, 500, {7.06, 8.78}, {12.72, 14.81}, "32", "92760"},
    {80, 500, {7.10, 8.83}, {11.48, 13.57}, "33", "92761"},     {100, 500, {6.69, 8.32}, {9.97, 11.90}, "34", "92762"},
    {125, 500, {5.80, 7.21}, {8.25, 9.90}, "43055", "92763"},   {160, 500, {5.80, 7.21}, {7.86, 9.50}, "43055", "92764"},
    {200, 500, {6.69, 8.31}, {8.83, 10.72}, "43056", "92765"},  {250, 500, {6.69, 8.31}, {8.67, 10.57}, "43056", "92766"},
    // φ32: a tabela traz o insumo por coeficiente fixo sobre o de 12,5 e 16 mm (11,43 / 9,02 num mesmo relatório; o mesmo
    // coeficiente dá os 6,69 da φ20). A montagem é a da φ25: não há composição própria.
    {320, 500, {7.35, 9.14}, {9.33, 11.40}, "43057", "92766", true},
};

// Material e mão de obra juntos, por m². Lajes, vigas e pilares: compensado resinado, 6 usos, pé-direito
// simples; sapata: tábua, 4 usos; escada: compensado resinado, 4 usos.
struct Service {
    Pair price;
    const char* code;
    bool derived = false;
};
constexpr Service kForms[] = {
    {{49.02, 56.86}, "92518"}, {{143.52, 170.17}, "92460"}, {{80.24, 94.20}, "92423"}, {{157.21, 174.64}, "96535"}, {{313.75, 363.20}, "101980"},
    // Sem um serviço próprio na tabela: vale o de vigas baldrame, a fôrma em pé mais parecida.
    {{157.21, 174.64}, "96535 (fundação)", true},
};
// Na ordem de actions::masonryTable, sem revestimento. O bloco de concreto de 11,5 cm não está no SINAPI: vale a
// média entre 9 e 14 cm. A parede estrutural de 19 cm é a 103320 com o bloco estrutural (25067) no lugar do de vedação.
constexpr Service kWalls[] = {
    {{70.76, 75.09}, "103356"},   {{85.45, 90.90}, "103358"},                  {{91.35, 97.04}, "103360"},   {{110.47, 117.36}, "103362"},
    {{88.92, 86.36}, "103316"},   {{101.81, 99.04}, "média de 103316 e 103318", true}, {{114.69, 111.71}, "103318"}, {{135.62, 131.48}, "103320"},
    {{105.88, 99.69}, "89453"},   {{145.88, 140.29}, "103320 com o bloco 25067", true},
};
constexpr Pair kFoam{586.86, 568.21};
// Treliça de 12 cm com fios de 6, 4,2 e 6 mm (a TR 12646); as outras, pelo mesmo preço por quilo.
constexpr Pair kTruss{5.16, 5.49};
constexpr double kTrussMass = 1.016;
double cents(double v) { return std::round(v * 100) / 100; }
}

const std::vector<Region>& regions() {
    static const std::vector<Region> all{{"SP", "São Paulo"}, {"RJ", "Rio de Janeiro"}};
    return all;
}
const char* regionName(const std::string& code) {
    for (const auto& r : regions())
        if (code == r.code) return r.name;
    return "";
}

std::string masonryName(int type) {
    const auto& all = actions::masonryTable();
    const auto& m = all[static_cast<std::size_t>(std::clamp(type, 0, static_cast<int>(all.size()) - 1))];
    const int tenths = static_cast<int>(std::lround(m.thickness * 10));
    return std::string(m.name) + ", " + std::to_string(tenths / 10) + (tenths % 10 ? "," + std::to_string(tenths % 10) : "") + " cm";
}

std::optional<ReferencePrice> referenceFor(const std::string& region, const std::string& name, const model::StructuralModel& m) {
    const int at = column(region);
    if (at < 0) return {};
    std::optional<model::Material> found;  // cópia: a lista dos predefinidos é temporária
    for (const auto& [id, material] : m.materials())
        if (material.name == name) found = material;
    // Os predefinidos que o projeto ainda não usa também têm preço.
    for (const auto& material : model::presetMaterials())
        if (!found && material.name == name) found = material;
    if (found) {
        const auto& material = *found;
        if (!model::looksConcrete(material)) return {};
        const double fck = material.strengthCompression / 1e6;
        for (const auto& c : kConcretes)
            if (fck <= c.fck + 0.01) return ReferencePrice{c.price[at], kPouring[at], std::string("SINAPI ") + c.code + " e 103673", false};
        return {};
    }
    for (std::size_t i = 0; i < std::size(kForms); ++i)
        if (name == kFormNames[i]) return ReferencePrice{kForms[i].price[at], {}, std::string("SINAPI ") + kForms[i].code, kForms[i].derived};
    for (std::size_t i = 0; i < std::size(kWalls); ++i)
        if (name.rfind(masonryName(static_cast<int>(i)), 0) == 0)
            return ReferencePrice{kWalls[i].price[at], {}, std::string("SINAPI ") + kWalls[i].code, kWalls[i].derived};
    if (name == slabs::fillerName(150)) return ReferencePrice{kFoam[at], {}, "SINAPI 39995", false};
    for (const auto& truss : slabs::trusses())
        if (name == "Treliça " + truss.name) {
            const bool same = std::abs(truss.mass - kTrussMass) < 1e-6;
            return ReferencePrice{cents(kTruss[at] / kTrussMass * truss.mass), {}, same ? "SINAPI 42407" : "SINAPI 42407, pelo quilo", !same};
        }
    return {};
}

std::optional<ReferencePrice> referenceSteel(const std::string& region, const SteelKey& key) {
    const int at = column(region);
    if (at < 0) return {};
    for (const auto& b : kBars)
        if (b.diameter == key.first && b.grade == key.second)
            return ReferencePrice{b.bar[at], cents(b.placed[at] - b.bar[at]), std::string("SINAPI ") + b.code + " e " + b.placedCode, b.derived};
    return {};
}

namespace {
Quote merge(const std::optional<ReferencePrice>& table, std::optional<double> price, std::optional<double> work) {
    Quote out{price, work, price.has_value(), work.has_value(), false, {}};
    if (!table) return out;
    if (!price) out.price = table->price, out.derived = table->derived;
    if (!work) out.work = table->work;
    if (!price || (!work && table->work)) out.source = table->source;
    return out;
}
template <class Map, class Key> std::optional<double> find(const Map& map, const Key& key) {
    const auto found = map.find(key);
    return found == map.end() ? std::nullopt : std::optional<double>(found->second);
}
}

Quote quoteFor(const Purchase& p, const std::string& name, const model::StructuralModel& m) {
    auto price = find(p.materials, name);
    if (!price && std::find(std::begin(kFormNames), std::end(kFormNames), name) != std::end(kFormNames)) price = find(p.materials, std::string(kFormName));
    return merge(referenceFor(p.region, name, m), price, find(p.work, name));
}
Quote quoteSteel(const Purchase& p, const SteelKey& key) { return merge(referenceSteel(p.region, key), find(p.steel, key), find(p.steelWork, key)); }

Purchase completed(const Purchase& p, const Takeoff& t, const model::StructuralModel& m) {
    Purchase out = p;
    const auto add = [&](const std::string& name) {
        if (const auto q = quoteFor(p, name, m); q.price) out.materials[name] = *q.price;
    };
    for (const auto& item : t.materials) add(item.name);
    for (const auto& item : t.supplies) add(item.name);
    for (const auto& item : t.connections) add(item.name);
    for (const auto& item : t.steel)
        if (const auto key = steelKey(item.diameter, item.grade); const auto q = quoteSteel(p, key).price) out.steel[key] = *q;
    return out;
}
}
