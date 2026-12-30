#include "core/concrete/BeamLayout.h"

#include "core/concrete/Formulas.h"
#include "core/concrete/Schedule.h"

namespace viga::concrete::detail {
namespace {
constexpr double kEps = 1e-12;
constexpr double kLap = 0.20;       // traspasse construtivo do porta-estribo (m)
constexpr double kShortGap = 1.0;   // vão entre negativas que não compensa porta-estribo à parte (m)
constexpr double kBreak = 0.30;     // idem, nas demais barras (m)
constexpr int kStages = 3;          // comprimentos diferentes, além das barras corridas
constexpr double kShelter = 0.07;   // concreto ao lado do gancho (NBR 6118, 18.3.2.4.1)
constexpr double kLongLeg = 35, kLongRadius = 8.5;  // em φ: dobra com pino de 15φ

double bendRadius(double phi) { return (phi < 0.02 ? 2.5 : 4.0) * phi; }

double roundDown(double x) { return std::floor(x * 20 + 1e-6) / 20; }
double roundUp(double x) { return std::ceil(x * 20 - 1e-6) / 20; }

// O aço que cada ponto da face pede, para uma altura útil.
class Demand {
public:
    Demand(const Context& c, Face face, double phi) : c_(c), bottom_(face == Face::Bottom), own_(bottom_ ? 0 : 1) {
        const auto& g = c.g;
        compressed_ = g.flanged() && bottom_ == g.flangeTop ? Flange{g.beff, g.hf} : Flange{};
        minimum_ = minimumRatio(c.p.fck) * g.bw * g.h;
        if (g.flanged()) {
            // NBR 6118, 17.3.5.2: Md,mín = 0,8 W0 fctk,sup, e não menos que 0,15% Ac.
            const double w0 = g.inertia / (bottom_ ? g.yBottom : g.yTop);
            const double steel = requiredSteel(c.p, g.bw, g.h - c.p.cover - c.phiStirrup - phi / 2,
                                               0.8 * w0 * 1.3 * fctm(c.p.fck), compressed_);
            minimum_ = std::max(steel, 0.0015 * (g.minimum > 0 ? g.minimum : g.area));
        }
        const auto& m = moments();
        peak_ = static_cast<std::size_t>(std::max_element(m.begin(), m.end()) - m.begin());
    }
    const std::vector<double>& moments() const { return c_.moments[own_]; }
    bool carries() const { return !c_.pressed[own_].empty() && std::any_of(c_.pressed[own_].begin(), c_.pressed[own_].end(), [](double a) { return a > 0; }); }

    // Só para o momento, sem o mínimo; negativo se a seção não aguenta.
    double steel(double moment, double d) const {
        if (moment <= c_.noise) return 0;
        const double single = requiredSteel(c_.p, c_.g.bw, d, moment, compressed_);
        if (single >= 0 || !c_.p.doubleSteel) return single;
        return requiredDouble(c_.p, c_.g.bw, d, c_.edge[1 - own_], moment, compressed_).tension;
    }
    // Negativo se a seção não aguenta.
    double at(std::size_t i, double d, double* squeezed = nullptr) const {
        const Params& p = c_.p;
        if (!c_.sink[own_].empty()) d -= c_.sink[own_][i];
        double moment = moments()[i], tension = 0, lateral = 0, out = 0;
        bool bothFaces = false;  // tração com pequena excentricidade
        if (c_.combined) {
            // Tração: momento em relação à armadura tracionada, mais N/fyd. A
            // compressão fica a favor da segurança aqui e é conferida depois.
            tension = c_.samples[i].tension;
            lateral = c_.samples[i].my / (0.8 * c_.g.bw * fyd(p));
            if (moment > c_.noise) {
                moment -= tension * (d - (bottom_ ? c_.g.yTop : c_.g.yBottom));
                bothFaces = moment <= c_.noise;
            }
        }
        if (moment > c_.noise) {
            double steel = requiredSteel(p, c_.g.bw, d, moment, compressed_);
            if (steel < 0 && p.doubleSteel) {
                const auto both = requiredDouble(p, c_.g.bw, d, c_.edge[1 - own_], moment, compressed_);
                steel = both.tension;
                if (squeezed) *squeezed = both.compression;
            }
            if (steel < 0) return -1;
            out = std::max(steel + tension / fyd(p) + lateral, minimum_);
        } else if (c_.combined && (tension > 1000 || lateral > 0.2 * minimum_)) {
            // As duas faces tracionadas: a normal se reparte pela distância
            // entre as armaduras e o momento puxa mais a sua face.
            const double couple = bothFaces ? moments()[i] / (fyd(p) * std::max(2 * d - c_.g.h, 0.5 * c_.g.h)) : 0;
            out = std::max(tension / (2 * fyd(p)) + couple + lateral, minimum_);
        }
        out *= c_.extra[own_];
        if (!c_.pressed[own_].empty()) out = std::max(out, c_.pressed[own_][i]);
        return out + c_.torsion[i];  // a parcela da torção soma-se à da flexão
    }
    double atPeak(double d) const { return at(peak_, d); }
    // O maior de todos os pontos, com os vetores por estação; negativo se a seção não aguenta.
    double all(double d, std::vector<double>& required, std::vector<double>& squeezed) const {
        required.assign(c_.samples.size(), 0), squeezed.assign(c_.samples.size(), 0);
        double largest = 0;
        for (std::size_t i = 0; i < required.size(); ++i) {
            required[i] = at(i, d, &squeezed[i]);
            if (required[i] < 0) return -1;
            largest = std::max(largest, required[i]);
        }
        return largest;
    }

private:
    const Context& c_;
    bool bottom_;
    std::size_t own_;
    Flange compressed_;
    double minimum_ = 0;
    std::size_t peak_ = 0;
};

// Trecho em que um par de barras faz falta.
struct Region {
    double from = 0, to = 0;      // onde precisa estar ancorado
    double x0 = 0, x1 = 0;        // as pontas
    double anchorage0 = 0, anchorage1 = 0;
    bool end0 = false, end1 = false;  // segue até a ponta da viga
};
}

int ceilCount(double area, double bar) { return static_cast<int>(std::ceil(area / bar - 1e-9)); }

std::vector<double> shifted(const std::vector<Sample>& s, double al, bool positive) {
    std::vector<double> out(s.size(), 0);
    std::size_t first = 0;
    for (std::size_t i = 0; i < s.size(); ++i) {
        while (s[first].x < s[i].x - al - 1e-9) ++first;
        for (std::size_t j = first; j < s.size() && s[j].x <= s[i].x + al + 1e-9; ++j)
            out[i] = std::max(out[i], positive ? s[j].high : -s[j].low);
    }
    return out;
}

Layout layout(const Context& c, Face face, double phi, double thin) {
    Layout out;
    out.option.diameter = phi, out.option.thin = thin;
    const Params& p = c.p;
    const Geometry& g = c.g;
    const double h = g.h, length = g.length;
    const bool bottom = face == Face::Bottom;
    // Quando a mesa está do lado armado, as barras podem se espalhar por ela.
    const bool spread = p.flangeBars && g.flanged() && !g.slab && bottom != g.flangeTop;
    const BarSpace space{g.bw, p.cover, c.phiStirrup, p.aggregate, bottom ? 0 : p.vibrator,
                         spread ? (g.beff - g.bw) / 2 : 0, c.most[bottom ? 0 : 1]};
    if (barsInRow(space, phi) < 2) {
        out.option.reason = "não cabem duas barras na largura";
        return out;
    }
    const Demand demand(c, face, phi);
    const bool carries = demand.carries();
    if (carries && phi > 4 * c.phiStirrup + 1e-9) {
        out.option.reason = "barra comprimida pede estribo de pelo menos φ/4";
        return out;
    }
    const double hangers = 2 * barArea(kHanger);

    // O arranjo com menos aço que atende o ponto mais armado, já com a altura útil dele.
    BarPattern pattern;
    double largest = 0, known = -1;  // known: altura útil dos vetores já calculados
    const auto serves = [&](const BarPattern& candidate) -> int {  // -1: a seção não aguenta
        const double d = h - candidate.edge;
        const double least = demand.atPeak(d);
        if (least < 0) return -1;
        if (candidate.area < least - kEps) return 0;
        if (std::abs(known - d) > 1e-9) {
            largest = demand.all(d, out.required, out.pressed), known = d;
            if (largest < 0) return -1;
        }
        return candidate.area >= largest - kEps ? 1 : 0;
    };
    const char* const weak = "seção insuficiente para o momento (x/d > 0,45): aumente h ou fck";
    if (thin > 0) {
        double best = 0;
        for (const auto& candidate : mixedPatterns(space, phi, thin)) {
            const double value = candidate.area * (1 + 0.05 * (candidate.layers - 1));
            if (!pattern.bars.empty() && value >= best) continue;
            if (serves(candidate) == 1) pattern = candidate, best = value;
        }
        if (pattern.bars.empty()) {
            out.option.reason = "as duas bitolas juntas não cabem em duas camadas";
            return out;
        }
    } else {
        for (int n = 2; pattern.bars.empty(); ++n) {
            const auto candidates = patternsOf(space, phi, n);
            if (candidates.empty()) {
                out.option.reason = "exigiria mais de três camadas";
                return out;
            }
            for (const auto& candidate : candidates) {
                const int answer = serves(candidate);
                if (answer < 0) {
                    out.option.reason = weak;
                    return out;
                }
                if (answer > 0) {
                    pattern = candidate;
                    break;
                }
            }
        }
    }
    out.d = h - pattern.edge;
    largest = demand.all(out.d, out.required, out.pressed);
    out.tight = pattern.tight;
    const int units = static_cast<int>(pattern.count.size());
    const auto unitsFor = [&](double area) {
        int k = 0;
        while (k < units && pattern.reach[static_cast<std::size_t>(k)] < area - kEps) ++k;
        return std::min(k + 1, units);
    };
    const auto reachOf = [&](int k) { return k > 0 ? pattern.reach[static_cast<std::size_t>(k) - 1] : 0.0; };
    const auto thickest = [&](int k) {
        double most = 0;
        for (int i = 0; i < (k > 0 ? pattern.count[static_cast<std::size_t>(k) - 1] : 0); ++i)
            most = std::max(most, pattern.bars[static_cast<std::size_t>(i)].diameter);
        return most;
    };
    const double webLeft = (g.box() - g.bw) / 2;
    const auto& samples = c.samples;

    // Até onde vão as barras que chegam às pontas: com gancho, até o cobrimento da face de fora do
    // apoio; retas, onde outra viga continua.
    const auto limit = [&](int side, double straight) {
        const End& end = c.ends[static_cast<std::size_t>(side)];
        double past = -p.cover;  // além do eixo do apoio
        if (end.known) past = end.through ? straight : end.outer - p.cover;
        return side == 0 ? -past : length + past;
    };
    const auto put = [&](const Slot& slot, double x0, double x1, double e0, double e1, bool end0, bool end1, bool hanger) {
        Bar bar;
        bar.face = face, bar.diameter = slot.diameter, bar.layer = slot.layer, bar.hanger = hanger;
        bar.across = webLeft + slot.across;
        bar.height = bottom ? slot.edge : h - slot.edge;
        bar.x0 = x0, bar.x1 = x1;
        bar.hook0 = end0 && !(c.ends[0].known && c.ends[0].through);
        bar.hook1 = end1 && !(c.ends[1].known && c.ends[1].through);
        bar.leg0 = bar.hook0 ? 15 * slot.diameter : 0, bar.leg1 = bar.hook1 ? 15 * slot.diameter : 0;
        bar.effective0 = end0 ? 0 : e0, bar.effective1 = end1 ? length : e1;
        out.bars.push_back(bar);
    };
    const auto straightPast = [&](int side, double diameter, double anchorage) {
        const End& end = c.ends[static_cast<std::size_t>(side)];
        // Embaixo, 10φ a partir da face (18.3.2.4.1); em cima, a ancoragem além do apoio.
        return bottom ? std::max(end.outer, 10 * diameter - end.inner) : end.outer + anchorage;
    };
    // Um par de barras em um trecho.
    const auto place = [&](int unit, const Region& r) {
        const int first = unit > 0 ? pattern.count[static_cast<std::size_t>(unit) - 1] : 0;
        for (int i = first; i < pattern.count[static_cast<std::size_t>(unit)]; ++i) {
            const Slot& slot = pattern.bars[static_cast<std::size_t>(i)];
            const double x0 = r.end0 ? limit(0, straightPast(0, slot.diameter, r.anchorage0)) : r.x0;
            const double x1 = r.end1 ? limit(1, straightPast(1, slot.diameter, r.anchorage1)) : r.x1;
            put(slot, x0, x1, std::min(r.from, x0 + r.anchorage0), std::max(r.to, x1 - r.anchorage1), r.end0, r.end1, false);
        }
    };
    const double full = anchorageLength(p, phi, bottom);
    const Region whole{0, length, 0, length, full, full, true, true};

    // Trechos em que o par "unit" (a partir de 1) é necessário, mais a ancoragem.
    const auto regionsOf = [&](int unit, const std::vector<int>& need) {
        const double diameter = pattern.bars[static_cast<std::size_t>(pattern.count[static_cast<std::size_t>(unit) - 1]) - 1].diameter;
        const double basic = anchorageLength(p, diameter, bottom);  // em cima: má aderência
        const double least = std::max({0.3 * basic, 10 * diameter, 0.1});
        std::vector<Region> regions;
        for (std::size_t i = 0; i < need.size();) {
            if (need[i] < unit) {
                ++i;
                continue;
            }
            std::size_t end = i;
            int most = 0;
            double steel = 0;
            while (end < need.size() && need[end] >= unit) {
                most = std::max(most, need[end]), steel = std::max(steel, out.required[end]);
                ++end;
            }
            const double anchorage = std::max(basic * std::min(steel / reachOf(most), 1.0), least);
            Region r{samples[i].x, samples[end - 1].x, 0, 0, anchorage, anchorage};
            r.x0 = roundDown(r.from - anchorage), r.x1 = roundUp(r.to + anchorage);
            // Um intervalo curto não paga duas barras a mais para cortar.
            if (!regions.empty() && r.x0 <= regions.back().x1 + kBreak) {
                Region& last = regions.back();
                last.x1 = std::max(last.x1, r.x1), last.to = r.to;
                last.anchorage1 = std::max(last.anchorage1, anchorage);
            } else {
                regions.push_back(r);
            }
            i = end;
        }
        // Dentro do apoio extremo a barra não para no meio do caminho.
        for (auto& r : regions) {
            r.end0 = r.x0 <= std::max(p.cover, c.ends[0].inner) + 1e-9;
            r.end1 = r.x1 >= length - std::max(p.cover, c.ends[1].inner) - 1e-9;
        }
        return regions;
    };

    // Os pares que não correm a viga toda param em no máximo três comprimentos: cada um usa o do
    // primeiro do seu grupo, que é o maior.
    const auto leader = [&](int unit, int running) {
        const int rest = units - running;
        if (rest <= kStages) return unit;
        const int stage = (unit - running - 1) * kStages / rest;
        int first = unit;
        while (first - 1 > running && (first - running - 2) * kStages / rest == stage) --first;
        return first;
    };

    std::vector<int> need(samples.size(), 0);
    if (bottom) {
        // Barras que seguem até as pontas: pelo menos 1/3 da armadura do vão e o necessário para
        // a força no apoio extremo (al/d · Vd).
        for (std::size_t i = 0; i < need.size(); ++i) need[i] = out.required[i] > 0 ? unitsFor(out.required[i]) : 0;
        double wanted = std::max(largest / 3, c.shift / out.d * c.endShear / fyd(p));
        std::array<EndAnchor, 2> anchors;
        std::array<bool, 2> checked{};
        for (std::size_t side = 0; side < 2; ++side) {
            const End& end = c.ends[side];
            if (!end.known || end.through) continue;
            checked[side] = true;
            double span = 0;
            for (std::size_t i = 0; i < samples.size(); ++i)
                if (samples[i].x >= end.from - 1e-9 && samples[i].x <= end.to + 1e-9) span = std::max(span, demand.moments()[i]);
            const double middle = std::max(0.0, demand.steel(span, out.d));
            const double tie = (c.shift / out.d * end.shear + end.tension) / fyd(p);  // 18.3.2.4 b
            const double bending = end.high > c.noise ? std::max(0.0, demand.steel(end.high, out.d)) : 0;
            EndAnchor& a = anchors[side];
            a.x = side ? length : 0, a.support = end.kind, a.element = end.element;
            a.steel = std::max({tie + bending, middle * (-end.low <= 0.5 * span ? 1.0 / 3 : 0.25)});
            a.available = end.inner + end.outer - p.cover;
            a.sheltered = end.lateral >= kShelter - 1e-9 && bending <= 0;
        }
        int continuous = std::max(unitsFor(wanted), pattern.count.front() < 2 && units > 1 ? 2 : 1);
        if (p.straightBars) continuous = units;
        const auto check = [&](std::size_t side, int k) {
            EndAnchor& a = anchors[side];
            a.reaching = reachOf(k), a.diameter = thickest(k);
            const double shortest = std::max(bendRadius(a.diameter) + 5.5 * a.diameter, 0.06);
            const double hooked = 0.7 * anchorageLength(p, a.diameter, true) * std::min(1.0, a.steel / a.reaching);
            a.needed = a.sheltered ? shortest : std::max(shortest, hooked);
            return a.ok = a.available >= a.needed - 1e-9;
        };
        // Quantos pares chegam a cada ponta. Se o gancho não couber, mais barras até lá repartem a
        // força e encurtam a ancoragem.
        std::array<int, 2> arrive{continuous, continuous};
        for (std::size_t side = 0; side < 2; ++side) {
            if (!checked[side]) continue;
            const int least = std::max(continuous, unitsFor(anchors[side].steel));
            int k = least;
            while (k <= units && !check(side, k)) ++k;
            if (k > units) check(side, k = least);
            arrive[side] = k;
        }
        for (std::size_t side = 0; side < 2; ++side) {
            EndAnchor& a = anchors[side];
            if (!checked[side]) continue;
            if (!a.ok && a.available >= 0.06 - 1e-9) {
                // Grampos levam o que o gancho não consegue (NBR 6118, 18.3.2.4.1).
                const double shortest = bendRadius(a.diameter) + 5.5 * a.diameter;
                const double held = a.available >= shortest ? a.reaching * a.available / (0.7 * anchorageLength(p, a.diameter, true)) : 0;
                const double rest = std::max(0.0, a.steel - held);
                for (double tie : {0.0063, 0.008, 0.010, 0.0125}) {
                    const double basic = anchorageLength(p, tie, true), straight = a.available - tie;
                    if (straight < bendRadius(tie) + tie) break;
                    const double area = rest * std::max(1.0, basic / (straight + 0.3 * basic));
                    const int count = std::max(1, ceilCount(area, 2 * barArea(tie)));
                    if (count > 3) continue;
                    a.hairpins = count, a.hairpinDiameter = tie;
                    a.hairpinLeg = roundUp(a.available + 95 * tie);
                    a.hairpinLength = 2 * a.hairpinLeg + std::max(0.05, g.bw - 2 * p.cover - 2 * c.phiStirrup);
                    a.ok = true;
                    break;
                }
            }
            out.anchors.push_back(a);
        }
        for (int unit = 0; unit < continuous; ++unit) place(unit, whole);
        for (int unit = continuous + 1; unit <= units; ++unit) {
            auto regions = regionsOf(leader(unit, continuous), need);
            if (regions.empty()) continue;
            if (unit <= arrive[0]) regions.front().end0 = true;
            if (unit <= arrive[1]) regions.back().end1 = true;
            for (const auto& r : regions) place(unit - 1, r);
        }
    } else {
        // Em cima, as grossas ficam nos cantos do estribo sobre os apoios; entre elas, porta-estribos.
        const bool asked = largest > hangers + kEps;
        for (std::size_t i = 0; i < need.size(); ++i)
            need[i] = out.required[i] > hangers + kEps ? unitsFor(out.required[i]) : carries ? 1 : 0;
        Slot corner[2];
        const double inset = p.cover + c.phiStirrup + kHanger / 2;
        corner[0] = {kHanger, inset, inset, 1, true}, corner[1] = {kHanger, g.bw - inset, inset, 1, true};
        if (!asked && !carries) {
            for (const Slot& slot : corner) put(slot, limit(0, straightPast(0, kHanger, 0.2)), limit(1, straightPast(1, kHanger, 0.2)), 0, length, true, true, true);
        } else {
            // Pares a mais, sempre dentro do trecho dos de canto.
            std::vector<Region> corners = p.straightBars || carries || phi <= kHanger + kEps ? std::vector<Region>{whole} : regionsOf(1, need);
            for (auto& r : corners) {
                r.end0 = r.end0 || r.x0 < kShortGap, r.end1 = r.end1 || length - r.x1 < kShortGap;
                if (r.end0) r.x0 = 0;
                if (r.end1) r.x1 = length;
            }
            std::vector<Region> joined;
            for (const auto& r : corners) {
                if (!joined.empty() && r.x0 - joined.back().x1 < kShortGap) {
                    Region& last = joined.back();
                    last.to = r.to, last.x1 = r.x1, last.anchorage1 = r.anchorage1, last.end1 = r.end1;
                } else {
                    joined.push_back(r);
                }
            }
            for (const auto& r : joined) place(0, r);
            for (int unit = 2; unit <= units; ++unit) {
                if (p.straightBars) {
                    place(unit - 1, whole);
                    continue;
                }
                for (const auto& r : regionsOf(leader(unit, 1), need)) place(unit - 1, r);
            }
            // Porta-estribos entre as negativas. Onde o pouco de tração que sobra é deles, a
            // emenda é por traspasse de verdade; senão, só o construtivo.
            const double basic = anchorageLength(p, kHanger, false), lap = lapLength(p, kHanger, false);
            for (std::size_t k = 0; k <= joined.size(); ++k) {
                const Region* before = k > 0 ? &joined[k - 1] : nullptr;
                const Region* after = k < joined.size() ? &joined[k] : nullptr;
                if ((before && before->end1) || (after && after->end0)) continue;
                const double from = before ? before->to : 0, to = after ? after->from : length;
                bool works = false;
                for (std::size_t i = 0; i < samples.size() && !works; ++i)
                    works = samples[i].x > from - 1e-9 && samples[i].x < to + 1e-9 && need[i] == 0 && out.required[i] > 0;
                const double x0 = !before ? 0 : works ? std::min(from - basic, before->x1 - lap) : before->x1 - kLap;
                const double x1 = !after ? length : works ? std::max(to + basic, after->x0 + lap) : after->x0 + kLap;
                for (const Slot& slot : corner)
                    put(slot, before ? roundDown(x0) : limit(0, straightPast(0, kHanger, 0.2)),
                        after ? roundUp(x1) : limit(1, straightPast(1, kHanger, 0.2)), x0 + basic, x1 - basic, !before, !after, true);
            }
        }
        // Momento negativo na ponta: gancho dentro do apoio e, se não couber, dobra comprida.
        for (std::size_t side = 0; side < 2; ++side) {
            const End& end = c.ends[side];
            if (!end.known || end.through || -end.low <= c.noise) continue;
            EndAnchor a;
            a.x = side ? length : 0, a.top = true, a.support = end.kind, a.element = end.element;
            const double sink = c.sink[1].empty() ? 0 : side ? c.sink[1].back() : c.sink[1].front();
            a.steel = std::max(0.0, demand.steel(-end.low, out.d - sink));
            a.available = end.inner + end.outer - p.cover;
            for (const auto& bar : out.bars)
                if (side ? bar.hook1 : bar.hook0) a.reaching += barArea(bar.diameter), a.diameter = std::max(a.diameter, bar.diameter);
            if (!(a.reaching > 0) || !(a.steel > 0)) continue;
            const double basic = anchorageLength(p, a.diameter, false);
            a.needed = std::max({0.7 * basic * std::min(1.0, a.steel / a.reaching), 0.3 * basic, 10 * a.diameter, 0.1});
            a.ok = a.available >= a.needed - 1e-9;
            if (!a.ok) {
                const double leg = kLongLeg * a.diameter;
                a.longBend = true, a.needed = kLongRadius * a.diameter;
                a.ok = a.available >= a.needed - 1e-9 && (end.height <= 0 || leg <= end.height - 2 * p.cover + 1e-9);
                for (auto& bar : out.bars)
                    if (side ? bar.hook1 : bar.hook0) (side ? bar.leg1 : bar.leg0) = kLongLeg * bar.diameter;
            }
            out.anchors.push_back(a);
        }
    }

    out.option.bars = static_cast<int>(pattern.bars.size());
    out.option.layers = pattern.layers;
    out.option.area = pattern.area;
    if (!bottom && !carries && largest <= hangers + kEps) out.option.bars = 2, out.option.layers = 1, out.option.area = hangers;
    for (const auto& bar : out.bars) out.option.mass += bar.length() * barMass(bar.diameter);
    for (const auto& a : out.anchors) out.option.mass += a.hairpins * a.hairpinLength * barMass(a.hairpinDiameter);
    out.option.feasible = true;
    return out;
}
}
