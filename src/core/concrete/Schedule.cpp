#include "core/concrete/Schedule.h"

#include "core/concrete/Formulas.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace viga::concrete {
namespace {
bool near(double a, double b, double tolerance = 1e-6) { return std::abs(a - b) < tolerance; }

// Peças iguais do mesmo elemento recebem o mesmo número.
class Numbering {
public:
    explicit Numbering(std::vector<Piece>& out) : out_(out), first_(out.size()) {}
    void add(Piece piece) {
        if (piece.quantity <= 0 || piece.length <= 0) return;
        for (std::size_t i = first_; i < out_.size() && !piece.number; ++i) {
            const Piece& o = out_[i];
            if (o.use == piece.use && near(o.diameter, piece.diameter) && near(o.length, piece.length) &&
                near(o.side0, piece.side0) && near(o.side1, piece.side1) && near(o.hook0, piece.hook0) &&
                near(o.hook1, piece.hook1) && near(o.offset, piece.offset) && o.label == piece.label)
                piece.number = o.number;
        }
        if (!piece.number) piece.number = last_ + 1;
        last_ = std::max(last_, piece.number);
        out_.push_back(std::move(piece));
    }

private:
    std::vector<Piece>& out_;
    std::size_t first_;
    int last_ = 0;
};

BarUse useOf(Face face) {
    switch (face) {
    case Face::Bottom: return BarUse::Bottom;
    case Face::Top: return BarUse::Top;
    case Face::Skin: return BarUse::Skin;
    default: return BarUse::Flange;
    }
}

void beam(const Params& p, const Design& d, Piece base, std::vector<Piece>& out) {
    Numbering list(out);
    for (const auto& position : d.positions) {
        Piece piece = base;
        piece.number = position.number;
        piece.use = useOf(position.face);
        piece.diameter = position.diameter;
        piece.grade = steelGrade(position.diameter, p.fyk);
        piece.quantity = position.quantity;
        piece.length = position.length;
        piece.straight = position.x1 - position.x0;
        piece.hook0 = position.leg0, piece.hook1 = position.leg1;
        piece.lap = lapLength(p, piece.diameter, position.face == Face::Bottom);
        list.add(std::move(piece));
    }
    for (const auto& a : d.anchors) {
        if (!a.hairpins) continue;
        Piece piece = base;
        piece.use = BarUse::Hairpin;
        piece.diameter = a.hairpinDiameter, piece.grade = steelGrade(piece.diameter, p.fyk);
        piece.quantity = a.hairpins, piece.length = a.hairpinLength;
        piece.straight = a.hairpinLength - 2 * a.hairpinLeg;
        piece.hook0 = piece.hook1 = a.hairpinLeg;
        list.add(std::move(piece));
    }
    if (d.flange.count) {
        Piece piece = base;
        piece.use = BarUse::FlangeTie;
        piece.diameter = d.flange.diameter, piece.grade = steelGrade(piece.diameter, p.fywk);
        piece.quantity = d.flange.count, piece.length = d.flange.length;
        piece.straight = d.flangeWidth - 2 * p.cover;
        piece.hook0 = piece.hook1 = (piece.length - piece.straight) / 2;
        piece.spacing = d.flange.spacing;
        piece.lap = lapLength(p, piece.diameter, false);
        list.add(std::move(piece));
    }
    if (d.stirrupLength > 0) {
        Piece piece = base;
        piece.use = BarUse::Stirrup;
        piece.diameter = d.phiStirrup, piece.grade = steelGrade(piece.diameter, p.fywk);
        int count = d.stirrupCount;
        for (const auto& hanging : d.hangings) count += hanging.count;
        piece.quantity = count * std::max(1, d.legs / 2);
        piece.length = d.stirrupLength;
        piece.side0 = d.width - 2 * p.cover, piece.side1 = d.height - 2 * p.cover;
        piece.hook0 = piece.hook1 = (piece.length - 2 * (piece.side0 + piece.side1)) / 2;
        list.add(std::move(piece));
    }
}

void column(const Params& p, const ColumnDesign& d, Piece base, std::vector<Piece>& out) {
    Numbering list(out);
    for (std::size_t n = 0; n < d.lances.size(); ++n) {
        const Lance& l = d.lances[n];
        base.part = static_cast<int>(n);
        Piece main = base;
        main.use = BarUse::Main;
        main.diameter = l.phi, main.grade = steelGrade(l.phi, p.fyk);
        main.lap = lapLength(p, l.phi, true);
        for (const auto& group : l.groups) {
            main.quantity = group.count, main.length = group.length();
            main.straight = group.straight, main.hook1 = group.hook, main.offset = group.offset;
            list.add(main);
        }
        if (const Transition* t = d.transitionAbove(n); t && t->starters) {
            Piece starter = base;
            starter.use = BarUse::Starter;
            starter.diameter = t->starterDiameter, starter.grade = steelGrade(starter.diameter, p.fyk);
            starter.quantity = t->starters, starter.length = starter.straight = t->starterLength();
            starter.lap = main.lap;
            list.add(starter);
        }
        Piece stirrup = base;
        stirrup.use = BarUse::Stirrup;
        stirrup.diameter = l.phiStirrup, stirrup.grade = steelGrade(l.phiStirrup, p.fywk);
        stirrup.quantity = l.stirrups;
        for (const auto& loop : l.loops) {
            // Circular: side0 é o diâmetro e side1 = 0.
            const double around = loop.b > 0 ? 2 * (loop.a + loop.b) : std::numbers::pi * loop.a;
            stirrup.side0 = loop.a, stirrup.side1 = loop.b, stirrup.length = loop.length;
            stirrup.hook0 = stirrup.hook1 = (loop.length - around) / 2;
            list.add(stirrup);
        }
        for (std::size_t k = 0; k < 2; ++k) {
            Piece tie = stirrup;
            tie.use = BarUse::Tie;
            tie.quantity = l.stirrups * l.tieCount[k], tie.length = l.tieLength[k];
            tie.side0 = tie.side1 = 0;
            tie.straight = tie.length - 2 * stirrup.hook0;
            list.add(tie);
        }
    }
}

// Lado da laje b encostado no lado "edge" da laje a: comprimento comum.
double shared(const slabs::Rect& a, const slabs::Rect& b, int edge) {
    const double at = edge == 0 ? a.y0 : edge == 1 ? a.x1 : edge == 2 ? a.y1 : a.x0;
    const double other = edge == 0 ? b.y1 : edge == 1 ? b.x0 : edge == 2 ? b.y0 : b.x1;
    if (std::abs(a.z - b.z) > 1e-4 || std::abs(at - other) > 1e-4) return 0;
    return edge % 2 == 0 ? std::min(a.x1, b.x1) - std::max(a.x0, b.x0) : std::min(a.y1, b.y1) - std::max(a.y0, b.y0);
}

// Sobre a viga entre duas lajes a barra é uma só: o projeto de cada laje traz a sua metade.
// Aqui as metades se juntam, no trecho em que as duas se encostam; o que sobra de uma
// laje mais comprida fica com meia barra.
struct Half {
    std::size_t slab = 0;
    const slabs::SlabSteel* steel = nullptr;
    int left = 0;
};

void floors(const model::StructuralModel& m, const std::vector<slabs::SlabDesign>& all, std::vector<Piece>& out) {
    std::vector<Half> halves;
    for (std::size_t i = 0; i < all.size(); ++i)
        if (all[i].ok())
            for (const auto& s : all[i].steel)
                if (s.face == slabs::SlabFace::Top && !s.placed && s.bars > 0) halves.push_back({i, &s, s.bars});
    for (std::size_t i = 0; i < all.size(); ++i) {
        const auto& d = all[i];
        if (!d.ok()) continue;
        const auto& slab = m.slabs().at(d.id);
        Params p;
        p.fck = d.fck;
        Piece base;
        base.owner = Owner::Slab, base.id = d.id, base.place = "L" + std::to_string(d.id);
        const double hook = slabs::topHook(slab);
        Numbering list(out);
        const auto put = [&](const slabs::SlabSteel& s, BarUse use, int quantity, double straight, double h0, double h1) {
            Piece piece = base;
            piece.use = use;
            piece.diameter = s.diameter, piece.grade = steelGrade(s.diameter, p.fyk);
            piece.quantity = quantity;
            piece.straight = straight, piece.hook0 = h0, piece.hook1 = h1;
            piece.length = straight + h0 + h1;
            piece.edge = s.edge, piece.spacing = s.spacing, piece.perRib = s.perRib, piece.layers = s.layers;
            piece.lap = lapLength(p, s.diameter, true);
            if (s.placed) piece.placed = true, piece.alongX = s.alongX, piece.x0 = s.band.x0, piece.x1 = s.band.x1, piece.y0 = s.band.y0, piece.y1 = s.band.y1;
            return piece;
        };
        for (const auto& s : d.steel) {
            if (s.bars <= 0) continue;
            switch (s.face) {
            case slabs::SlabFace::BottomX: list.add(put(s, BarUse::SlabBottomX, s.bars, s.length, 0, 0)); break;
            case slabs::SlabFace::BottomY: list.add(put(s, BarUse::SlabBottomY, s.bars, s.length, 0, 0)); break;
            case slabs::SlabFace::Distribution: list.add(put(s, BarUse::SlabDistribution, s.bars, s.length, 0, 0)); break;
            case slabs::SlabFace::Topping: list.add(put(s, BarUse::SlabTopping, s.bars, s.length, 0, 0)); break;
            case slabs::SlabFace::Column:
            case slabs::SlabFace::Integrity: {
                const double straight = s.alongX ? s.band.lx() : s.band.ly(), bends = std::max(0.0, s.length - straight);
                const bool both = s.face == slabs::SlabFace::Column || bends > 1.5 * hook;
                list.add(put(s, s.face == slabs::SlabFace::Column ? BarUse::SlabColumn : BarUse::SlabIntegrity, s.bars, straight, both ? bends / 2 : bends, both ? bends / 2 : 0));
                break;
            }
            case slabs::SlabFace::Tension: list.add(put(s, BarUse::SlabTension, s.bars, s.length, 0, 0)); break;
            case slabs::SlabFace::Bracing: list.add(put(s, BarUse::SlabBracing, s.bars, s.length, 0, 0)); break;
            case slabs::SlabFace::Opening: list.add(put(s, BarUse::SlabOpening, s.bars, s.length, 0, 0)); break;
            case slabs::SlabFace::Corner: list.add(put(s, BarUse::SlabCorner, s.bars, s.length - hook, hook, 0)); break;
            case slabs::SlabFace::Top: {
                if (s.placed) {
                    list.add(put(s, BarUse::SlabTop, s.bars, s.length - 2 * hook, hook, hook));
                    break;
                }
                const auto own = std::find_if(halves.begin(), halves.end(), [&](const Half& h) { return h.steel == &s; });
                const double across = s.edge % 2 == 0 ? d.rect.lx() : d.rect.ly();
                for (auto& half : halves) {
                    if (half.slab <= i || half.steel->edge != (s.edge + 2) % 4) continue;
                    const auto& o = all[half.slab];
                    const double common = shared(d.rect, o.rect, s.edge);
                    if (!(common > 1e-4) || !near(half.steel->diameter, s.diameter)) continue;
                    const int count = std::min({own->left, half.left,
                                                common > across - 1e-4 ? own->left
                                                                       : static_cast<int>(std::ceil(s.bars * common / across - 1e-6))});
                    if (count <= 0) continue;
                    own->left -= count, half.left -= count;
                    const double other = slabs::topHook(m.slabs().at(o.id));
                    Piece piece = put(s, BarUse::SlabTop, count, s.length - hook + half.steel->length - other, hook, other);
                    piece.other = o.id;
                    list.add(std::move(piece));
                }
                if (own->left > 0) list.add(put(s, BarUse::SlabTop, own->left, s.length - hook, hook, 0));
                own->left = 0;
                break;
            }
            }
        }
    }
}

// Os arranques e os estribos deles dentro da fundação, depois da armadura dela.
void starters(const foundations::FootingDesign& d, const std::string& place, Numbering& list) {
    const Params p;
    for (const auto& s : d.starters) {
        Piece bar;
        bar.owner = Owner::Footing, bar.id = d.id, bar.place = place;
        bar.use = BarUse::Starter;
        bar.diameter = s.diameter, bar.grade = steelGrade(s.diameter, p.fyk);
        bar.quantity = s.bars, bar.length = s.length();
        bar.straight = s.down + s.up, bar.hook0 = s.leg;
        list.add(bar);
        bar.use = BarUse::Stirrup;
        bar.diameter = s.phiStirrup, bar.grade = steelGrade(s.phiStirrup, p.fywk);
        bar.quantity = s.stirrups, bar.straight = 0;
        for (const auto& loop : s.loops) {
            const double around = loop.b > 0 ? 2 * (loop.a + loop.b) : std::numbers::pi * loop.a;
            bar.side0 = loop.a, bar.side1 = loop.b, bar.length = loop.length;
            bar.hook0 = bar.hook1 = (loop.length - around) / 2;
            list.add(bar);
        }
    }
}

void footing(const model::StructuralModel& m, const model::Footing& f, const foundations::FootingDesign& d, std::vector<Piece>& out) {
    Params p;
    p.fck = d.fck;
    Numbering list(out);
    if (f.kind == model::FootingKind::PileCap) {
        for (const auto& bar : d.bars) {
            Piece piece;
            piece.owner = Owner::Footing, piece.id = d.id, piece.place = "B" + std::to_string(d.id);
            switch (bar.use) {
            case foundations::CapUse::Tie: piece.use = BarUse::CapTie; break;
            case foundations::CapUse::Top: piece.use = BarUse::CapTop; break;
            case foundations::CapUse::Mesh: piece.use = BarUse::CapMesh; break;
            case foundations::CapUse::Skin: piece.use = BarUse::CapSkin; break;
            case foundations::CapUse::Stirrup: piece.use = BarUse::CapStirrup; break;
            }
            piece.diameter = bar.diameter, piece.grade = steelGrade(bar.diameter, p.fyk);
            piece.quantity = bar.quantity, piece.length = bar.length;
            piece.straight = bar.straight, piece.hook0 = piece.hook1 = bar.hook;
            piece.side0 = bar.side0, piece.side1 = bar.side1, piece.spacing = bar.spacing;
            list.add(std::move(piece));
        }
        starters(d, "B" + std::to_string(d.id), list);
        return;
    }
    const std::string place = foundations::nameOf(f);
    if (d.raft) {
        // Malhas de baixo e de cima e, depois de cada uma, os reforços dela.
        const auto plan = foundations::layoutOf(m, f);
        const bool upper = f.h > 0.30 + 1e-9;
        for (std::size_t face = 0; face < 2; ++face)
            for (std::size_t way = 0; way < 2; ++way) {
                const auto& mesh = d.raft->mesh[face][way];
                Piece piece;
                piece.owner = Owner::Footing, piece.id = d.id, piece.place = place;
                piece.use = face ? BarUse::RaftTop : BarUse::RaftBottom;
                piece.diameter = mesh.diameter, piece.grade = steelGrade(mesh.diameter, p.fyk);
                piece.quantity = mesh.bars, piece.length = mesh.length();
                piece.straight = mesh.straight, piece.hook0 = piece.hook1 = mesh.hook;
                piece.spacing = mesh.spacing, piece.lap = mesh.lap;
                piece.placed = true, piece.alongX = way == 0;
                piece.x0 = plan.cx - f.a / 2, piece.x1 = plan.cx + f.a / 2, piece.y0 = plan.cy - f.b / 2, piece.y1 = plan.cy + f.b / 2;
                list.add(piece);
                for (const auto& patch : d.raft->patches) {
                    if (patch.face != static_cast<int>(face) || patch.way != static_cast<int>(way)) continue;
                    piece.number = 0;
                    piece.use = face ? BarUse::RaftTopExtra : BarUse::RaftBottomExtra;
                    piece.diameter = patch.diameter, piece.grade = steelGrade(patch.diameter, p.fyk);
                    piece.quantity = patch.bars, piece.length = patch.length();
                    piece.straight = patch.straight, piece.hook0 = patch.hooks[0], piece.hook1 = patch.hooks[1];
                    piece.spacing = patch.spacing, piece.lap = lapLength(p, patch.diameter, !(face && upper));
                    piece.x0 = patch.x0, piece.x1 = patch.x1, piece.y0 = patch.y0, piece.y1 = patch.y1;
                    list.add(piece);
                }
            }
        starters(d, place, list);
        return;
    }
    for (std::size_t k = 0; k < 2; ++k) {
        const auto& s = d.steel[k];
        Piece piece;
        piece.owner = Owner::Footing, piece.id = d.id, piece.place = place;
        piece.use = k ? BarUse::FootingY : BarUse::FootingX;
        piece.diameter = s.diameter, piece.grade = steelGrade(s.diameter, p.fyk);
        piece.quantity = s.bars, piece.length = s.length;
        piece.straight = (k ? f.b : f.a) - 2 * f.cover;
        piece.hook0 = piece.hook1 = (piece.length - piece.straight) / 2;
        piece.spacing = s.spacing;
        piece.lap = lapLength(p, s.diameter, true);
        list.add(std::move(piece));
    }
    starters(d, place, list);
    if (d.beam) {
        Piece base;
        base.owner = Owner::Footing, base.id = d.id, base.place = place + " viga";
        base.part = 1;  // a viga; as barras dela têm numeração própria
        beam(d.beamParams, *d.beam, base, out);
    }
}

void stair(const stairs::StairDesign& d, std::vector<Piece>& out) {
    Params p;
    p.fck = d.fck;
    Numbering list(out);
    for (const auto& bar : d.bars) {
        Piece piece;
        piece.owner = Owner::Stair, piece.id = d.id, piece.place = "ESC" + std::to_string(d.id);
        piece.part = bar.strip;
        switch (bar.use) {
        case stairs::StairBarUse::Main: piece.use = BarUse::StairMain; break;
        case stairs::StairBarUse::Crossing: piece.use = BarUse::StairCrossing; break;
        case stairs::StairBarUse::Top: piece.use = BarUse::StairTop; break;
        case stairs::StairBarUse::Distribution: piece.use = BarUse::StairDistribution; break;
        }
        piece.diameter = bar.diameter, piece.grade = steelGrade(bar.diameter, p.fyk);
        piece.quantity = bar.count, piece.length = piece.straight = bar.length;
        piece.spacing = bar.spacing;
        piece.lap = lapLength(p, bar.diameter, true);
        list.add(std::move(piece));
    }
}
}

double Piece::lapMass() const { return quantity * splices * lap * barMass(diameter); }

double Piece::mass() const { return quantity * length * barMass(diameter) + lapMass(); }

int splicesOf(double length, double lap, double stock) {
    if (length <= stock + 1e-9 || !(stock > 0)) return 0;
    const double step = stock - std::min(lap, stock / 2);
    return static_cast<int>(std::ceil((length - stock) / step - 1e-9));
}

int steelGrade(double diameter, double yield) {
    const int own = static_cast<int>(std::lround(yield / 1e7)) * 10;
    return diameter < 0.0051 ? std::max(600, own) : own;
}

double lapLength(Params p, double diameter, bool good) {
    p.fyk = std::max(p.fyk, 1e6 * steelGrade(diameter, p.fyk));
    const double lap = 2 * anchorageLength(p, diameter, good);
    return std::ceil(std::max({lap, 15 * diameter, 0.20}) * 20 - 1e-6) / 20;
}

std::vector<Piece> footingPieces(const model::StructuralModel& m, const foundations::FootingDesign& design) {
    std::vector<Piece> out;
    if (design.ok() && m.footings().count(design.id)) footing(m, m.footings().at(design.id), design, out);
    for (auto& piece : out) piece.splices = splicesOf(piece.length, piece.lap, kStockLength);
    return out;
}

std::vector<Piece> stairPieces(const stairs::StairDesign& design) {
    std::vector<Piece> out;
    stair(design, out);
    return out;
}

std::vector<Piece> workPieces(const works::WorkDesign& d) {
    std::vector<Piece> out;
    Params p;
    p.fck = d.fck;
    Numbering list(out);
    for (std::size_t i = 0; i < d.bars.size(); ++i) {
        const auto& bar = d.bars[i];
        Piece piece;
        piece.owner = Owner::Work, piece.id = d.id, piece.place = d.name, piece.label = bar.label;
        piece.part = static_cast<int>(i), piece.use = BarUse::Work;
        piece.diameter = bar.diameter, piece.grade = steelGrade(bar.diameter, p.fyk);
        piece.quantity = bar.count, piece.length = piece.straight = bar.length;
        piece.spacing = bar.spacing;
        piece.lap = lapLength(p, bar.diameter, false);
        list.add(std::move(piece));
    }
    return out;
}

std::vector<Piece> schedule(const model::StructuralModel& m, const std::map<int, Design>& designs,
                            const std::map<int, ColumnDesign>& columns, const std::vector<slabs::SlabDesign>& all,
                            const std::map<int, foundations::FootingDesign>& footings,
                            const std::vector<stairs::StairDesign>& stairs, double stock,
                            const std::vector<works::WorkDesign>& works, const std::vector<metal::MemberDesign>& steel) {
    std::vector<Piece> out;
    for (const auto& [id, detail] : m.details()) {
        Piece base;
        base.owner = detail.column ? Owner::Column : Owner::Beam;
        base.id = id, base.place = m.elementNames(detail.elements);
        if (detail.column) {
            if (const auto found = columns.find(id); found != columns.end() && found->second.ok())
                column(detail.params, found->second, base, out);
        } else if (const auto found = designs.find(id); found != designs.end() && found->second.ok()) {
            beam(detail.params, found->second, base, out);
        }
    }
    floors(m, all, out);
    for (const auto& [id, d] : footings)
        if (d.ok() && m.footings().count(id)) footing(m, m.footings().at(id), d, out);
    for (const auto& d : stairs)
        if (d.ok()) stair(d, out);
    for (const auto& d : works)
        if (d.ok())
            for (auto& piece : workPieces(d)) out.push_back(std::move(piece));
    for (auto& piece : out) piece.splices = splicesOf(piece.length, piece.lap, stock);
    for (const auto& d : steel) {
        if (!d.ok() || !d.composite || !(d.composite->bars > 0)) continue;
        const auto& c = *d.composite;
        Piece piece;
        piece.owner = Owner::Mixed, piece.id = d.elements.front(), piece.place = d.name, piece.use = BarUse::Sewing;
        piece.diameter = c.bar, piece.number = 1, piece.quantity = c.bars, piece.length = piece.straight = c.barLength, piece.spacing = c.barSpacing;
        out.push_back(std::move(piece));
    }
    return out;
}
}
