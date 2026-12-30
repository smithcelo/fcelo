#include "core/concrete/Bill.h"

#include "core/actions/Walls.h"
#include "core/concrete/Formulas.h"
#include "core/materials/Material.h"
#include "core/sections/Shapes.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <set>
#include <tuple>

namespace viga::concrete {
namespace {
std::string tenth(double v) {
    std::string t = std::to_string(static_cast<int>(std::lround(v * 10)));
    const std::string last = t.substr(t.size() - 1);
    t.resize(t.size() - 1);
    return (t.empty() ? "0" : t) + (last == "0" ? "" : "," + last);
}

// Perímetro molhado por fôrma de uma barra, por metro: nos pilares, em volta; nas vigas, sem o topo.
double formOf(const model::Section& s, bool column) {
    const auto& d = s.dimensions;
    if (s.shape == "circle" && !d.empty()) return std::numbers::pi * d[0];
    const auto p = sections::compute(s.shape, d);
    if (!p) return 0;
    // Em contornos de cantos retos sem furo, a volta é a da caixa que os envolve.
    const double height = p->top + p->bottom;
    return column ? 2 * (p->width + height) : p->width + 2 * height;
}

double around(const std::vector<std::array<double, 2>>& outline) {
    double out = 0;
    for (std::size_t i = 0; i < outline.size(); ++i) {
        const auto &a = outline[i], &b = outline[(i + 1) % outline.size()];
        out += std::hypot(a[0] - b[0], a[1] - b[1]);
    }
    return out;
}

// Fundo inclinado, espelhos e laterais ficam por conta do fundo e dos espelhos, que mandam.
double formOf(const stairs::StairDesign& d) {
    double out = 0;
    for (const auto& q : d.plan.panels) {
        const bool alongX = q.direction < 0 || q.direction % 2 == 0;
        const double length = alongX ? q.x1 - q.x0 : q.y1 - q.y0, width = alongX ? q.y1 - q.y0 : q.x1 - q.x0;
        const double rise = q.direction < 0 ? 0 : q.z1 - q.z0;
        out += width * std::hypot(length, rise) + width * std::abs(rise);
    }
    return out;
}
}

const char* billPartName(BillPart p) {
    static constexpr const char* names[] = {"Lajes", "Vigas", "Pilares", "Fundações", "Escadas", "Muros, reservatórios e consolos", "Alvenaria", "Ligações metálicas"};
    return names[static_cast<int>(p)];
}
const char* billKindName(BillKind k) {
    static constexpr const char* names[] = {"Concreto", "Aço", "Alvenaria", "Fôrma", "Outros"};
    return names[static_cast<int>(k)];
}

Bill billOf(const model::StructuralModel& m, const Takeoff& t, const std::vector<CutGroup>& cuts, const Purchase& p,
            const std::vector<slabs::SlabDesign>& floors, const std::map<int, foundations::FootingDesign>& footings,
            const std::vector<stairs::StairDesign>& stairs, const std::vector<works::WorkDesign>& works) {
    Bill out;
    out.stock = p.stock;
    std::map<std::tuple<BillPart, BillKind, std::string, int, std::string>, BillItem> all;
    const auto item = [&](BillPart part, BillKind kind, const std::string& grade, const std::string& name, const char* unit,
                          double diameter = 0, int steel = 0) -> BillItem& {
        auto& at = all[{part, kind, grade, static_cast<int>(std::lround(diameter * 1e5)), name}];
        at.part = part, at.kind = kind, at.grade = grade, at.name = name, at.unit = unit, at.diameter = diameter, at.steel = steel;
        return at;
    };
    const auto solid = [&](BillPart part, int material, double volume) {
        const auto found = m.materials().find(material);
        if (found == m.materials().end() || !(volume > 0)) return;
        const auto& name = found->second.name;
        if (pricedByVolume(m, material)) item(part, BillKind::Concrete, name, name, "m³").quantity += volume;
        else item(part, BillKind::Other, name, name, "kg").quantity += volume * found->second.unitWeight / 9.81;
    };
    const auto form = [&](BillPart part, double area) {
        const char* name = kFormNames[part == BillPart::Beams ? 1 : part == BillPart::Columns ? 2 : part == BillPart::Foundations ? 3 : part == BillPart::Stairs ? 4 : part == BillPart::Works ? 5 : 0];
        if (area > 0) item(part, BillKind::Form, name, name, "m²").quantity += area;
    };
    const auto studs = [&](BillPart part, const slabs::StudLayout& s) {
        if (!s.layers) return;
        auto& at = item(part, BillKind::Steel, "Conectores de punção",
                        "Conector de punção φ" + tenth(s.diameter * 1000) + " × " + tenth(s.height * 100) + " cm", "un");
        at.quantity += s.count(), at.net += s.mass(), at.mass += s.mass();
    };

    for (const auto& [id, e] : m.elements()) {
        const auto section = m.sections().find(e.section);
        if (section == m.sections().end() || !m.materials().count(e.material)) continue;
        const bool column = m.vertical(id);
        const auto part = column ? BillPart::Columns : BillPart::Beams;
        const auto& own = m.materials().at(e.material);
        const double volume = section->second.area * m.length(id);
        // Aço estrutural: uma linha por perfil, com o preço do quilo do material.
        if (model::looksSteel(own) && !pricedByVolume(m, e.material)) item(part, BillKind::Other, own.name, section->second.name, "kg").quantity += volume * model::massDensity(own);
        else solid(part, e.material, volume);
        if (pricedByVolume(m, e.material)) form(part, formOf(section->second, column) * m.length(id));
    }
    for (const auto& [id, slab] : m.slabs()) {
        const auto shape = slabs::region(m, slab);
        if (!shape || !m.materials().count(slab.material)) continue;
        const auto parts = slabs::slabVolumes(slab, *shape);
        solid(BillPart::Slabs, slab.material, parts.concrete);
        // Na treliçada, as vigotas e o enchimento fazem as vezes da fôrma.
        if (slab.kind != model::SlabKind::Joist) form(BillPart::Slabs, shape->area());
        else {
            const auto& truss = slabs::trussFor(slab);
            auto& at = item(BillPart::Slabs, BillKind::Steel, "Treliças", "Treliça " + truss.name, "m");
            at.quantity += parts.trusses, at.net += parts.trusses * truss.mass, at.mass += parts.trusses * truss.mass;
        }
        if (slab.ribbed() && slab.ribs.filler > 0 && parts.filler > 0) {
            const auto name = slabs::fillerName(slab.ribs.filler);
            item(BillPart::Slabs, BillKind::Other, name, name, "m³").quantity += parts.filler;
        }
    }
    for (const auto& [id, f] : m.footings()) {
        const auto plan = foundations::layoutOf(m, f);
        if (!m.materials().count(f.material)) continue;
        solid(BillPart::Foundations, f.material, plan.volume);
        double area = around(plan.outline) * plan.edge;
        if (plan.beam) area += 2 * std::max(0.0, f.beamHeight - f.h) * (plan.to - plan.from);
        form(BillPart::Foundations, area);
    }
    for (const auto& d : stairs) {
        const auto found = m.stairs().find(d.id);
        if (found == m.stairs().end() || !(d.volume > 0)) continue;
        solid(BillPart::Stairs, found->second.material, d.volume);
        form(BillPart::Stairs, formOf(d));
    }
    for (const auto& s : t.connections) {
        auto& at = item(BillPart::Joints, BillKind::Other, s.name, s.name, s.unit == "un" ? "un" : "kg");
        at.quantity += s.quantity, at.net += s.mass, at.mass += s.mass;
    }
    for (const auto& d : works) {
        const auto found = m.works().find(d.id);
        if (found == m.works().end() || !(d.volume > 0)) continue;
        solid(BillPart::Works, found->second.material, d.volume);
        form(BillPart::Works, d.form);
    }
    for (const auto& d : floors)
        if (d.ok())
            for (const auto& c : d.columns) studs(BillPart::Slabs, c.result.studs);
    for (const auto& [id, d] : footings)
        if (d.ok() && d.raft)
            for (const auto& c : d.raft->columns) studs(BillPart::Foundations, c.result.studs);
    // Sem o tipo, a área sai da carga e do peso da parede escolhida, com 2 cm de revestimento por face.
    const auto& usual = actions::masonryTable()[static_cast<std::size_t>(std::clamp(p.wallType, 0, static_cast<int>(actions::masonryTable().size()) - 1))];
    const std::string guessed = masonryName(p.wallType) + " (área estimada pela carga)";
    for (const auto& [id, load] : m.loads()) {
        const bool typed = load.origin == model::LoadOrigin::User && load.type == model::LoadType::Distributed && load.action == model::Action::Permanent &&
                           load.direction == model::LoadDirection::Y && load.value <= 0 && load.valueEnd.value_or(load.value) <= 0 && !load.segments.empty() &&
                           std::all_of(load.segments.begin(), load.segments.end(), [&](const auto& s) { return m.level(s.element); });
        if (load.origin != model::LoadOrigin::Wall && !typed) continue;
        if (load.wall.name.empty()) {
            double length = 0;
            for (const auto& s : load.segments) length += std::abs(s.b - s.a);
            const double area = -(load.value + load.valueEnd.value_or(load.value)) / 2 * length / usual.weight[2];
            if (!(area > 0)) continue;
            if (typed) ++out.typedLoads, out.typedArea += area;
            else ++out.unknownWalls;
            if (!typed || p.typedWalls) item(BillPart::Walls, BillKind::Masonry, guessed, guessed, "m²").quantity += area;
            continue;
        }
        double length = 0;
        for (const auto& s : load.segments) length += std::abs(s.b - s.a);
        item(BillPart::Walls, BillKind::Masonry, load.wall.name, load.wall.name, "m²").quantity +=
            length * load.wall.height * (1 - load.wall.openings);
    }

    // Aço: cada elemento leva a parte dele das barras inteiras, na proporção da massa.
    std::map<SteelKey, std::pair<double, const CutGroup*>> whole;
    for (const auto& s : t.steel) whole[steelKey(s.diameter, s.grade)].first = s.mass;
    for (const auto& g : cuts) {
        whole[steelKey(g.diameter, g.grade)].second = &g;
        out.bought.push_back({g.diameter, g.grade, g.plan.bars});
    }
    std::map<std::tuple<int, int, int>, BarLength> lengths;
    for (const auto& piece : t.pieces) {
        static constexpr BillPart parts[] = {BillPart::Beams, BillPart::Columns, BillPart::Slabs, BillPart::Foundations, BillPart::Stairs, BillPart::Works, BillPart::Slabs};
        const auto& [mass, group] = whole.at(steelKey(piece.diameter, piece.grade));
        auto& at = item(parts[static_cast<int>(piece.owner)], BillKind::Steel, "CA-" + std::to_string(piece.grade / 10),
                        "φ" + tenth(piece.diameter * 1000) + " mm", "kg", piece.diameter, piece.grade);
        const double own = piece.mass(), share = mass > 0 ? own / mass : 0;
        at.net += own;
        at.length += piece.quantity * (piece.length + piece.splices * piece.lap);
        at.quantity += group ? group->boughtMass * share : own;
        at.bars += group ? group->plan.bars * share : 0;
        const int cm = static_cast<int>(std::ceil(piece.length * 100 - 1e-6));
        auto& row = lengths[{piece.grade, static_cast<int>(std::lround(piece.diameter * 1e5)), -cm}];
        row.diameter = piece.diameter, row.steel = piece.grade, row.length = cm;
        row.quantity += piece.quantity, row.mass += piece.quantity * piece.length * barMass(piece.diameter);
    }
    for (const auto& [key, row] : lengths) out.lengths.push_back(row);

    std::set<std::string> missing;
    for (auto& [key, at] : all) {
        if (at.diameter > 0) {
            at.mass = at.quantity;
        }
        const auto q = at.diameter > 0 ? quoteSteel(p, steelKey(at.diameter, at.steel)) : quoteFor(p, at.kind == BillKind::Other && at.unit == std::string("kg") ? at.grade : at.name, m);
        at.price = q.price, at.work = q.work, at.source = q.source, at.derived = q.derived, at.own = q.own, at.ownWork = q.ownWork;
        if (!at.price) at.work.reset();  // sem o preço do material, o item fica fora do total
        if (const auto cost = at.cost()) out.total += *cost;
        else missing.insert(at.kind == BillKind::Other ? at.grade : at.grade + "/" + at.name);
        out.items.push_back(at);
    }
    out.unpriced = static_cast<int>(missing.size());
    return out;
}
}
