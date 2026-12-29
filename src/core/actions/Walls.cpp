#include "core/actions/Walls.h"

#include "core/sections/Shapes.h"

#include <algorithm>

namespace viga::actions {
using model::ElementId;
using model::StructuralModel;

const std::vector<Masonry>& masonryTable() {
    static const std::vector<Masonry> all = {
        {"Bloco cerâmico vazado (vedação)", 9, {700, 1100, 1600}},
        {"Bloco cerâmico vazado (vedação)", 11.5, {900, 1300, 1700}},
        {"Bloco cerâmico vazado (vedação)", 14, {1100, 1500, 1900}},
        {"Bloco cerâmico vazado (vedação)", 19, {1400, 1800, 2300}},
        {"Bloco de concreto vazado (vedação)", 9, {1100, 1500, 1900}},
        {"Bloco de concreto vazado (vedação)", 11.5, {1300, 1700, 2100}},
        {"Bloco de concreto vazado (vedação)", 14, {1400, 1800, 2200}},
        {"Bloco de concreto vazado (vedação)", 19, {1800, 2200, 2600}},
        {"Bloco de concreto estrutural", 14, {2000, 2300, 2700}},
        {"Bloco de concreto estrutural", 19, {2700, 3000, 3400}},
    };
    return all;
}

std::optional<double> wallHeight(const StructuralModel& m, ElementId beam) {
    const auto& e = m.elements().at(beam);
    const double z = m.point3d(e.start).z;
    double next = 1e30;
    for (const auto& [id, other] : m.elements()) {
        if (!m.level(id)) continue;
        const double at = m.point3d(other.start).z;
        if (at > z + 1e-4) next = std::min(next, at);
    }
    if (next > 1e29) return {};
    // Desconta a viga de cima, com a altura da seção desta (eixo a eixo).
    double depth = 0;
    if (const auto s = m.sections().find(e.section); s != m.sections().end() && s->second.shape != "custom")
        if (const auto p = sections::compute(s->second.shape, s->second.dimensions)) depth = p->top + p->bottom;
    const double height = next - z - depth;
    return height > 0 ? std::optional(height) : std::nullopt;
}

int removeWalls(StructuralModel& m, const std::vector<ElementId>& beams) {
    std::vector<int> old;
    for (const auto& [id, load] : m.loads())
        if (load.origin == model::LoadOrigin::Wall && !load.segments.empty() &&
            std::all_of(load.segments.begin(), load.segments.end(), [&](const model::Segment& s) {
                return std::count(beams.begin(), beams.end(), s.element) > 0;
            }))
            old.push_back(id);
    m.remove({}, {}, old);
    return static_cast<int>(old.size());
}

WallReport applyWalls(StructuralModel& m, const std::vector<ElementId>& beams, const WallSettings& s) {
    WallReport out;
    if (beams.empty()) out.errors.push_back("Selecione as vigas que recebem a parede.");
    if (!(s.weight > 0 && s.weight <= 20e3)) out.errors.push_back("Informe o peso da parede por área (até 20 kN/m²).");
    if (!(s.height >= 0 && s.height <= 20)) out.errors.push_back("Altura de parede inválida (até 20 m).");
    if (!(s.openings >= 0 && s.openings < 1)) out.errors.push_back("Desconto de vãos: de 0 a 99%.");
    std::vector<ElementId> top;
    std::vector<ElementId> notBeams;
    for (ElementId id : beams) {
        if (!m.elements().count(id) || !m.level(id)) notBeams.push_back(id);
        else if (s.height == 0 && !wallHeight(m, id)) top.push_back(id);
    }
    if (!notBeams.empty()) out.errors.push_back("Só vigas recebem parede: tire da seleção " + m.elementNames(notBeams) + ".");
    if (!top.empty())
        out.errors.push_back("Não há viga acima de " + m.elementNames(top) + ": informe a altura da parede.");
    if (!out.errors.empty()) return out;
    StructuralModel next = m;
    removeWalls(next, beams);
    for (ElementId id : beams) {
        const double height = s.height > 0 ? s.height : *wallHeight(m, id);
        model::Load load;
        load.type = model::LoadType::Distributed;
        load.value = -s.weight * height * (1 - s.openings);
        load.origin = model::LoadOrigin::Wall;
        load.wall = {s.name, height, s.openings};
        if (const auto error = next.addLoadOnElement(load, id, 0, next.length(id))) {
            out.errors.push_back(*error);
            return out;
        }
        ++out.created;
        out.total += -load.value * next.length(id);
    }
    m = std::move(next);
    return out;
}
}
