#include "core/concrete/Takeoff.h"

#include "core/concrete/Formulas.h"

#include <cmath>

namespace viga::concrete {
namespace {
constexpr double kGravity = 9.81;  // peso específico (N/m³) para massa (kg/m³)
}

Takeoff takeoff(const model::StructuralModel& m, const std::map<int, Design>& designs,
                const std::map<int, ColumnDesign>& columns) {
    Takeoff out;
    std::map<int, MaterialVolume> volumes;
    for (const auto& [id, e] : m.elements()) {
        if (!m.detailOf(id)) std::abs(m.direction(id).y) > 1e-6 ? ++out.columns : ++out.undetailedBeams;
        const auto material = m.materials().find(e.material);
        const auto section = m.sections().find(e.section);
        if (material == m.materials().end() || section == m.sections().end()) {
            ++out.incomplete;
            continue;
        }
        const double volume = section->second.area * m.length(id);
        auto& item = volumes[e.material];
        item.material = e.material;
        item.name = material->second.name;
        ++item.bars;
        item.volume += volume;
        item.mass += volume * material->second.unitWeight / kGravity;
        out.volume += volume;
    }
    for (const auto& [id, item] : volumes) out.materials.push_back(item);

    std::map<long, SteelByDiameter> steel;  // chave: décimos de milímetro
    const auto add = [&](double diameter, double length) {
        auto& item = steel[std::lround(diameter * 1e4)];
        item.diameter = diameter;
        item.length += length;
        item.mass += length * barMass(diameter);
    };
    // O concreto usado no cálculo da armadura é o das barras?
    const auto checkConcrete = [&](int id, const BeamDetail& detail) {
        for (int element : detail.elements) {
            const auto& material = m.materials().find(m.elements().at(element).material);
            if (material == m.materials().end()) continue;
            const double strength = material->second.strengthCompression;
            if (strength > 0 && std::abs(strength - detail.params.fck) > 0.5e6) {
                out.otherConcrete.push_back(id);
                break;
            }
        }
    };
    for (const auto& [id, detail] : m.details()) {
        if (detail.column) {
            const auto found = columns.find(id);
            if (found == columns.end()) out.pending.push_back(id);
            else if (!found->second.ok()) out.failing.push_back(id);
            else {
                out.counted.push_back(id);
                for (const auto& l : found->second.lances) {
                    add(l.phi, l.bars() * l.barLength);
                    add(l.phiStirrup, l.stirrupMass / barMass(l.phiStirrup));
                }
                checkConcrete(id, detail);
            }
            continue;
        }
        const auto found = designs.find(id);
        if (found == designs.end()) {
            out.pending.push_back(id);
            continue;
        }
        const Design& design = found->second;
        if (!design.ok()) {
            out.failing.push_back(id);
            continue;
        }
        out.counted.push_back(id);
        for (const auto& bar : design.bars) add(bar.diameter, bar.length());
        if (design.stirrupMass > 0) add(design.phiStirrup, design.stirrupMass / barMass(design.phiStirrup));
        if (design.flange.count) add(design.flange.diameter, design.flange.count * design.flange.length);
        checkConcrete(id, detail);
    }
    for (const auto& [key, item] : steel) {
        out.steel.push_back(item);
        out.steelLength += item.length;
        out.steelMass += item.mass;
    }
    return out;
}
}
