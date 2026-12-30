#include "core/concrete/Takeoff.h"

#include "core/concrete/Formulas.h"

#include <algorithm>
#include <cmath>

namespace viga::concrete {
namespace {
constexpr double kGravity = 9.81;  // peso específico (N/m³) para massa (kg/m³)
}

Takeoff takeoff(const model::StructuralModel& m, const std::map<int, Design>& designs,
                const std::map<int, ColumnDesign>& columns, const std::vector<slabs::SlabDesign>& floors,
                const std::map<int, foundations::FootingDesign>& footings, const std::vector<stairs::StairDesign>& stairs,
                double stock, const std::vector<works::WorkDesign>& works, const std::vector<joints::JointDesign>& connected,
                const std::vector<metal::MemberDesign>& steel) {
    Takeoff out;
    for (const auto& d : connected) {
        if (!d.ok()) {
            out.jointsFailing.push_back(d.name);
            continue;
        }
        for (const auto& p : d.parts) {
            using Kind = joints::Part::Kind;
            const bool bolt = p.kind == Kind::Bolt;
            const std::string name = bolt ? p.name : (p.kind == Kind::Anchor ? "Chumbadores, " : p.kind == Kind::Weld ? "Solda, " : "Chapas e cantoneiras de ligação, ") + p.material;
            auto at = std::find_if(out.connections.begin(), out.connections.end(), [&](const Supply& s) { return s.name == name; });
            if (at == out.connections.end()) at = out.connections.insert(out.connections.end(), {name, bolt ? "un" : "kg", 0, 0});
            at->quantity += bolt ? p.quantity : p.mass, at->mass += p.mass;
        }
    }
    for (const auto& d : steel) {
        if (!d.composite || !d.ok()) continue;
        const auto& c = *d.composite;
        const auto mm = [](double v) { return std::to_string(static_cast<int>(std::lround(v * 1000))); };
        const std::string name = "Conector pino com cabeça ø" + mm(c.stud) + " × " + mm(c.height) + " mm";
        auto at = std::find_if(out.connections.begin(), out.connections.end(), [&](const Supply& s) { return s.name == name; });
        if (at == out.connections.end()) at = out.connections.insert(out.connections.end(), {name, "un", 0, 0});
        at->quantity += c.studs, at->mass += c.studs * 7850 * std::acos(-1.0) / 4 * c.stud * c.stud * (c.height + 1.5 * 0.010);
    }
    std::stable_sort(out.connections.begin(), out.connections.end(), [](const Supply& a, const Supply& b) { return a.name < b.name; });
    std::map<int, MaterialVolume> volumes;
    for (const auto& [id, e] : m.elements()) {
        const bool metallic = m.materials().count(e.material) && model::looksSteel(m.materials().at(e.material));
        if (!m.detailOf(id) && !metallic) std::abs(m.direction(id).y) > 1e-6 ? ++out.columns : ++out.undetailedBeams;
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
        item.mass += volume * model::massDensity(material->second);
        out.volume += volume;
        if (model::looksSteel(material->second)) {
            auto at = std::find_if(out.profiles.begin(), out.profiles.end(), [&](const ProfileUse& p) { return p.name == section->second.name && p.material == item.name; });
            if (at == out.profiles.end()) at = out.profiles.insert(out.profiles.end(), {section->second.name, item.name});
            ++at->bars, at->length += m.length(id), at->mass += volume * 7850;
        }
    }
    std::stable_sort(out.profiles.begin(), out.profiles.end(), [](const auto& a, const auto& b) { return a.mass > b.mass; });
    // O volume das lajes vai até o eixo das vigas: a sobreposição fica a favor.
    for (const auto& [id, slab] : m.slabs()) {
        const auto material = m.materials().find(slab.material);
        const auto shape = slabs::region(m, slab);
        if (material == m.materials().end() || !shape) continue;
        const slabs::SlabVolumes parts = slabs::slabVolumes(slab, *shape);
        const double volume = parts.concrete;
        const auto supply = [&](const std::string& name, const char* unit, double quantity, double mass) {
            if (!(quantity > 0)) return;
            auto found = std::find_if(out.supplies.begin(), out.supplies.end(), [&](const Supply& s) { return s.name == name; });
            if (found == out.supplies.end()) found = out.supplies.insert(out.supplies.end(), {name, unit, 0, 0});
            found->quantity += quantity, found->mass += mass;
        };
        if (slab.kind == model::SlabKind::Joist) {
            const auto& truss = slabs::trussFor(slab);
            supply("Treliça " + truss.name, "m", parts.trusses, parts.trusses * truss.mass);
        }
        if (slab.ribbed() && slab.ribs.filler > 0)
            supply(slabs::fillerName(slab.ribs.filler), "m³", parts.filler, parts.filler * slab.ribs.filler / kGravity);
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
        const double volume = foundations::layoutOf(m, f).volume;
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
    for (const auto& d : works) {
        const auto found = m.works().find(d.id);
        const auto material = found == m.works().end() ? m.materials().end() : m.materials().find(found->second.material);
        if (material == m.materials().end() || !(d.volume > 0)) continue;
        auto& item = volumes[material->first];
        item.material = material->first;
        item.name = material->second.name;
        ++item.works;
        item.volume += d.volume;
        item.mass += d.volume * material->second.unitWeight / kGravity;
        out.volume += d.volume;
        out.workVolume += d.volume;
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
    // Conectores de punção: comprados prontos, ficam fora da lista de corte.
    const auto studded = [&](const slabs::StudLayout& studs) {
        if (!studs.layers) return;
        const auto text = [](double v) {
            std::string t = std::to_string(static_cast<int>(std::lround(v * 10)));
            const std::string tenth = t.substr(t.size() - 1);
            t.resize(t.size() - 1);
            return (t.empty() ? "0" : t) + (tenth == "0" ? "" : "," + tenth);
        };
        const std::string name = "Conector de punção φ" + text(studs.diameter * 1000) + " × " + text(studs.height * 100) + " cm";
        auto found = std::find_if(out.supplies.begin(), out.supplies.end(), [&](const Supply& s) { return s.name == name; });
        if (found == out.supplies.end()) found = out.supplies.insert(out.supplies.end(), {name, "un", 0, 0});
        found->quantity += studs.count(), found->mass += studs.mass();
    };
    for (const auto& d : floors) {
        if (!d.ok()) {
            out.slabsFailing.push_back(d.id);
            continue;
        }
        out.slabSteelMass += d.steelMass;
        for (const auto& c : d.columns) studded(c.result.studs);
    }
    for (const auto& [id, d] : footings) {
        if (!d.ok()) {
            out.footingsFailing.push_back(id);
            continue;
        }
        out.footingSteelMass += d.steelMass + d.starterMass;
        if (d.raft)
            for (const auto& c : d.raft->columns) studded(c.result.studs);
    }
    for (const auto& d : stairs) {
        if (!d.ok()) out.stairsFailing.push_back(d.id);
        else out.stairSteelMass += d.steelMass;
    }
    for (const auto& d : works) {
        if (!d.ok()) out.worksFailing.push_back(d.name);
        else out.workSteelMass += d.steelMass;
    }
    out.pieces = schedule(m, designs, columns, floors, footings, stairs, stock, works, steel);
    std::map<std::pair<long, int>, SteelByDiameter> gauges;  // décimos de milímetro e categoria
    for (const auto& piece : out.pieces) {
        auto& item = gauges[{std::lround(piece.diameter * 1e4), piece.grade}];
        item.diameter = piece.diameter, item.grade = piece.grade;
        item.length += piece.quantity * (piece.length + piece.splices * piece.lap);
        item.mass += piece.mass();
        out.lapMass += piece.lapMass();
    }
    for (const auto& [key, item] : gauges) {
        out.steel.push_back(item);
        out.steelLength += item.length;
        out.steelMass += item.mass;
    }
    return out;
}
}
