#include "core/concrete/Takeoff.h"

#include "core/concrete/Formulas.h"

#include <cmath>

namespace viga::concrete {
namespace {
constexpr double kGravity = 9.81;  // peso específico (N/m³) para massa (kg/m³)
}

Takeoff takeoff(const model::StructuralModel& m, const std::map<int, Design>& designs,
                const std::map<int, ColumnDesign>& columns, const std::vector<slabs::SlabDesign>& floors,
                const std::map<int, foundations::FootingDesign>& footings, const std::vector<stairs::StairDesign>& stairs,
                double stock) {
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
    // O volume das lajes vai até o eixo das vigas: a sobreposição fica a favor.
    for (const auto& [id, slab] : m.slabs()) {
        const auto material = m.materials().find(slab.material);
        const auto rect = slabs::rectangle(m, slab.corners);
        if (material == m.materials().end() || !rect) continue;
        const double volume = rect->lx() * rect->ly() * slab.thickness;
        auto& item = volumes[slab.material];
        item.material = slab.material;
        item.name = material->second.name;
        ++item.slabs;
        item.volume += volume;
        item.mass += volume * material->second.unitWeight / kGravity;
        out.volume += volume;
        out.slabVolume += volume;
    }
    for (const auto& [id, f] : m.footings()) {
        const auto material = m.materials().find(f.material);
        if (material == m.materials().end()) continue;
        const double volume = f.a * f.b * f.h;
        auto& item = volumes[f.material];
        item.material = f.material;
        item.name = material->second.name;
        ++item.footings;
        item.volume += volume;
        item.mass += volume * material->second.unitWeight / kGravity;
        out.volume += volume;
        out.footingVolume += volume;
    }
    for (const auto& d : stairs) {
        const auto found = m.stairs().find(d.id);
        const auto material = found == m.stairs().end() ? m.materials().end() : m.materials().find(found->second.material);
        if (material == m.materials().end() || !(d.volume > 0)) continue;
        auto& item = volumes[material->first];
        item.material = material->first;
        item.name = material->second.name;
        ++item.stairs;
        item.volume += d.volume;
        item.mass += d.volume * material->second.unitWeight / kGravity;
        out.volume += d.volume;
        out.stairVolume += d.volume;
    }
    for (const auto& [id, item] : volumes) out.materials.push_back(item);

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
        checkConcrete(id, detail);
    }
    for (const auto& d : floors) {
        if (!d.ok()) {
            out.slabsFailing.push_back(d.id);
            continue;
        }
        out.slabSteelMass += d.steelMass;
    }
    for (const auto& [id, d] : footings) {
        if (!d.ok()) {
            out.footingsFailing.push_back(id);
            continue;
        }
        out.footingSteelMass += d.steelMass;
    }
    for (const auto& d : stairs) {
        if (!d.ok()) out.stairsFailing.push_back(d.id);
        else out.stairSteelMass += d.steelMass;
    }
    out.pieces = schedule(m, designs, columns, floors, footings, stairs, stock);
    std::map<std::pair<long, int>, SteelByDiameter> steel;  // décimos de milímetro e categoria
    for (const auto& piece : out.pieces) {
        auto& item = steel[{std::lround(piece.diameter * 1e4), piece.grade}];
        item.diameter = piece.diameter, item.grade = piece.grade;
        item.length += piece.quantity * (piece.length + piece.splices * piece.lap);
        item.mass += piece.mass();
        out.lapMass += piece.lapMass();
    }
    for (const auto& [key, item] : steel) {
        out.steel.push_back(item);
        out.steelLength += item.length;
        out.steelMass += item.mass;
    }
    return out;
}
}
