#include "core/slabs/Ribs.h"

#include "core/concrete/Formulas.h"
#include "core/slabs/SlabDesign.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace viga::slabs {
namespace {
constexpr double kCreep = 1.32, kEs = 210e9;

std::string fixed(double value, int places) {
    char text[64];
    std::snprintf(text, sizeof text, "%.*f", places, value);
    std::string out = text;
    std::replace(out.begin(), out.end(), '.', ',');
    return out;
}
std::string cm(double v) { return fixed(v * 100, std::abs(v * 100 - std::round(v * 100)) < 0.05 ? 0 : 1); }
double up5(double v) { return std::ceil(v * 20 - 1e-6) / 20; }  // para cima, de 5 em 5 cm

int count(double across, double spacing) { return std::max(1, static_cast<int>(std::ceil(across / spacing - 1e-6))); }
}

std::string fillerName(double weight) {
    if (std::abs(weight - 150) < 1) return "Enchimento de EPS";
    if (std::abs(weight - 5000) < 1) return "Enchimento de lajota cerâmica";
    return "Enchimento de " + fixed(weight / 1000, 2) + " kN/m³";
}

double Truss::area() const { return 2 * concrete::barArea(lower); }

const std::vector<Truss>& trusses() {
    // Altura, fio superior, diagonais, fios inferiores (mm) e massa (kg/m).
    static const std::vector<Truss> all = [] {
        std::vector<Truss> out;
        for (const auto& [name, h, a, b, c, mass] :
             {std::tuple{"TR 8644", 80, 6.0, 4.2, 4.2, 0.735}, {"TR 8645", 80, 6.0, 4.2, 5.0, 0.825}, {"TR 12645", 120, 6.0, 4.2, 5.0, 0.886},
              {"TR 12646", 120, 6.0, 4.2, 6.0, 1.016}, {"TR 16745", 160, 7.0, 4.2, 5.0, 1.032}, {"TR 16746", 160, 7.0, 4.2, 6.0, 1.168},
              {"TR 20745", 200, 7.0, 4.2, 5.0, 1.111}, {"TR 20756", 200, 7.0, 5.0, 6.0, 1.446}, {"TR 25856", 250, 8.0, 5.0, 6.0, 1.686},
              {"TR 25858", 250, 8.0, 5.0, 8.0, 2.024}, {"TR 30856", 300, 8.0, 5.0, 6.0, 1.823}, {"TR 30858", 300, 8.0, 5.0, 8.0, 2.168}})
            out.push_back({name, h * 1e-3, a * 1e-3, b * 1e-3, c * 1e-3, mass});
        return out;
    }();
    return all;
}

const Truss& trussFor(const model::Slab& slab) {
    const auto& all = trusses();
    for (const auto& t : all)
        if (t.name == slab.ribs.truss) return t;
    const Truss* best = &all.front();
    for (const auto& t : all)
        if (t.height > best->height + 1e-9 && t.height <= slab.thickness - slab.ribs.topping + 1e-6) best = &t;
    return *best;
}

RibSection ribSection(const model::Slab& slab) {
    RibSection r{slab.thickness, slab.ribs.topping, slab.ribs.width, slab.ribs.spacing};
    const double web = r.h - r.hf, wings = r.s * r.hf, stem = r.bw * web;
    r.area = wings + stem;
    r.down = (wings * (r.h - r.hf / 2) + stem * web / 2) / r.area;
    r.inertia = r.s * std::pow(r.hf, 3) / 12 + wings * std::pow(r.h - r.hf / 2 - r.down, 2) + r.bw * std::pow(web, 3) / 12 +
                stem * std::pow(r.down - web / 2, 2);
    return r;
}

RibWays ribWays(const model::Slab& slab, const Rect& box) {
    if (!slab.ribbed() && slab.way == 0) return {};
    switch (slab.ribbed() ? slab.ribs.way : slab.way - 1) {
    case 1: return {true, false};
    case 2: return {false, true};
    case 3: return {};
    default: return {box.lx() <= box.ly() + 1e-9, box.lx() > box.ly() + 1e-9};
    }
}

SlabVolumes slabVolumes(const model::Slab& slab, const Region& region) {
    SlabVolumes out;
    const double area = region.area(), h = slab.thickness;
    if (!slab.ribbed()) {
        out.concrete = area * h;
        return out;
    }
    const auto& r = slab.ribs;
    const RibWays ways = ribWays(slab, region.box());
    const double open = 1 - r.width / r.spacing;
    double full = 0;  // área maciça em toda a altura
    if (ways.one()) {
        for (const Rect& band : region.parts(ways.x)) {
            const double length = ways.x ? band.lx() : band.ly(), across = ways.x ? band.ly() : band.lx();
            const int bracing = length < 4 - 1e-6 ? 0 : static_cast<int>(std::floor(length / 2 + 1e-6)) - 1;
            out.bracing = std::max(out.bracing, bracing);
            full += across * std::min(length, 2 * r.solid + bracing * kBracingWidth);
            const int ribs = count(across, r.spacing);
            out.ribs += ribs;
            if (slab.kind == model::SlabKind::Joist) out.trusses += ribs * length;
        }
    } else {
        double around = 0;
        for (std::size_t i = 0; i < region.outline.size(); ++i) {
            const auto &a = region.outline[i], &b = region.outline[(i + 1) % region.outline.size()];
            around += std::abs(a[0] - b[0]) + std::abs(a[1] - b[1]);
        }
        full = std::max(0.0, around * r.solid - 4 * r.solid * r.solid);
        for (const bool alongX : {true, false})
            for (const Rect& band : region.parts(alongX)) out.ribs += count(alongX ? band.ly() : band.lx(), r.spacing);
    }
    out.filler = std::max(0.0, area - full) * open * (ways.one() ? 1 : open) * (h - r.topping);
    out.concrete = area * h - out.filler;
    return out;
}

PlateStiffness slabStiffness(const model::Material& material, const model::Slab& slab, const Region& region) {
    const double nu = material.poisson > 0 ? material.poisson : 0.2, h = slab.thickness;
    const RibWays ways = ribWays(slab, region.box());
    if (!slab.ribbed() && ways.one()) {
        // Biapoiada: a outra direção quase não leva carga.
        const double main = material.e * h * h * h / 12, other = main / 100;
        return {ways.x ? main : other, ways.y ? main : other, 0, other / 2};
    }
    if (!slab.ribbed()) return PlateStiffness::isotropic(material.e * h * h * h / (12 * (1 - nu * nu)), nu);
    const RibSection r = ribSection(slab);
    const auto flange = PlateStiffness::isotropic(material.e * std::pow(r.hf, 3) / (12 * (1 - nu * nu)), nu);
    const double rib = material.e * r.inertia / r.s;
    return {ways.x ? rib : flange.dx, ways.y ? rib : flange.dy, 0, flange.g};
}

double ribCracking(const RibSection& r, double d, double fck, double modulus, double moment, double area) {
    // α = 1,2 nas seções T com a alma tracionada (17.3.1).
    const double mr = 1.2 * concrete::fctm(fck) * r.inertia / r.down;
    if (!(moment > mr) || !(area > 0) || !(modulus > 0)) return 1;
    const double n = kEs / modulus;
    // Linha neutra no estádio II, na mesa ou na alma.
    const auto still = [&](double x) {
        const double wing = std::min(x, r.hf);
        return r.s * wing * (x - wing / 2) + (x > r.hf ? r.bw * (x - r.hf) * (x - r.hf) / 2 : 0) - n * area * (d - x);
    };
    double low = 0, high = d;
    for (int i = 0; i < 80; ++i) {
        const double middle = (low + high) / 2;
        (still(middle) > 0 ? high : low) = middle;
    }
    const double x = (low + high) / 2, wing = std::min(x, r.hf);
    const double second = r.s * (std::pow(wing, 3) / 12 + wing * std::pow(x - wing / 2, 2)) + (x > r.hf ? r.bw * std::pow(x - r.hf, 3) / 3 : 0) +
                          n * area * (d - x) * (d - x);
    const double part = std::pow(mr / moment, 3);
    return r.inertia / std::min(r.inertia, part * r.inertia + (1 - part) * second);
}

double ribCrackingTop(const RibSection& r, double d, double fck, double modulus, double moment, double area) {
    const double mr = 1.2 * concrete::fctm(fck) * r.inertia / (r.h - r.down);
    if (!(moment > mr) || !(area > 0) || !(modulus > 0)) return 1;
    // No estádio II só a alma, comprimida embaixo, e o aço.
    const double na = kEs / modulus * area, x = na / r.bw * (std::sqrt(1 + 2 * d * r.bw / na) - 1);
    const double second = r.bw * x * x * x / 3 + na * (d - x) * (d - x), part = std::pow(mr / moment, 3);
    return r.inertia / std::min(r.inertia, part * r.inertia + (1 - part) * second);
}

RibTop ribTop(const concrete::Params& p, const model::Slab& slab, double d, double md, double vd, double q) {
    RibTop out;
    const RibSection r = ribSection(slab);
    const auto at = [&](double e) { return std::max(0.0, md - vd * e + q * e * e / 2) * r.s; };
    double e = slab.ribs.solid;
    double inRib = concrete::requiredSteel(p, r.bw, d, at(e));
    while (inRib < 0 && e < 3) e = up5(e + 0.05), inRib = concrete::requiredSteel(p, r.bw, d, at(e));
    if (e > slab.ribs.solid + 1e-9) out.wanted = e;
    out.area = std::max(0.0, inRib) / r.s;
    if (e > 0) {
        const double massive = concrete::requiredSteel(p, 1, d, md);
        out.crushed = massive < 0;
        out.area = std::max(out.area, massive < 0 ? 0.01 * d : massive);
    }
    return out;
}

double ribTopMinimum(const model::Slab& slab, double fck) {
    const auto& r = slab.ribs;
    const double b = slab.ribs.solid > 0 ? 1 : r.width / r.spacing;
    return std::max(0.9e-4, 0.67 * concrete::minimumRatio(fck) * b * slab.thickness);
}

void designRibs(const model::Slab& slab, const model::Material& material, SlabDesign& out, const RibEfforts& e) {
    const auto& r = slab.ribs;
    const bool joist = slab.kind == model::SlabKind::Joist;
    concrete::Params p;
    p.fck = out.fck, p.cover = slab.cover;
    auto& ribs = out.ribs;
    ribs.section = ribSection(slab);
    ribs.ways = ribWays(slab, out.rect);
    const RibSection& t = ribs.section;
    const SlabVolumes volumes = slabVolumes(slab, out.region);
    ribs.concrete = volumes.concrete, ribs.filler = volumes.filler, ribs.count = volumes.ribs, ribs.bracing = volumes.bracing;
    if (joist) ribs.truss = trussFor(slab), ribs.trussLength = volumes.trusses;

    // Limites de forma (13.2.4.2).
    const double clear = r.spacing - r.width, thinnest = std::max(0.04, clear / 15);
    if (r.topping < thinnest - 1e-6) out.failures.push_back("Capa abaixo do mínimo (4 cm e 1/15 da distância livre entre nervuras): use " + cm(std::ceil(thinnest * 200 - 1e-6) / 200) + " cm.");
    if (r.width < 0.05 - 1e-9) out.failures.push_back("Nervura com menos de 5 cm de largura: alargue.");
    if (r.spacing > 1.10 + 1e-9) out.failures.push_back("Nervuras a mais de 110 cm: a capa teria de ser calculada como laje maciça. Aproxime as nervuras.");
    else if (r.spacing > 0.65 + 1e-9 && !(r.spacing <= 0.90 + 1e-9 && r.width > 0.12))
        out.failures.push_back("Nervuras a mais de 65 cm precisam de estribos, que não são calculados: aproxime as nervuras, ou até 90 cm com mais de 12 cm de largura.");
    if (joist && ribs.truss.height > slab.thickness - 0.02 + 1e-9) out.failures.push_back("A treliça " + ribs.truss.name + " não cabe na altura: escolha outra ou aumente a altura.");

    // Embaixo: barras em cada nervura, além dos fios da treliça.
    const double base = joist ? std::max(r.width, 0.12) : r.width, room = base - 2 * slab.cover;
    double least = 1e30, provided = 0, depth = 0, critical = 0;
    double service = -1;
    for (std::size_t k = 0; k < 2; ++k) {
        const bool alongX = k == 0;
        if (!(alongX ? ribs.ways.x : ribs.ways.y)) continue;
        const bool second = !ribs.ways.one() && !alongX;
        SlabSteel s;
        s.face = alongX ? SlabFace::BottomX : SlabFace::BottomY;
        s.md = e.moment[k];
        const double wires = joist ? ribs.truss.area() : 0;
        static const std::vector<double> bitolas{0.0063, 0.008, 0.010, 0.0125, 0.016, 0.020, 0.025};
        bool found = false, crushed = false;
        double d = 0;
        // Entre as que cabem, a que gasta menos aço; empatadas, a de menos barras.
        for (double phi : bitolas) {
            if (slab.phi > 0.0055 && std::abs(phi - slab.phi) > 1e-6) continue;
            const double here = slab.thickness - slab.cover - phi / 2 - (second ? phi : 0);
            const double area = concrete::requiredSteel(p, t.bw, here, s.md * t.s, {t.s, t.hf});
            if (area < 0) {
                crushed = !found;
                break;
            }
            const double needed = std::max(area, concrete::minimumRatio(out.fck) * t.area);
            if (needed <= wires * (1 + 1e-9)) {
                s.perRib = 0, s.diameter = 0, s.provided = wires / t.s, s.required = needed / t.s, d = here, found = true;
                break;
            }
            const int bars = std::max(1, static_cast<int>(std::ceil((needed - wires) / concrete::barArea(phi) - 1e-9)));
            const int most = std::max(1, static_cast<int>(std::floor((room + std::max(0.02, phi)) / (phi + std::max(0.02, phi)) + 1e-6)));
            if (bars > most || phi > room + 1e-9) continue;
            const double offered = (wires + bars * concrete::barArea(phi)) / t.s;
            if (found && offered >= s.provided * (1 - 1e-9)) continue;
            s.perRib = bars, s.diameter = phi, s.provided = offered, s.required = needed / t.s, d = here, found = true;
        }
        s.ribs = true;
        s.spacing = found ? t.s : 0;
        if (crushed) out.failures.push_back("Momento alto demais para a altura (x/d > 0,45): aumente a altura da laje.");
        else if (!found) out.failures.push_back("A armadura não cabe na nervura: aumente a altura, alargue ou aproxime as nervuras.");
        for (const Rect& band : out.region.parts(alongX)) {
            SlabSteel piece = s;
            const double length = alongX ? band.lx() : band.ly(), across = alongX ? band.ly() : band.lx();
            piece.placed = true, piece.alongX = alongX, piece.band = band;
            if (piece.perRib > 0) {
                piece.bars = count(across, t.s) * piece.perRib;
                piece.length = length + 0.10;
                piece.mass = piece.bars * piece.length * concrete::barMass(piece.diameter);
            }
            out.steel.push_back(piece);
        }
        if (second || !depth) depth = d;
        if (found && s.provided < least) least = s.provided;
        if (e.service[k] > service) service = e.service[k], provided = s.provided * t.s, critical = d;
    }
    out.d = critical > 0 ? critical : depth;
    if (joist) ribs.trussMass = ribs.trussLength * ribs.truss.mass;

    // Capa: tela nas duas direções, no mínimo 0,6 cm²/m e 3 barras por metro (NBR 14859-1). Acima
    // de 65 cm, também a flexão entre as nervuras.
    double topping = 0.6e-4;
    if (r.spacing > 0.65 + 1e-9 && r.spacing <= 1.10 + 1e-9) {
        const double area = concrete::requiredSteel(p, 1, r.topping / 2, out.design * clear * clear / 10);
        if (area < 0) out.failures.push_back("A capa não resiste entre as nervuras: aumente a capa ou aproxime as nervuras.");
        topping = std::max(topping, area);
    }
    if (e.topField > 0) {
        const double area = concrete::requiredSteel(p, t.bw, out.d, e.topField * t.s) / t.s;
        if (area < 0) out.failures.push_back("Momento em cima, longe dos apoios, alto demais para a nervura: aumente a altura.");
        topping = std::max(topping, area);
    }
    SlabSteel mesh;
    mesh.face = SlabFace::Topping, mesh.required = topping;
    for (double phi : {0.005, 0.0063, 0.008}) {
        const double spacing = std::floor(std::min(0.30, concrete::barArea(phi) / topping) * 200 + 1e-6) / 200;
        if (spacing < 0.08 - 1e-9) continue;
        mesh.diameter = phi, mesh.spacing = spacing, mesh.provided = concrete::barArea(phi) / spacing;
        break;
    }
    if (!mesh.enough()) out.failures.push_back("A armadura da capa não cabe: aumente a altura da laje.");
    else
        for (const bool alongX : {true, false})
            for (const Rect& band : out.region.parts(alongX)) {
                SlabSteel piece = mesh;
                piece.placed = true, piece.alongX = alongX, piece.band = band;
                piece.bars = count(alongX ? band.ly() : band.lx(), mesh.spacing);
                piece.length = std::max(0.1, (alongX ? band.lx() : band.ly()) - 2 * slab.cover);
                piece.mass = piece.bars * piece.length * concrete::barMass(piece.diameter);
                out.steel.push_back(piece);
            }
    // Nervuras de travamento: 2 φ 8 embaixo, de fora a fora.
    if (ribs.bracing > 0)
        for (const Rect& band : out.region.parts(ribs.ways.x)) {
            const double length = ribs.ways.x ? band.lx() : band.ly();
            const int here = length < 4 - 1e-6 ? 0 : static_cast<int>(std::floor(length / 2 + 1e-6)) - 1;
            if (!here) continue;
            SlabSteel s;
            s.face = SlabFace::Bracing, s.placed = true, s.alongX = !ribs.ways.x, s.band = band;
            s.diameter = 0.008, s.spacing = length / (here + 1), s.provided = s.required = 2 * concrete::barArea(0.008);
            s.bars = 2 * here, s.length = (ribs.ways.x ? band.ly() : band.lx()) + 0.10;
            s.mass = s.bars * s.length * concrete::barMass(s.diameter);
            out.steel.push_back(s);
        }

    // Cortante sem estribos, na nervura, onde acaba a faixa maciça.
    const double dv = out.d, slope = std::max(e.relief, 1.0);
    if (dv > 0 && least < 1e29) {
        ribs.vrd = plainShear(p, dv, least * t.s / (t.bw * dv)) * t.bw;
        // O peso da faixa maciça entra na média da laje, mas não passa por onde ela acaba.
        model::Slab bare = slab;
        bare.ribs.solid = 0;
        const auto weight = [&](const model::Slab& which) {
            const SlabVolumes v = slabVolumes(which, out.region);
            return (v.concrete * material.unitWeight + v.filler * r.filler) / out.region.area();
        };
        const double inside = out.self > 0 ? 1 - 1.4 * (weight(slab) - weight(bare)) / std::max(out.design, 1.0) : 1;
        const double reaction = e.shear * out.gammaN;
        ribs.vd = std::max(0.0, reaction - slope * r.solid) * inside * t.s;
        if (ribs.vd > ribs.vrd * (1 + 1e-9)) ribs.wanted = std::max(ribs.wanted, up5((reaction - 0.98 * ribs.vrd / t.s / inside) / slope));
        // Na faixa maciça, a laje inteira resiste.
        const double massive = plainShear(p, dv, least / dv);
        if (e.shear * out.gammaN > massive && (r.solid > 0 || ribs.wanted > 0))
            out.failures.push_back("Cortante no apoio acima do que resiste até a faixa maciça (" + fixed(e.shear * out.gammaN / 1000, 1) + " > " +
                                   fixed(massive / 1000, 1) + " kN/m): aumente a altura da laje.");
        out.vd = ribs.vd, out.vrd = ribs.vrd;
    }
    if (ribs.wanted > r.solid + 1e-9) {
        const double widest = ribs.ways.one() ? e.span[ribs.ways.x ? 0 : 1] : std::min(e.span[0], e.span[1]);
        if (ribs.wanted > widest / 4) out.failures.push_back("A nervura não resiste junto do apoio: aumente a altura, alargue ou aproxime as nervuras.");
        else out.failures.push_back("A nervura não resiste junto do apoio: faça faixa maciça de " + cm(ribs.wanted) + " cm.");
    }

    // Flecha.
    out.elastic = e.elastic;
    out.cracking = ribCracking(t, critical, out.fck, material.e, service * t.s, provided);
    out.creep = kCreep;
    out.deflection = e.elastic * out.cracking * (1 + kCreep);
    out.limit = e.limitSpan / 250;
    // Contraflecha: até l/350 (tabela 13.3).
    const double largest = e.limitSpan / 350, camber = std::min(r.camber, largest);
    out.camber = camber;
    if (r.camber > largest + 1e-9) out.failures.push_back("Contraflecha acima de l/350 = " + fixed(largest * 1000, 1) + " mm: reduza.");
    if (out.deflection - camber > out.limit * (1 + 1e-6)) {
        const double missing = up5((out.deflection - out.limit) * 10) / 10;  // de 5 em 5 mm
        out.failures.push_back("Flecha " + fixed((out.deflection - camber) * 1000, 1) + " mm acima do limite l/250 = " + fixed(out.limit * 1000, 1) + " mm: " +
                               (missing <= largest + 1e-9 ? "use contraflecha de " + fixed(missing * 100, 1) + " cm ou aumente a altura." : "aumente a altura."));
    }

    if (joist) out.notes.push_back("Os fios de baixo da treliça contam na armadura; as diagonais não contam no cortante. O escoramento e a fase de montagem não são calculados.");
    if (ribs.bracing > 0)
        out.notes.push_back("Nervuras de travamento: " + std::to_string(ribs.bracing) + " por vão, com 10 cm, uma a cada 2 m no máximo.");
    if (!r.continuous) out.notes.push_back("Calculada como apoiada nas vigas, sem contar com a continuidade. Em cima vai só a armadura contra fissuras.");
    if (out.fck != material.strengthCompression) out.notes.push_back("fck de 25 MPa adotado: o material não informa a resistência entre 20 e 50 MPa.");
}
}
