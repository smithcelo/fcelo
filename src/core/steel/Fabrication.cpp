#include "core/steel/Fabrication.h"

#include "core/joints/JointDesign.h"
#include "core/model/Axes.h"
#include "core/sections/Folded.h"
#include "core/solver/Spatial.h"
#include "core/steel/Strength.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <numbers>
#include <numeric>
#include <sstream>

namespace viga::metal {
namespace {
using namespace model;
constexpr double kFlat = 1e-3;

Point3 minus(Point3 a, Point3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
double norm(Point3 a) { return std::sqrt(dot(a, a)); }
Point3 unit(Point3 a) { return scaled(a, 1 / norm(a)); }
int millimetres(double v) { return static_cast<int>(std::lround(v * 1000 + 1e-4)); }
std::string decimal(double v, int places) {
    std::ostringstream out;
    out.setf(std::ios::fixed), out.precision(places);
    out << (std::abs(v) < 0.5 * std::pow(10, -places) ? 0.0 : v);
    auto text = out.str();
    std::replace(text.begin(), text.end(), '.', ',');
    return text;
}

struct Steelwork {
    const StructuralModel& m;
    std::map<int, Profile> profiles;  // só as barras de aço com perfil conhecido
    std::map<int, solver::LocalAxes> axes;
    explicit Steelwork(const StructuralModel& model) : m(model) {
        for (const auto& [id, e] : m.elements()) {
            const auto section = m.sections().find(e.section);
            const auto material = m.materials().find(e.material);
            if (section == m.sections().end() || material == m.materials().end() || !looksSteel(material->second)) continue;
            if (const auto p = profileOf(section->second)) profiles.emplace(id, *p), axes.emplace(id, solver::localAxes(m, id));
        }
    }
    const Section& section(int id) const { return m.sections().at(m.elements().at(id).section); }
    const std::string& material(int id) const { return m.materials().at(m.elements().at(id).material).name; }
    double perMetre(int id) const { return section(id).area * massDensity(m.materials().at(m.elements().at(id).material)); }
    int other(int id, int node) const { return m.elements().at(id).start == node ? m.elements().at(id).end : m.elements().at(id).start; }
    bool released(int id, int node) const {
        const auto& e = m.elements().at(id);
        return ((e.start == node ? e.releaseStart : e.releaseEnd) & kReleaseMoment) != 0;
    }
    // Para longe do nó.
    Point3 out(int id, int node) const {
        const Point3 x = axes.at(id).x;
        return m.elements().at(id).start == node ? x : scaled(x, -1);
    }
    // Da face da alma ao centro de gravidade.
    double centre(int id) const {
        const auto& s = section(id);
        if (sections::isFolded(s.shape)) return sections::propertiesOf(sections::foldedOf(s.shape, s.dimensions)).centre;
        const auto& p = profiles.at(id);
        return (p.tf * p.bf * p.bf + (p.d - 2 * p.tf) * p.tw * p.tw / 2) / p.area;
    }
};

// Barras em linha que são uma peça só: mesma seção, mesmo giro, sem rótula no nó.
struct Chain {
    std::vector<int> bars, nodes;  // na ordem; um nó a mais
};
std::vector<Chain> chainsOf(const Steelwork& w, const std::vector<int>& bars) {
    const std::set<int> mine(bars.begin(), bars.end());
    const auto next = [&](int id, int node) {
        if (w.released(id, node) || w.m.hinges().count(node)) return 0;
        for (int other : w.m.elementsOf(node)) {
            if (other == id || !mine.count(other) || w.released(other, node)) continue;
            const auto &a = w.m.elements().at(id), &b = w.m.elements().at(other);
            if (a.section == b.section && a.material == b.material && dot(w.out(id, node), w.out(other, node)) < -1 + 1e-9 &&
                dot(w.axes.at(id).z, w.axes.at(other).z) > 1 - 1e-6)
                return other;
        }
        return 0;
    };
    std::vector<Chain> out;
    std::set<int> done;
    for (int id : bars) {
        if (done.count(id)) continue;
        // Até uma ponta e, dela, de volta até a outra.
        int at = id, node = w.m.elements().at(id).start;
        for (int step = next(at, node); step && step != id; step = next(at, node)) at = step, node = w.other(at, node);
        Chain c;
        c.nodes.push_back(node);
        for (int step = at; step && !done.count(step); step = next(step, node)) {
            done.insert(step), c.bars.push_back(step), node = w.other(step, node), c.nodes.push_back(node);
        }
        out.push_back(std::move(c));
    }
    return out;
}

// Pedaços de uma peça maior que a barra comercial: o mais comprido que dá em cada um, com a emenda longe dos nós.
// `taken` diz em que divisões o outro banzo já tem emenda: ali, só se não houver outro jeito.
constexpr double kStub = 0.5;  // ponta mais curta que se solda
std::vector<double> splices(double length, double stock, const std::vector<double>& nodes, const std::function<bool(double)>& taken) {
    std::vector<double> out;
    double from = 0;
    while (length - from > stock + 1e-9) {
        double best = 0;
        for (const bool strict : {true, false}) {
            for (std::size_t i = 0; best <= from && i + 1 < nodes.size(); ++i) {
                const std::size_t k = nodes.size() - 2 - i;  // da última divisão para trás
                const double clear = std::min(0.25, 0.3 * (nodes[k + 1] - nodes[k])), lo = nodes[k] + clear, hi = nodes[k + 1] - clear;
                const double at = std::min({hi, from + stock, length - kStub});
                if (at >= lo && at > from + kStub && !(strict && taken((nodes[k] + nodes[k + 1]) / 2))) best = at;
            }
        }
        if (best <= from) best = std::min(from + stock, length - kStub);  // divisão maior que a barra: não há como evitar
        out.push_back(best = std::floor(best * 1000 + 1e-6) / 1000), from = best;
    }
    return out;
}

struct Raw {  // uma peça antes de numerar
    ShopPiece piece;
    ShopLine line;
    int rank = 0;  // banzo de cima, banzo de baixo, montante, diagonal
};
struct Truss {
    std::vector<int> bars;
    Point3 origin, along;
    std::vector<Raw> raws;
    std::vector<ShopNode> nodes;
    double span = 0, height = 0, mass = 0;
    std::string key;
};

std::string jointKey(const Joint& j) {
    std::ostringstream out;
    out << static_cast<int>(j.kind) << ' ' << j.grade << ' ' << j.size << ' ' << j.rows << ' ' << j.columns << ' ' << j.pitch << ' ' << j.edge << ' ' << j.gauge << ' ' << j.steel << ' ' << j.plate << ' '
        << j.leg << ' ' << j.width << ' ' << j.height << ' ' << j.offset << ' ' << j.electrode << ' ' << j.weld << ' ' << j.webWeld << ' ' << j.anchors << ' ' << j.anchorSize << ' ' << j.embedment << ' ' << j.seat;
    return out.str();
}

Truss build(const Steelwork& w, const std::vector<int>& bars, double stock) {
    const auto& m = w.m;
    Truss t;
    t.bars = bars;
    std::sort(t.bars.begin(), t.bars.end());
    std::vector<int> chords, braces;
    for (int id : t.bars) (joints::trussRole(m, {id}) == 1 ? chords : braces).push_back(id);
    if (chords.empty()) return t;
    // O plano: a horizontal ao longo dele e a vertical.
    const Point3 across = w.axes.at(chords.front()).y;
    Point3 along{std::abs(across.y), std::abs(across.x), 0};
    if (std::abs(dot(along, across)) > 1e-6) along.y = -along.y;
    if (norm(along) < 1e-9) return t;
    along = unit(along);
    if (along.x < -1e-9 || (std::abs(along.x) < 1e-9 && along.y < 0)) along = scaled(along, -1);
    std::set<int> nodes;
    for (int id : t.bars) nodes.insert(m.elements().at(id).start), nodes.insert(m.elements().at(id).end);
    double lo = 1e30, hi = -1e30, low = 1e30, high = -1e30;
    Point3 first;
    for (int n : nodes) {
        const Point3 p = m.point3d(n);
        const double x = dot(p, along);
        if (x < lo) lo = x, first = p;
        hi = std::max(hi, x), low = std::min(low, p.z), high = std::max(high, p.z);
    }
    t.origin = {first.x, first.y, low}, t.along = along, t.span = hi - lo, t.height = high - low;
    const auto flat = [&](Point3 p) { return ShopPoint{dot(minus(p, t.origin), along), p.z - low}; };
    const auto way = [&](Point3 v) { return ShopPoint{dot(v, along), v.z}; };
    const auto line = [&](int id, Point3 a, Point3 b) {
        ShopLine out;
        const auto& p = w.profiles.at(id);
        out.a = flat(a), out.b = flat(b), out.open = way(w.axes.at(id).z);
        out.back = w.centre(id), out.front = p.bf - out.back, out.sheet = p.tw;
        return out;
    };
    const auto piece = [&](const std::vector<int>& of, double length) {
        ShopPiece out;
        out.profile = w.section(of.front()).name, out.material = w.material(of.front());
        out.length = millimetres(length), out.mass = length * w.perMetre(of.front()), out.bars = of;
        return out;
    };

    // Diagonais e montantes: cortados no esquadro, da folga de um banzo à do outro.
    std::map<int, std::array<Point3, 2>> tips;
    // Na chapa de topo de um pilar de aço, a ponta é cortada rente a ela: quanto o canto mais comprido passa do eixo.
    const auto slanted = [&](int id, const Point3& o, const Point3& n) {
        const double c = w.centre(id), f = w.profiles.at(id).bf - c;
        double out = 0;
        for (double s : {-c, f}) out = std::max(out, -s * dot(w.axes.at(id).z, n) / dot(o, n));
        return out;
    };
    const auto angled = [](double cosine) { return std::string("uma ponta a ") + decimal(90 - std::acos(std::clamp(cosine, -1.0, 1.0)) * 180 / std::numbers::pi, 1) + "°"; };
    for (int id : braces) {
        const auto& e = m.elements().at(id);
        Point3 a = sum(m.point3d(e.start), joints::landing(m, id, e.start)), b = sum(m.point3d(e.end), joints::landing(m, id, e.end));
        std::string slant;
        for (int side : {0, 1}) {
            Point3 n;
            const int node = side ? e.end : e.start;
            if (!(joints::plateCut(m, node, id, &n) > 0)) continue;
            const Point3 o = scaled(w.out(id, node), -1);
            (side ? b : a) = sum(side ? b : a, scaled(o, slanted(id, o, n)));
            slant += (slant.empty() ? "" : "; ") + angled(dot(o, n));
        }
        tips[id] = {a, b};
        Raw raw;
        raw.piece = piece({id}, std::floor(norm(minus(b, a)) * 1000 + 1e-3) / 1000), raw.line = line(id, a, b), raw.piece.ends = slant;
        raw.rank = std::abs(w.axes.at(id).x.z) > 1 - 1e-6 ? 2 : 3;
        t.raws.push_back(std::move(raw));
    }
    // Banzos: de fora a fora, passando o suficiente do último nó para receber a barra que chega nele.
    const double middle = t.height / 2;
    std::vector<std::pair<double, double>> cuts;  // divisões que já têm emenda, em x
    auto chains = chainsOf(w, chords);
    std::stable_sort(chains.begin(), chains.end(), [&](const Chain& a, const Chain& b) {  // o de cima primeiro, da esquerda para a direita
        const auto key = [&](const Chain& c) {
            const Point3 p = m.point3d(c.nodes.front()), q = m.point3d(c.nodes.back());
            return std::pair{(p.z + q.z) / 2 - low > middle ? 0 : 1, dot(p, along) + dot(q, along)};
        };
        return key(a) < key(b);
    });
    for (auto& chain : chains) {
        if (dot(minus(m.point3d(chain.nodes.back()), m.point3d(chain.nodes.front())), along) < 0) std::reverse(chain.nodes.begin(), chain.nodes.end()), std::reverse(chain.bars.begin(), chain.bars.end());
        const int id = chain.bars.front();
        const double back = w.centre(id), front = w.profiles.at(id).bf - back;
        const Point3 z = w.axes.at(id).z;
        Point3 ends[2] = {m.point3d(chain.nodes.front()), m.point3d(chain.nodes.back())};
        std::string cut;
        double more[2] = {0, 0};
        bool tight = false;  // entre dois pilares não há folga para arredondar
        for (int side : {0, 1}) {
            const int node = side ? chain.nodes.back() : chain.nodes.front(), bar = side ? chain.bars.back() : chain.bars.front();
            const Point3 o = scaled(w.out(bar, node), -1);  // para fora da peça
            if (Point3 n; const double reach = joints::plateCut(m, node, bar, &n)) {
                more[side] = slanted(bar, o, n) - reach, tight = true;
                if (dot(o, n) < 0.9999) cut += (cut.empty() ? "" : "; ") + angled(dot(o, n));
                continue;
            }
            int peer = 0;
            for (int other : m.elementsOf(node))
                if (other != bar && std::find(chords.begin(), chords.end(), other) != chords.end() && dot(w.out(other, node), o) > 0.5) peer = other;
            if (peer) {
                // Quebra do banzo: as duas peças se encontram na bissetriz.
                const Point3 n = unit(sum(o, w.out(peer, node)));
                const double half = std::acos(std::clamp(dot(n, o), -1.0, 1.0));
                for (double s : {-back, front}) more[side] = std::max(more[side], -s * dot(z, n) / dot(o, n));
                cut += (cut.empty() ? "" : "; ") + std::string("uma ponta a ") + decimal(90 - half * 180 / std::numbers::pi, 1) + "°";
                continue;
            }
            double reach = 0;
            for (int brace : braces) {
                const auto& e = m.elements().at(brace);
                if (e.start != node && e.end != node) continue;
                const Point3 tip = tips.at(brace)[e.start == node ? 0 : 1], u = w.out(brace, node), side3 = w.axes.at(brace).z;
                const double c = w.centre(brace), f = w.profiles.at(brace).bf - c, rise = dot(u, z);
                for (double s : {-c, f}) {
                    const Point3 corner = minus(sum(tip, scaled(side3, s)), m.point3d(node));
                    reach = std::max(reach, dot(corner, o));
                    // Na borda do banzo, por onde a barra sai.
                    if (rise > 0.1) reach = std::max(reach, dot(sum(corner, scaled(u, std::max(0.0, (front - dot(corner, z)) / rise))), o));
                }
            }
            more[side] = reach > 0 ? reach + 0.010 : 0;
        }
        double length = norm(minus(ends[1], ends[0])) + more[0] + more[1];
        if (cut.empty() && !tight) {  // de 5 em 5 mm, com a sobra dividida
            const double whole = std::ceil(length * 200 - 1e-6) / 200;
            more[0] += (whole - length) / 2, more[1] += (whole - length) / 2, length = whole;
        }
        const Point3 dir = unit(minus(ends[1], ends[0])), a = sum(ends[0], scaled(dir, -more[0])), b = sum(ends[1], scaled(dir, more[1]));
        Raw raw;
        raw.piece = piece(chain.bars, length), raw.piece.ends = cut, raw.line = line(id, a, b);
        raw.line.chord = true;
        std::vector<double> marks;
        for (int n : chain.nodes) marks.push_back(dot(minus(m.point3d(n), a), dir));
        const Point3 start = a;
        const auto position = [&](double s) { return dot(minus(sum(start, scaled(dir, s)), t.origin), along); };
        raw.line.joints = splices(length, stock, marks, [&](double s) {
            const double x = position(s);
            return std::any_of(cuts.begin(), cuts.end(), [&](const auto& c) { return x > c.first && x < c.second; });
        });
        for (double at : raw.line.joints)
            for (std::size_t i = 0; i + 1 < marks.size(); ++i)
                if (at > marks[i] && at < marks[i + 1]) cuts.push_back(std::minmax({position(marks[i]), position(marks[i + 1])}));
        if (!raw.line.joints.empty()) {
            int from = 0;
            for (double at : raw.line.joints) raw.piece.segments.push_back(millimetres(at) - from), from = millimetres(at);
            raw.piece.segments.push_back(raw.piece.length - from);
        }
        raw.rank = (raw.line.a.y + raw.line.b.y) / 2 > middle ? 0 : 1;
        t.raws.push_back(std::move(raw));
    }
    for (int n : nodes) {
        ShopNode node;
        node.at = flat(m.point3d(n)), node.node = n;
        for (const auto& [id, j] : m.joints())
            if (j.node == n) node.links.push_back(jointName(j));
        t.nodes.push_back(std::move(node));
    }
    std::sort(t.nodes.begin(), t.nodes.end(), [](const auto& a, const auto& b) { return std::abs(a.at.x - b.at.x) > 1e-6 ? a.at.x < b.at.x : a.at.y < b.at.y; });
    for (const auto& raw : t.raws) t.mass += raw.piece.mass;

    // Duas tesouras são a mesma se tudo coincide, também vista pelo outro lado.
    const auto describe = [&](bool mirrored) {
        std::vector<std::string> parts;
        const auto x = [&](double v) { return millimetres(mirrored ? t.span - v : v); };
        for (const auto& raw : t.raws) {
            std::array<std::pair<int, int>, 2> p{std::pair{x(raw.line.a.x), millimetres(raw.line.a.y)}, std::pair{x(raw.line.b.x), millimetres(raw.line.b.y)}};
            if (p[1] < p[0]) std::swap(p[0], p[1]);
            std::ostringstream out;
            // Dois milímetros de tolerância: a mesma peça não vira duas por causa do arredondamento.
            for (const auto& q : p) out << std::lround(q.first / 2.0) << ' ' << std::lround(q.second / 2.0) << ' ';
            out << raw.piece.profile << '|' << raw.piece.material << '|' << millimetres(raw.line.open.x * (mirrored ? -1 : 1)) / 20 << ' ' << millimetres(raw.line.open.y) / 20;
            parts.push_back(out.str());
        }
        for (const auto& node : t.nodes) {
            std::vector<std::string> links;
            for (const auto& [id, j] : m.joints())
                if (j.node == node.node) links.push_back(jointKey(j));
            std::sort(links.begin(), links.end());
            std::ostringstream out;
            out << 'n' << std::lround(x(node.at.x) / 2.0) << ' ' << std::lround(millimetres(node.at.y) / 2.0);
            for (const auto& l : links) out << '|' << l;
            parts.push_back(out.str());
        }
        std::sort(parts.begin(), parts.end());
        std::string key;
        for (const auto& p : parts) key += p + "\n";
        return key;
    };
    t.key = std::min(describe(false), describe(true));
    return t;
}

// Peças iguais levam o mesmo número.
bool alike(const ShopPiece& a, const ShopPiece& b) {
    return a.profile == b.profile && a.material == b.material && std::abs(a.length - b.length) <= 1 && a.ends == b.ends &&
           a.segments.size() == b.segments.size();
}
}

Shop shopOf(const StructuralModel& m, double stock, const std::set<int>& failing) {
    Shop out;
    const Steelwork w(m);
    if (w.profiles.empty()) return out;
    const auto metres = [](double v) { return decimal(v, 2); };

    // Tesouras: as barras soldadas ligadas entre si no mesmo plano.
    std::vector<int> trussed;
    for (const auto& [id, p] : w.profiles)
        if (joints::inTruss(m, id) && joints::trussRole(m, {id})) trussed.push_back(id);
    std::map<int, int> root;
    for (int id : trussed) root[id] = id;
    const std::function<int(int)> top = [&](int id) { return root.at(id) == id ? id : root[id] = top(root.at(id)); };
    std::map<int, std::vector<int>> at;
    for (int id : trussed) at[m.elements().at(id).start].push_back(id), at[m.elements().at(id).end].push_back(id);
    for (const auto& [node, list] : at)
        for (std::size_t i = 1; i < list.size(); ++i)
            for (std::size_t j = 0; j < i; ++j)
                if (std::abs(dot(w.axes.at(list[i]).y, w.axes.at(list[j]).y)) > 1 - 1e-6 && !(dot(w.out(list[i], node), w.out(list[j], node)) < 0 && joints::plateCut(m, node, list[i]) > 0 && joints::plateCut(m, node, list[j]) > 0)) root[top(list[i])] = top(list[j]);
    std::map<int, std::vector<int>> groups;
    for (int id : trussed) groups[top(id)].push_back(id);
    std::set<int> used;
    int left = 0;
    for (const auto& [key, bars] : groups) {
        auto t = build(w, bars, stock);
        if (t.raws.empty() || std::none_of(t.raws.begin(), t.raws.end(), [](const Raw& r) { return r.line.chord; })) continue;
        used.insert(bars.begin(), bars.end());
        if (std::any_of(bars.begin(), bars.end(), [&](int id) { return failing.count(id) > 0; })) {
            ++left;
            continue;
        }
        const Point3 o = t.origin;
        const std::string place = std::abs(t.along.x) > 1 - kFlat ? "Y = " + metres(o.y) : std::abs(t.along.y) > 1 - kFlat ? "X = " + metres(o.x) : "X = " + metres(o.x) + ", Y = " + metres(o.y);
        const auto same = std::find_if(out.trusses.begin(), out.trusses.end(), [&](const ShopTruss& s) { return s.mark == t.key; });
        if (same != out.trusses.end()) {
            ++same->count, same->places.push_back(place), same->bars.push_back(t.bars);
            continue;
        }
        ShopTruss s;
        s.mark = t.key;  // provisório
        s.count = 1, s.places = {place}, s.bars = {t.bars}, s.nodes = t.nodes, s.span = t.span, s.height = t.height, s.mass = t.mass;
        std::stable_sort(t.raws.begin(), t.raws.end(), [](const Raw& a, const Raw& b) {
            if (a.rank != b.rank) return a.rank < b.rank;
            return a.piece.length != b.piece.length && a.rank ? a.piece.length > b.piece.length : a.line.a.x + a.line.b.x < b.line.a.x + b.line.b.x;
        });
        for (auto& raw : t.raws) {
            auto found = std::find_if(s.pieces.begin(), s.pieces.end(), [&](const ShopPiece& p) { return alike(p, raw.piece); });
            if (found == s.pieces.end()) {
                s.pieces.push_back(raw.piece), found = s.pieces.end() - 1;
                found->mark = std::to_string(s.pieces.size());
            } else found->bars.insert(found->bars.end(), raw.piece.bars.begin(), raw.piece.bars.end());
            ++found->each;
            raw.line.piece = static_cast<int>(found - s.pieces.begin());
            s.lines.push_back(raw.line);
        }
        out.trusses.push_back(std::move(s));
    }
    for (std::size_t i = 0; i < out.trusses.size(); ++i) {
        auto& t = out.trusses[i];
        t.mark = "TS" + std::to_string(i + 1);
        for (auto& p : t.pieces) p.total = p.each * t.count;
    }
    if (left) out.notes.push_back(std::to_string(left) + (left == 1 ? " tesoura ficou de fora porque tem barra que não passa." : " tesouras ficaram de fora porque têm barra que não passa."));

    // As outras barras de aço.
    struct Kind {
        std::string prefix;
        std::vector<int> bars;
    };
    std::vector<Kind> kinds{{"TE", {}}, {"MF", {}}, {"CV", {}}, {"BR", {}}, {"LO", {}}, {"CR", {}}, {"ES", {}}};
    int skipped = 0;
    for (const auto& [id, p] : w.profiles) {
        if (used.count(id)) continue;
        if (failing.count(id)) {
            ++skipped;
            continue;
        }
        const auto& e = m.elements().at(id);
        // Mão-francesa: do nó da tesoura à terça.
        const auto touches = [&](int node, auto&& test) {
            const auto list = m.elementsOf(node);
            return std::any_of(list.begin(), list.end(), [&](int o) { return o != id && test(o); });
        };
        const auto truss = [&](int o) { return used.count(o) > 0; };
        const auto purlin = [&](int o) { return !used.count(o) && joints::isPurlin(m, o); };
        const bool knee = p.family == Family::Angle && !e.steel.tie && ((touches(e.start, truss) && touches(e.end, purlin) && !touches(e.end, truss)) || (touches(e.end, truss) && touches(e.start, purlin) && !touches(e.start, truss)));
        if (joints::isGirt(m, id) || joints::hungBy(m, id)) {
            kinds[joints::isGirt(m, id) ? 4 : 5].bars.push_back(id);
            continue;
        }
        // Escora: perfil de terça que acaba na alma de um pilar, sem telha.
        if (sections::isFolded(w.section(id).shape) && !e.steel.sheeted && m.level(id) && !joints::isPurlin(m, id) && (joints::purlinCut(m, e.start, id) > 0 || joints::purlinCut(m, e.end, id) > 0)) {
            kinds[6].bars.push_back(id);
            continue;
        }
        kinds[joints::isPurlin(m, id) || (e.steel.sheeted && sections::isFolded(w.section(id).shape)) ? 0 : knee ? 1 : e.steel.tie ? 2 : 3].bars.push_back(id);
    }
    if (skipped) out.notes.push_back(std::to_string(skipped) + (skipped == 1 ? " barra solta que não passa ficou de fora." : " barras soltas que não passam ficaram de fora."));
    bool between = false;
    for (std::size_t k = 0; k < kinds.size(); ++k) {
        std::vector<ShopPiece> made;
        // Vigas comuns param em cada nó: o que as une é uma ligação. O pilar segue inteiro pelos nós em que só chega quem se prende nele.
        std::vector<Chain> chains;
        if (k == 3 || k == 5) {
            std::vector<int> standing;
            for (int id : kinds[k].bars)
                if (k == 3 && m.vertical(id)) standing.push_back(id);
                else chains.push_back({{id}, {m.elements().at(id).start, m.elements().at(id).end}});
            for (auto& c : chainsOf(w, standing)) chains.push_back(std::move(c));
        } else chains = chainsOf(w, kinds[k].bars);
        for (const auto& c : chains) {
            const int first = c.bars.front(), last = c.bars.back();
            Point3 a = m.point3d(c.nodes.front()), b = m.point3d(c.nodes.back());
            if (k == 1) a = sum(a, joints::landing(m, first, c.nodes.front())), b = sum(b, joints::landing(m, last, c.nodes.back()));
            double length = norm(minus(b, a));
            if (k == 0 || k == 4 || k == 6) length -= joints::purlinCut(m, c.nodes.front(), first) + joints::purlinCut(m, c.nodes.back(), last);
            else if (k == 3 && m.vertical(first)) length -= joints::seatDrop(m, m.point3d(c.nodes.front()).z > m.point3d(c.nodes.back()).z ? c.nodes.front() : c.nodes.back()), between = true;
            else between = true;
            ShopPiece p;
            p.profile = w.section(first).name, p.material = w.material(first), p.length = millimetres(length);
            p.mass = length * w.perMetre(first), p.bars = c.bars, p.each = 1;
            const auto found = std::find_if(made.begin(), made.end(), [&](const ShopPiece& q) { return alike(p, q); });
            if (found == made.end()) made.push_back(p);
            else ++found->each, found->bars.insert(found->bars.end(), p.bars.begin(), p.bars.end());
        }
        std::stable_sort(made.begin(), made.end(), [](const auto& a, const auto& b) { return a.profile != b.profile ? a.profile < b.profile : a.length > b.length; });
        for (std::size_t i = 0; i < made.size(); ++i) made[i].mark = kinds[k].prefix + std::to_string(i + 1), made[i].total = made[i].each, out.loose.push_back(std::move(made[i]));
    }
    if (between) out.notes.push_back("Mãos-francesas, contraventos, correntes e barras comuns: o comprimento é de nó a nó. Desconte o recuo da ligação de cada ponta.");

    // Quanto comprar: por perfil e aço.
    const int common = millimetres(stock), longer = std::max(common, millimetres(kLongStock));
    struct Heap {
        std::map<int, ShopCut::Line, std::greater<int>> lines;
        double perMetre = 0;
    };
    std::map<std::tuple<std::string, std::string, int>, Heap> heaps;
    int special = 0;
    const auto rolled = [&](int bar) { const auto& p = w.profiles.at(bar); return p.family == Family::I || (p.family == Family::Channel && w.section(bar).shape == "u"); };
    const auto store = [&](const ShopPiece& p, const std::string& mark) {
        const double per = w.perMetre(p.bars.front());
        const auto lengths = p.segments.empty() ? std::vector<int>{p.length} : p.segments;
        for (const int length : lengths) {
            if (length > longer) {
                special += p.total;
                continue;
            }
            auto& heap = heaps[{p.profile, p.material, rolled(p.bars.front()) || length > common ? longer : common}];
            heap.perMetre = per;
            auto& line = heap.lines[length];
            line.length = length, line.quantity += p.total;
            if (std::find(line.marks.begin(), line.marks.end(), mark) == line.marks.end()) line.marks.push_back(mark);
        }
    };
    for (const auto& t : out.trusses)
        for (const auto& p : t.pieces) store(p, t.mark + "-" + p.mark);
    for (const auto& p : out.loose) store(p, p.mark);
    for (auto& [key, heap] : heaps) {
        ShopCut cut;
        std::tie(cut.profile, cut.material, cut.stock) = key;
        std::vector<concrete::Cut> list;
        for (auto& [length, line] : heap.lines) {
            // Cada peça gasta também a serra; na última da barra, ela cai na sobra.
            list.push_back({length + kSaw, line.quantity});
            cut.net += line.quantity * length / 1000.0 * heap.perMetre;
            cut.lines.push_back(std::move(line));
        }
        cut.plan = concrete::planCuts(list, cut.stock + kSaw);
        cut.plan.stock = cut.stock;
        for (auto& pattern : cut.plan.patterns) {
            for (auto& c : pattern.cuts) c.length -= kSaw;
        }
        cut.bought = cut.plan.bars * cut.stock / 1000.0 * heap.perMetre;
        out.cuts.push_back(std::move(cut));
    }
    if (special) out.notes.push_back(std::to_string(special) + " peça(s) são maiores que 12 m e ficaram fora do plano de corte: precisam de emenda projetada.");
    if (std::any_of(out.trusses.begin(), out.trusses.end(), [](const auto& t) { return std::any_of(t.pieces.begin(), t.pieces.end(), [](const auto& p) { return !p.segments.empty(); }); }))
        out.notes.push_back("Emendas dos banzos: solda de topo com penetração total em toda a seção, fora dos nós. Feita assim, ela resiste como o perfil; o programa não a calcula. Prenda as duas partes alinhadas antes de soldar.");
    return out;
}
}
