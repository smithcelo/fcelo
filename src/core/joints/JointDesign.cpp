#include "core/joints/JointDesign.h"

#include "core/sections/Folded.h"
#include "core/sections/Shapes.h"
#include "core/steel/Bracing.h"
#include "core/steel/Catalog.h"
#include "core/steel/ColdFormed.h"
#include "core/materials/Material.h"
#include "core/solver/Spatial.h"
#include "core/steel/Member.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <numbers>
#include <set>

namespace viga::joints {
namespace {
using metal::Family;
using metal::kGammaRupture;
using metal::kGammaYield;
using metal::kModulus;
using metal::Profile;
using model::Joint;
using model::JointKind;
using model::Point3;
using model::StructuralModel;

constexpr double kGap = 0.012;          // folga entre a ponta da viga e o apoio
constexpr double kLeast = 45e3;         // força mínima de cálculo
constexpr double kGrout = 0.025;        // argamassa sob a placa
constexpr double kGirtGap = 0.030;      // da chapa do pilar à longarina: cabe a porca do chumbador
constexpr double kConcrete = 1.4 * 1.4; // γc γn do concreto sob a placa
constexpr double kLevel = 0.010;        // quanto a chapa deitada no topo do pilar fica acima do nó
constexpr double kFriction = 0.7 * 0.55;

Point3 minus(const Point3& a, const Point3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
double dot(const Point3& a, const Point3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Point3 cross(const Point3& a, const Point3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
Point3 times(const Point3& a, double k) { return {a.x * k, a.y * k, a.z * k}; }
Point3 plus(const Point3& a, const Point3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }

// Nas tentativas da sugestão ninguém lê os textos: escrever os números custava mais do que várias das contas.
thread_local bool tSilent = false;
struct Silent {
    bool before = tSilent;
    explicit Silent(bool on) { tSilent = on; }
    ~Silent() { tSilent = before; }
};
std::string written(double v, int places) {
    char text[64];
    std::snprintf(text, sizeof text, "%.*f", places, v);
    std::string out = text;
    std::replace(out.begin(), out.end(), '.', ',');
    return out;
}
std::string decimal(double v, int places) { return tSilent ? std::string() : written(v, places); }
std::string millimetres(double v) {
    const auto text = decimal(v * 1000, 1);
    return text.ends_with(",0") ? text.substr(0, text.size() - 2) : text;
}
std::string mm(double v) { return tSilent ? std::string() : millimetres(v) + " mm"; }
std::string kn(double v) { return tSilent ? std::string() : decimal(v / 1000, 1) + " kN"; }

// Barra que chega ao nó, com o que o cálculo precisa dela.
struct Bar {
    int id = 0;
    Profile p;
    double fy = 0, fu = 0, k = 0;   // k: da face da mesa ao fim do raio (ou da solda)
    std::string name, section;
    Point3 out;                      // do nó para dentro da barra
    solver::LocalAxes axes;
    bool ends = false;               // o eixo dela termina no nó
    Web web() const { return {p.d, p.tw, p.tf, k, p.flat, fy}; }
};

bool barOf(const StructuralModel& m, int id, int node, Bar& out, bool folded = false) {
    if (!m.elements().count(id) || !metal::isSteel(m, id)) return false;
    const auto& e = m.elements().at(id);
    const auto& section = m.sections().at(e.section);
    const auto p = metal::profileOf(section);
    if (!p || (p->family == Family::Folded) != folded) return false;  // a chapa dobrada só tem o suporte de terça
    auto steel = metal::steelOf(m.materials().at(e.material).strengthTension);
    if (folded) steel.fu = std::min(steel.fu, 430e6);
    out.id = id, out.p = *p, out.fy = steel.fy, out.fu = steel.fu;
    out.k = section.shape == "w" ? p->tf + section.dimensions[4] : p->tf + (p->family == Family::I ? 0.006 : 0);
    out.name = m.elementName(id), out.section = section.name;
    out.axes = solver::localAxes(m, id);
    out.out = e.start == node ? out.axes.x : times(out.axes.x, -1);
    return true;
}

// O que se tira de cada combinação, sempre o pior.
class Sheet {
public:
    explicit Sheet(JointDesign& to) : to_(to) {}
    void check(const std::string& name, double demand, double capacity, const std::string& where = {}, Check::Unit unit = Check::Unit::Force) {
        demand = std::abs(demand);
        if (!(demand <= 1e12)) demand = 1e12;  // furos que comem a chapa toda: não há resistência
        if (demand < 1e-9) return;
        const double ratio = capacity > 0 ? demand / capacity : 1e9;
        for (auto& c : to_.checks)
            if (c.name == name) {
                if (ratio > c.ratio) c = {name, demand, capacity, unit, ratio, where};
                return;
            }
        to_.checks.push_back({name, demand, capacity, unit, ratio, where});
    }
    // Medida mínima ou máxima: entra só se não atender.
    void size(const std::string& name, double value, double limit, bool atLeast) {
        if (atLeast ? value >= limit - 1e-6 : value <= limit + 1e-6) return;
        const std::string text = name + ": " + mm(value) + (atLeast ? ", e o mínimo é " : ", e o máximo é ") + mm(limit) + ".";
        if (std::find(to_.failures.begin(), to_.failures.end(), text) == to_.failures.end()) to_.failures.push_back(text);
    }
    void fact(const std::string& name, const std::string& value) { if (!tSilent) to_.facts.push_back({name, value}); }
    void close() {
        std::stable_sort(to_.checks.begin(), to_.checks.end(), [](const Check& a, const Check& b) { return a.ratio > b.ratio; });
        if (!to_.checks.empty()) to_.ratio = to_.checks.front().ratio;
        for (const auto& c : to_.checks)
            if (!c.ok()) to_.failures.push_back(c.name + ": " + (c.ratio > 100 ? "muito acima do limite" : "usa " + decimal(c.ratio * 100, 0) + "% do que resiste") + ".");
        for (const auto& p : to_.parts) to_.mass += p.mass;
    }

private:
    JointDesign& to_;
};

struct Fastener {
    BoltGrade grade;
    double d = 0, shear = 0, pull = 0;
    std::string text;
};
Fastener fastenerOf(const Joint& j) {
    const auto& g = boltGrades()[static_cast<std::size_t>(j.grade)];
    const auto& s = boltSizes()[static_cast<std::size_t>(j.size)];
    return {g, s.diameter, boltShear(g, s.diameter), boltTension(g, s.diameter), s.name + " " + g.name};
}

double plateMass(double a, double b, double t) { return 7850 * a * b * t; }
std::string plateName(double a, double b, double t) { return tSilent ? std::string() : "Chapa " + millimetres(t) + " × " + millimetres(std::round(a * 1000) / 1000) + " × " + millimetres(std::round(b * 1000) / 1000); }

// Sistema no espaço de uma ligação de ponta de viga: x sai do apoio, y é a altura e z a largura dela.
struct Frame {
    Point3 at, x, y, z;
    Point3 point(double a, double b, double c) const { return plus(at, plus(times(x, a), plus(times(y, b), times(z, c)))); }
    void box(std::vector<Block>& to, double x0, double x1, double y0, double y1, double z0, double z1) const {
        to.push_back({{point(x0, y0, z0), point(x1, y0, z0), point(x1, y1, z0), point(x0, y1, z0)}, times(z, z1 - z0)});
    }
    // Cabeça sextavada; axis: 0 = x, 1 = y, 2 = z.
    void bolt(std::vector<Block>& to, double a, double b, double c, double d, int axis, double from, double until) const {
        Block block;
        const double r = 0.87 * d;
        for (int i = 0; i < 6; ++i) {
            const double u = r * std::cos(i * std::numbers::pi / 3), v = r * std::sin(i * std::numbers::pi / 3);
            block.outline.push_back(axis == 0 ? point(from, b + u, c + v) : axis == 1 ? point(a + u, from, c + v) : point(a + u, b + v, from));
        }
        block.depth = times(axis == 0 ? x : axis == 1 ? y : z, until - from);
        to.push_back(std::move(block));
    }
};

View::Line rectangle(View::Ink ink, double x0, double x1, double y0, double y1) { return {ink, {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}, true}; }
View::Line stroke(View::Ink ink, Spot a, Spot b) { return {ink, {a, b}, false}; }

// Texto da cota entre n parafusos: "2 × 75", ou só "75" quando há um espaço.
std::string pitches(int n, double pitch) { return (n > 2 ? std::to_string(n - 1) + " × " : std::string()) + millimetres(pitch); }

// Contorno de um I em corte, com o centro em (x, y): altura na vertical (ou deitado).
void profileCut(View& v, const Profile& p, double x, double y, bool lying, View::Ink ink = View::Ink::Profile) {
    std::vector<Spot> points;
    const double h = p.d / 2, b = p.bf / 2, w = p.tw / 2, f = h - p.tf;
    if (p.family == Family::I) points = {{-b, -h}, {b, -h}, {b, -f}, {w, -f}, {w, f}, {b, f}, {b, h}, {-b, h}, {-b, f}, {-w, f}, {-w, -f}, {-b, -f}};
    else if (p.family == Family::Channel) points = {{-b, -h}, {b, -h}, {b, -f}, {-b + p.tw, -f}, {-b + p.tw, f}, {b, f}, {b, h}, {-b, h}};
    else points = {{-b, -h}, {b, -h}, {b, h}, {-b, h}};
    for (auto& q : points) q = lying ? Spot{x + q.y, y + q.x} : Spot{x + q.x, y + q.y};
    v.lines.push_back({ink, points, true});
    if (p.family == Family::Box || p.family == Family::Pipe) {
        const double t = p.tw;
        v.lines.push_back(lying ? rectangle(ink, x - h + t, x + h - t, y - b + t, y + b - t) : rectangle(ink, x - b + t, x + b - t, y - h + t, y + h - t));
    }
}

// Onde a barra encosta.
struct Support {
    enum class Face { Flange, Web, None } face = Face::None;
    Bar bar;
    bool column = false;   // de pé; se não, viga
    bool ends = false;     // o pilar acaba no nó
    double thickness = 0;  // da parede em que a ligação se prende
    double reach = 0;      // do nó até a face
};

std::vector<int> steelAt(const StructuralModel& m, int node) {
    std::vector<int> out;
    for (int id : m.elementsOf(node))
        if (metal::isSteel(m, id)) out.push_back(id);
    return out;
}

// Barra do outro lado do nó, na mesma linha.
int oppositeOf(const StructuralModel& m, const Bar& bar, int node) {
    for (int id : steelAt(m, node)) {
        if (id == bar.id) continue;
        Bar other;
        if (barOf(m, id, node, other) && dot(other.out, bar.out) < -0.999) return id;
    }
    return 0;
}

Support supportOf(const StructuralModel& m, const Bar& bar, int node) {
    Support best;
    double most = -1;
    std::map<int, int> passing;
    for (int id : steelAt(m, node)) {
        if (id == bar.id) continue;
        Bar other;
        if (!barOf(m, id, node, other) || std::abs(dot(other.out, bar.out)) > 0.95 || other.p.family == Family::Angle) continue;
        const bool upright = std::abs(other.axes.x.z) > 0.7;
        // A terça rotulada que chega ao nó, ou uma viga bem mais baixa, não é apoio.
        const auto& e = m.elements().at(id);
        if (!upright && (((e.start == node ? e.releaseStart : e.releaseEnd) & model::kReleaseMoment) || other.p.d < 0.6 * bar.p.d)) continue;
        const double flange = std::abs(dot(bar.out, other.axes.y)), web = std::abs(dot(bar.out, other.axes.z));
        // O pilar vem antes; entre vigas, a que passa pelo nó.
        const double rank = (upright ? 100 : 0) + (oppositeOf(m, other, node) ? 10 : 0) + other.p.d;
        if (rank <= most || std::max(flange, web) < 0.7) continue;
        most = rank;
        best.bar = other, best.column = upright, best.ends = !oppositeOf(m, other, node);
        const bool closed = other.p.family == Family::Box || other.p.family == Family::Pipe;
        best.face = flange >= web ? Support::Face::Flange : closed ? Support::Face::Flange : Support::Face::Web;
        best.thickness = best.face == Support::Face::Flange ? other.p.tf : other.p.tw;
        best.reach = best.face == Support::Face::Web ? other.p.tw / 2 : flange >= web ? other.p.d / 2 : other.p.bf / 2;
    }
    return best;
}

struct Shear {
    double demand = 0;
    std::string where;
};

// Recorte na ponta da viga que se apoia noutra, com as mesas de cima no mesmo nível.
struct Cope {
    double top = 0, bottom = 0, length = 0;
    explicit operator bool() const { return top > 0 || bottom > 0; }
};
Cope copeOf(const Bar& beam, const Support& s) {
    Cope out;
    if (s.column || s.face != Support::Face::Web) return out;
    out.length = std::ceil(((s.bar.p.bf - s.bar.p.tw) / 2 + 0.010 - kGap) * 200) / 200;
    out.top = std::ceil((s.bar.k + 0.005) * 200) / 200;
    // A mesa de baixo da que se apoia não pode bater na de baixo da que recebe.
    const double below = beam.p.d - (s.bar.p.d - s.bar.k - 0.005);
    if (below > 0) out.bottom = std::ceil(below * 200) / 200;
    return out;
}

void outlineBeam(View& v, const Bar& beam, double from, double until, const Cope& cope) {
    const double h = beam.p.d / 2, tf = beam.p.tf, c = cope ? cope.length : 0;
    std::vector<Spot> points{{until, -h}, {from + (cope.bottom > 0 ? c : 0), -h}};
    if (cope.bottom > 0) points.push_back({from + c, -h + cope.bottom}), points.push_back({from, -h + cope.bottom});
    if (cope.top > 0) points.push_back({from, h - cope.top}), points.push_back({from + c, h - cope.top});
    points.push_back({from + (cope.top > 0 ? c : 0), h}), points.push_back({until, h});
    v.lines.push_back({View::Ink::Profile, points, false});
    v.lines.push_back(stroke(View::Ink::Profile, {from + (cope.top > 0 ? c : 0), h - tf}, {until, h - tf}));
    v.lines.push_back(stroke(View::Ink::Profile, {from + (cope.bottom > 0 ? c : 0), -h + tf}, {until, -h + tf}));
}

// Mesa ou alma do apoio, vista de lado, com a face em x = 0.
void outlineSupport(View& v, const Support& s, double low, double high) {
    const auto& p = s.bar.p;
    using Ink = View::Ink;
    if (!s.column && s.face == Support::Face::Web) {  // viga em corte, com o topo no nível da outra
        profileCut(v, p, -p.tw / 2, high - p.d / 2, false);
        return;
    }
    const double far = s.face == Support::Face::Web ? -(p.tw + 0.10) : -p.d;
    v.lines.push_back(stroke(Ink::Profile, {0, low}, {0, high}));
    v.lines.push_back(stroke(Ink::Profile, {-s.thickness, low}, {-s.thickness, high}));
    if (s.face == Support::Face::Flange) v.lines.push_back(stroke(Ink::Profile, {far, low}, {far, high})), v.lines.push_back(stroke(Ink::Profile, {far + p.tf, low}, {far + p.tf, high}));
}

void welds(Sheet& sheet, const char* name, double leg, double thinnest, double edge) {
    sheet.size(std::string("Solda ") + name + ", perna", leg, minimumLeg(thinnest), true);
    sheet.size(std::string("Solda ") + name + ", perna", leg, maximumLeg(edge), false);
}

void spacing(Sheet& sheet, const Joint& j, const Fastener& f, double thinnest, bool several) {
    if (several) {
        sheet.size("Distância entre parafusos", j.pitch, minimumPitch(f.d), true);
        sheet.size("Distância entre parafusos", j.pitch, std::min(24 * thinnest, 0.300), false);
    }
    sheet.size("Distância do parafuso à borda", j.edge, minimumEdge(f.d), true);
    sheet.size("Distância do parafuso à borda", j.edge, std::min(12 * thinnest, 0.150), false);
}

std::string supportText(const Support& s) {
    return s.bar.name + (s.column ? (s.face == Support::Face::Flange ? " (mesa do pilar)" : " (alma do pilar)") : s.face == Support::Face::Web ? " (alma da viga)" : " (mesa da viga)");
}

// ------------------------------------------------------------------ viga pela alma
void designWeb(const StructuralModel& m, const Joint& j, const Ends& ends, JointDesign& out, Sheet& sheet) {
    Bar beam;
    if (!barOf(m, j.bar, j.node, beam)) return out.errors.push_back("A barra não é de aço ou tem um perfil que esta ligação não atende. Terça de chapa dobrada usa o suporte de terça."), void();
    const auto s = supportOf(m, beam, j.node);
    if (s.face == Support::Face::None) return out.errors.push_back("Não há outra barra de aço neste nó em que esta se apoie."), void();
    if (beam.p.family != Family::I && beam.p.family != Family::Channel) return out.errors.push_back("A ligação pela alma serve para perfis I, H, W e U."), void();
    out.place = beam.name + " em " + supportText(s), out.bars = {beam.id, s.bar.id};
    const bool cleats = j.kind == JointKind::Cleats;
    const auto f = fastenerOf(j);
    const auto plate = plateSteels()[static_cast<std::size_t>(j.steel)];
    const int n = j.rows, c = j.columns, sides = cleats ? 2 : 1;
    const double h = 2 * j.edge + (n - 1) * j.pitch, dh = hole(f.d), dn = netHole(f.d);
    const double first = cleats ? std::max(j.leg - j.edge - (c - 1) * j.pitch, kGap + minimumEdge(f.d)) : kGap + j.edge;  // da face do apoio à primeira coluna
    const double wide = cleats ? j.leg : first + (c - 1) * j.pitch + j.edge;
    const double arm = first + (c - 1) * j.pitch / 2, end = first - kGap;  // end: do furo à ponta da viga
    const auto cope = copeOf(beam, s);
    const double usable = cope ? beam.p.d - std::max(cope.top, beam.k) - std::max(cope.bottom, beam.k) : beam.p.d - 2 * beam.k;
    const double tw = beam.p.tw, clear = std::min({j.pitch - dh, j.edge - dh / 2, end - dh / 2});

    // Medidas.
    spacing(sheet, j, f, std::min(j.plate, tw), n > 1 || c > 1);
    sheet.size("Distância do parafuso à ponta da viga", end, minimumEdge(f.d), true);
    sheet.size("Altura da chapa ou cantoneira", h, usable, false);
    if (h < 0.5 * beam.p.flat - 1e-6) out.failures.push_back("A chapa ou cantoneira tem " + mm(h) + " de altura; use pelo menos metade da alma (" + mm(beam.p.flat / 2) + ") para a viga não girar em torno do eixo dela.");
    if (n < 2) out.failures.push_back("Use pelo menos 2 fileiras de parafusos.");
    if (cleats && c > 1 && j.leg - j.edge - j.pitch < kGap + minimumEdge(f.d)) out.failures.push_back("As duas colunas de parafusos não cabem na aba da cantoneira: use aba maior.");
    if (cleats && s.face == Support::Face::Flange && s.column && 2 * j.leg + tw > s.bar.p.bf + 1e-6) out.failures.push_back("As cantoneiras (" + mm(2 * j.leg + tw) + ") são mais largas que a mesa do pilar (" + mm(s.bar.p.bf) + ").");
    if (s.face == Support::Face::Web && s.column) {
        if (cleats && 2 * j.leg + tw > s.bar.p.flat + 1e-6) out.failures.push_back("As cantoneiras não cabem entre as mesas do pilar.");
        if (beam.p.bf > s.bar.p.flat) out.failures.push_back("A mesa da viga (" + mm(beam.p.bf) + ") não cabe entre as mesas do pilar (" + mm(s.bar.p.flat) + ").");
    }
    if (!cleats) {
        sheet.size("Espessura da chapa, para a ligação poder girar", j.plate, f.d / 2 + 0.0016, false);
        welds(sheet, "da chapa no apoio", j.weld, std::min(j.plate, s.thickness), 1);
        sheet.size("Solda da chapa no apoio, perna", j.weld, 0.625 * j.plate, true);
    }
    if (cope.length > 2 * beam.p.d || std::max(cope.top, cope.bottom) > beam.p.d / 2) out.failures.push_back("O recorte na ponta da viga é grande demais para as expressões usadas: reforce a alma ou baixe a viga.");

    std::vector<Spot> bolts;
    for (int i = 0; i < n; ++i)
        for (int k = 0; k < c; ++k) bolts.push_back({k * j.pitch, i * j.pitch});
    double sum = 0;  // Σy², para a tração nos parafusos do apoio
    for (int i = 0; i < n; ++i) sum += std::pow((i - (n - 1) / 2.0) * j.pitch, 2);
    // Do outro lado da mesma alma ou mesa fina pode haver outra viga.
    const int other = s.face == Support::Face::Web ? oppositeOf(m, beam, j.node) : 0;
    const auto& mine = ends.at(beam.id, j.node);
    const auto& theirs = ends.at(other, j.node);
    const double fw = electrode(j.electrode);
    double moment = 0, weak = 0, most = 0;
    for (std::size_t i = 0; i < mine.size(); ++i) {
        const auto& e = mine[i];
        const double v = std::max(std::abs(e.vy), j.minimum ? kLeast : 0), a = std::abs(e.n);
        moment = std::max(moment, std::abs(e.mz)), weak = std::max(weak, std::abs(e.my)), most = std::max(most, v);
        const auto& where = e.name;
        const double worst = groupForce(bolts, a, v, v * arm);
        sheet.check("Parafusos na alma da viga, corte", worst, (cleats ? 2 : 1) * f.shear, where);
        sheet.check("Alma da viga, pressão dos parafusos", worst, bearing(tw, beam.fu, f.d, clear), where);
        sheet.check(cleats ? "Cantoneiras, pressão dos parafusos" : "Chapa, pressão dos parafusos", worst, sides * bearing(j.plate, plate.fu, f.d, std::min(j.pitch - dh, j.edge - dh / 2)), where);
        const double gross = h * j.plate * sides, net = (h - n * dn) * j.plate * sides;
        const char* what = cleats ? "Cantoneiras" : "Chapa";
        sheet.check(std::string(what) + ", escoamento por corte", v, shearYield(gross, plate.fy), where);
        sheet.check(std::string(what) + ", ruptura por corte", v, shearRupture(net, plate.fu), where);
        const double gv = (h - j.edge) * j.plate * sides, nv = gv - (n - 0.5) * dn * j.plate * sides, nt = (j.edge + (c - 1) * j.pitch - (c - 0.5) * dn) * j.plate * sides;
        sheet.check(std::string(what) + ", rasgamento", v, blockShear(gv, nv, nt, c > 1 ? 0.5 : 1, plate.fy, plate.fu), where);
        // Flexão até a coluna de parafusos, com o corte.
        const double plastic = sides * j.plate * h * h / 4 * plate.fy / kGammaYield;
        double holes = 0;
        for (int r = 0; r < n; ++r) holes += dn * std::abs((r - (n - 1) / 2.0) * j.pitch);
        if (n % 2) holes += dn * dn / 4;
        const double ruptured = sides * j.plate * std::max(h * h / 4 - holes, 0.0) * plate.fu / kGammaRupture;
        const double bent = v * arm / std::min(plastic, ruptured), cut = v / shearYield(gross, plate.fy), axial = a / tensionYield(gross, plate.fy);
        sheet.check(std::string(what) + ", flexão com corte", std::hypot(bent + axial, cut), 1, where, Check::Unit::Plain);
        if (a > 1) {
            sheet.check("Alma da viga, arrancamento pela força normal", a, blockShear(2 * (end + (c - 1) * j.pitch) * tw, 2 * (end + (c - 1) * j.pitch - (c - 0.5) * dn) * tw, ((n - 1) * j.pitch - (n - 1) * dn) * tw, 1, beam.fy, beam.fu), where);
            sheet.check(std::string(what) + ", arrancamento pela força normal", a, blockShear(2 * (j.edge + (c - 1) * j.pitch) * j.plate * sides, 2 * (j.edge + (c - 1) * j.pitch - (c - 0.5) * dn) * j.plate * sides, ((n - 1) * j.pitch - (n - 1) * dn) * j.plate * sides, 1, plate.fy, plate.fu), where);
        }
        if (cope) {
            const double left = beam.p.d - cope.top - cope.bottom, reach = cope.length + kGap;
            sheet.check("Viga recortada, escoamento por corte", v, shearYield(left * tw, beam.fy), where);
            const double from = beam.p.d / 2 - cope.top - ((n - 1) * j.pitch / 2);  // do recorte ao primeiro furo
            const double wgv = (from + (n - 1) * j.pitch) * tw;
            if (cope.top > 0) sheet.check("Viga recortada, rasgamento da alma", v, blockShear(wgv, wgv - (n - 0.5) * dn * tw, (end + (c - 1) * j.pitch - (c - 0.5) * dn) * tw, c > 1 ? 0.5 : 1, beam.fy, beam.fu), where);
            // Módulo do que sobra: um T (recorte só em cima) ou a alma sozinha.
            double modulus = tw * left * left / 6, limit = beam.fy;
            if (cope.bottom <= 0) {
                const double flange = beam.p.bf * beam.p.tf, stem = (left - beam.p.tf) * tw, y = (flange * beam.p.tf / 2 + stem * (beam.p.tf + (left - beam.p.tf) / 2)) / (flange + stem);
                const double inertia = beam.p.bf * std::pow(beam.p.tf, 3) / 12 + flange * std::pow(y - beam.p.tf / 2, 2) + tw * std::pow(left - beam.p.tf, 3) / 12 + stem * std::pow(beam.p.tf + (left - beam.p.tf) / 2 - y, 2);
                modulus = inertia / (left - y);
                const double ratio = cope.length / left, plateFactor = ratio <= 1 ? 2.2 * std::pow(1 / ratio, 1.65) : 2.2 / ratio, adjust = cope.length / beam.p.d <= 1 ? 2 * cope.length / beam.p.d : 1 + cope.length / beam.p.d;
                limit = std::min(limit, 0.904 * kModulus * std::pow(tw / left, 2) * adjust * plateFactor);
            }
            sheet.check("Viga recortada, flexão", v * reach, modulus * limit / kGammaYield, where, Check::Unit::Moment);
        }
        // No apoio.
        const double joined = v + (other && i < theirs.size() ? std::max(std::abs(theirs[i].vy), j.minimum ? kLeast : 0) : 0);
        if (cleats) {
            const double each = v / (2 * n), pull = (sum > 0 ? v * arm * (n - 1) / 2 * j.pitch / (2 * sum) : 1e30) + (e.n > 0 ? e.n / (2 * n) : 0);
            sheet.check("Parafusos no apoio, corte", each, f.shear, where);
            sheet.check("Parafusos no apoio, tração", pull, f.pull, where);
            sheet.check("Parafusos no apoio, corte com tração", std::pow(each / f.shear, 2) + std::pow(pull / f.pull, 2), 1, where, Check::Unit::Plain);
            const auto lever = prying(pull, f.pull, j.leg - j.edge - j.plate, j.edge, std::min(j.pitch, h / n), f.d, plate.fu);
            sheet.check("Cantoneira no apoio, espessura com alavanca", lever.needed, j.plate, where, Check::Unit::Length);
            sheet.check("Apoio, pressão dos parafusos", joined / (2 * n), bearing(s.thickness, s.bar.fu, f.d, j.pitch - dh), where);
        } else {
            // Duas linhas de solda na altura da chapa: corte, normal e o momento até o centro dos parafusos.
            const double leg = j.weld, shear = v / (2 * h), across = 3 * v * arm / (h * h) + a / (2 * h), per = std::hypot(shear, across);
            sheet.check("Solda da chapa no apoio (por mm)", per / 1000, fillet(leg, fw) / 1000, where);
            const double around = 0.6 * s.bar.fu * s.thickness / kGammaRupture;
            // A viga do outro lado soma o cortante e o momento dela, sem multiplicar a força normal desta.
            const double other2 = (joined - v) * std::hypot(1 / (2 * h), 3 * arm / (h * h));
            sheet.check("Parede do apoio junto à solda (por mm)", (per + other2) / 1000, around / 1000, where);
        }
    }
    if (weak > 1e3) out.notes.push_back("Há momento de " + decimal(weak / 1e3, 1) + " kN·m no eixo fraco nesta ponta: a ligação pela alma não o leva. Libere o momento no modelo ou trave a viga de outro jeito.");
    const auto& element = m.elements().at(beam.id);
    const bool released = m.hinges().count(j.node) || ((element.start == j.node ? element.releaseStart : element.releaseEnd) & model::kReleaseMoment);
    if (!released && moment > 1e3)
        out.failures.push_back("No modelo esta ponta está engastada, com " + decimal(moment / 1e3, 1) + " kN·m, e a ligação pela alma é rotulada. Libere o momento na ponta da barra ou use chapa de topo.");
    if (s.bar.p.family == Family::Box || s.bar.p.family == Family::Pipe) {
        if (cleats) out.errors.push_back("Cantoneiras parafusadas em tubo não são verificadas: não há como apertar por dentro. Use chapa soldada.");
        else out.notes.push_back("Apoio em tubo: a flexão da parede do tubo sob a chapa não é verificada.");
    }

    // Peças.
    const int web = n * c, seat = cleats ? 2 * n : 0;
    out.bolts = web + seat;
    out.parts.push_back({Part::Kind::Bolt, "Parafuso " + f.text, f.grade.name, double(web + seat), web * boltMass(f.d, tw + sides * j.plate) + seat * boltMass(f.d, s.thickness + j.plate), 1});
    if (cleats) out.parts.push_back({Part::Kind::Angle, "Cantoneira L " + millimetres(j.leg) + " × " + millimetres(j.plate) + ", " + mm(h), plate.name, 2, 2 * 7850 * (2 * j.leg - j.plate) * j.plate * h, 2});
    else {
        out.parts.push_back({Part::Kind::Plate, plateName(wide, h, j.plate), plate.name, 1, plateMass(wide, h, j.plate), 2});
        out.parts.push_back({Part::Kind::Weld, "Solda de filete " + mm(j.weld), j.electrode ? "E70XX" : "E60XX", 2 * h, 7850 * 2 * h * j.weld * j.weld / 2, 3});
    }
    sheet.fact("Cortante de cálculo", kn(most));
    sheet.fact("Do apoio ao centro dos parafusos", mm(arm));
    if (cope) sheet.fact("Recorte na ponta da viga", (cope.top > 0 ? "em cima " + mm(cope.top) : std::string()) + (cope.bottom > 0 ? (cope.top > 0 ? ", " : "") + std::string("embaixo ") + mm(cope.bottom) : std::string()) + ", comprimento " + mm(cope.length));

    if (out.quick) return;

    // Desenho: elevação e corte.
    using Ink = View::Ink;
    const double top = beam.p.d / 2, shift = cope ? (cope.bottom - cope.top) / 2 : 0;  // centro da chapa
    View side{"ELEVAÇÃO", {}, {}, {}, {}};
    const double low = -std::max(beam.p.d, h) / 2 - 0.08, high = !s.column && s.face == Support::Face::Web ? top : std::max(beam.p.d, h) / 2 + 0.08, far = std::max(wide, cope.length) + 0.18;
    outlineSupport(side, s, low, high);
    outlineBeam(side, beam, kGap, far, cope);
    side.lines.push_back(rectangle(Ink::Plate, 0, wide, shift - h / 2, shift + h / 2));
    if (cleats) side.lines.push_back(stroke(Ink::Plate, {j.plate, shift - h / 2}, {j.plate, shift + h / 2}));
    else side.lines.push_back(stroke(Ink::Weld, {0.001, shift - h / 2}, {0.001, shift + h / 2}));
    for (const auto& b : bolts) side.dots.push_back({{first + b.x, shift - (n - 1) * j.pitch / 2 + b.y}, f.d, false});
    const double lx = wide + 0.03;
    side.sizes.push_back({{lx, shift - h / 2}, {lx, shift - h / 2 + j.edge}, millimetres(j.edge), -1});
    if (n > 1) side.sizes.push_back({{lx, shift - h / 2 + j.edge}, {lx, shift + h / 2 - j.edge}, pitches(n, j.pitch), -1});
    side.sizes.push_back({{lx, shift + h / 2 - j.edge}, {lx, shift + h / 2}, millimetres(j.edge), -1});
    side.sizes.push_back({{0, low - 0.015}, {first, low - 0.015}, millimetres(first), -1});
    if (c > 1) side.sizes.push_back({{first, low - 0.015}, {first + j.pitch, low - 0.015}, millimetres(j.pitch), -1});
    if (cope.top > 0) side.sizes.push_back({{kGap, top + 0.02}, {kGap + cope.length, top + 0.02}, millimetres(cope.length), 1}), side.sizes.push_back({{far - 0.02, top - cope.top}, {far - 0.02, top}, millimetres(cope.top), 1});
    side.labels.push_back({{first, shift + (n - 1) * j.pitch / 2}, {far + 0.03, top + 0.03}, "1: " + std::to_string(web) + " paraf. " + f.text});
    side.labels.push_back({{wide * 0.6, shift - h / 2 + 0.01}, {far + 0.03, low + 0.03}, cleats ? "2: 2 L " + millimetres(j.leg) + " × " + millimetres(j.plate) : "2: ch. " + millimetres(j.plate)});
    if (!cleats) side.labels.push_back({{0.001, shift}, {far + 0.03, low}, "3: filete " + millimetres(j.weld) + ", 2 lados"});
    out.views.push_back(side);
    View front{"VISTA DE FRENTE (corte da viga)", {}, {}, {}, {}};
    profileCut(front, beam.p, 0, 0, false);
    if (cleats) {
        for (double sign : {-1.0, 1.0}) {
            const double x0 = sign * tw / 2, x1 = sign * (tw / 2 + j.leg);
            front.lines.push_back(rectangle(Ink::Plate, std::min(x0, x1), std::max(x0, x1), shift - h / 2, shift + h / 2));
            front.lines.push_back(stroke(Ink::Plate, {x0 + sign * j.plate, shift - h / 2}, {x0 + sign * j.plate, shift + h / 2}));
            for (int i = 0; i < n; ++i) front.dots.push_back({{sign * (tw / 2 + j.leg - j.edge), shift - (n - 1) * j.pitch / 2 + i * j.pitch}, f.d, true});
        }
        const double g = tw + 2 * (j.leg - j.edge);
        const double under = std::min(-beam.p.d / 2, shift - h / 2) - 0.03;
        front.sizes.push_back({{-g / 2, under}, {g / 2, under}, millimetres(g), -1});
        front.labels.push_back({{tw / 2 + j.leg - j.edge, shift + (n - 1) * j.pitch / 2}, {beam.p.bf / 2 + 0.07, top + 0.02}, "1: " + std::to_string(seat) + " paraf. no apoio"});
    } else front.lines.push_back(rectangle(Ink::Plate, tw / 2, tw / 2 + j.plate, shift - h / 2, shift + h / 2));
    out.views.push_back(front);

    // No espaço.
    const Frame at{m.point3d(j.node), beam.out, beam.axes.y, cross(beam.out, beam.axes.y)};
    const double r = s.reach;
    if (cleats)
        for (double sign : {-1.0, 1.0}) {
            const double z0 = sign * tw / 2, z1 = sign * (tw / 2 + j.plate), z2 = sign * (tw / 2 + j.leg);
            at.box(out.blocks, r, r + j.leg, shift - h / 2, shift + h / 2, std::min(z0, z1), std::max(z0, z1));
            at.box(out.blocks, r, r + j.plate, shift - h / 2, shift + h / 2, std::min(z0, z2), std::max(z0, z2));
            for (int i = 0; i < n; ++i) at.bolt(out.blocks, 0, shift - (n - 1) * j.pitch / 2 + i * j.pitch, sign * (tw / 2 + j.leg - j.edge), f.d, 0, r + j.plate, r + j.plate + 0.6 * f.d);
        }
    else at.box(out.blocks, r, r + wide, shift - h / 2, shift + h / 2, tw / 2, tw / 2 + j.plate);
    for (const auto& b : bolts) at.bolt(out.blocks, r + first + b.x, shift - (n - 1) * j.pitch / 2 + b.y, 0, f.d, 2, -tw / 2 - (cleats ? j.plate : 0) - 0.6 * f.d, tw / 2 + j.plate + 0.6 * f.d);
}
// ------------------------------------------------------------------ chapa de topo
void designEndPlate(const StructuralModel& m, const Joint& j, const Ends& ends, JointDesign& out, Sheet& sheet) {
    Bar beam;
    if (!barOf(m, j.bar, j.node, beam)) return out.errors.push_back("A barra não é de aço ou tem um perfil que esta ligação não atende. Terça de chapa dobrada usa o suporte de terça."), void();
    if (beam.p.family != Family::I) return out.errors.push_back("A chapa de topo serve para vigas I, H e W."), void();
    auto s = supportOf(m, beam, j.node);
    // Cumeeira: duas vigas com as chapas uma contra a outra.
    Bar facing;
    bool ridge = false;
    if (s.face == Support::Face::None)
        for (int id : steelAt(m, j.node))
            if (id != beam.id && barOf(m, id, j.node, facing) && facing.p.family == Family::I && dot(facing.out, beam.out) < -0.7) {
                ridge = true;
                break;
            }
    if (!ridge && s.face == Support::Face::None) return out.errors.push_back("Não há outra barra de aço neste nó em que esta se apoie."), void();
    if (!ridge && (!s.column || s.face != Support::Face::Flange || s.bar.p.family != Family::I))
        return out.errors.push_back("A chapa de topo com momento é verificada só na mesa de um pilar I, H ou W, ou entre duas vigas na cumeeira. Gire o pilar ou use ligação pela alma, com o momento liberado."), void();
    out.place = beam.name + (ridge ? " com " + facing.name : " em " + supportText(s)), out.bars = {beam.id, ridge ? facing.id : s.bar.id};
    const auto f = fastenerOf(j);
    const auto plate = plateSteels()[static_cast<std::size_t>(j.steel)];
    const auto& p = beam.p;
    // A chapa fica no plano da mesa do pilar ou, na cumeeira, no plano que divide o ângulo entre as duas vigas.
    // A viga inclinada chega cortada: fica mais alta na chapa e troca parte do cortante por força normal.
    Point3 across = ridge ? minus(beam.out, facing.out) : minus(beam.out, times(s.bar.axes.x, dot(beam.out, s.bar.axes.x)));
    across = times(across, 1 / std::sqrt(dot(across, across)));
    Point3 upward = minus(beam.axes.y, times(across, dot(beam.axes.y, across)));
    upward = times(upward, 1 / std::sqrt(dot(upward, upward)));
    const double cosine = dot(beam.out, across), slope = dot(beam.out, upward) / cosine, sine = std::abs(dot(beam.out, upward));
    if (cosine < 0.86) return out.errors.push_back("A viga chega a mais de 30° do plano da chapa de topo, fora do que esta conta cobre."), void();
    const double tf = p.tf / cosine;
    const double half = p.d / cosine / 2, reach = j.offset + j.edge;
    const double width = j.width > 0 ? j.width : std::ceil(std::max(p.bf, j.gauge + 2 * j.edge) * 200) / 200;
    const double height = 2 * half + (j.extended ? 2 * reach : 0.020);
    std::vector<double> rows;
    if (j.extended) rows = {half + j.offset, -(half + j.offset)};
    const double inner = half - tf - j.offset;
    rows.push_back(inner), rows.push_back(-inner);
    for (int i = 1; i <= j.middle; ++i) rows.push_back(-inner + 2 * inner * i / (j.middle + 1));
    std::sort(rows.begin(), rows.end());
    const int pulled = j.extended ? 4 : 2, all = 2 * static_cast<int>(rows.size());
    const double z = j.extended ? p.d - p.tf : p.d - 1.5 * p.tf - j.offset, dh = hole(f.d), dn = netHole(f.d);

    sheet.size("Distância entre as colunas de parafusos", j.gauge, std::max(p.tw + 2 * (f.d + 0.012), minimumPitch(f.d)), true);
    sheet.size("Distância do parafuso à mesa da viga", j.offset, f.d + 0.012, true);
    sheet.size("Distância do parafuso à borda", j.edge, minimumEdge(f.d), true);
    sheet.size("Distância do parafuso à borda", (width - j.gauge) / 2, minimumEdge(f.d), true);
    sheet.size("Largura da chapa de topo", width, p.bf, true);
    for (std::size_t i = 1; i < rows.size(); ++i) sheet.size("Distância entre fileiras de parafusos", rows[i] - rows[i - 1], minimumPitch(f.d), true);
    if (inner < 0) out.failures.push_back("A viga é baixa demais para esta distância do parafuso à mesa.");
    if (!j.groove) welds(sheet, "das mesas", j.weld, std::min(p.tf, j.plate), 1);
    welds(sheet, "da alma", j.webWeld, std::min(p.tw, j.plate), 1);

    Profile c;
    Bar column;
    if (!ridge) {
        column = s.bar, c = column.p;
        sheet.size("Distância do parafuso à borda da mesa do pilar", (c.bf - j.gauge) / 2, minimumEdge(f.d), true);
        sheet.size("Distância entre as colunas de parafusos, pela alma do pilar", j.gauge, c.tw + 2 * std::max(column.k - c.tf, 0.0) + 1.5 * f.d, true);
        if (j.stiffener > 0) sheet.size("Espessura do enrijecedor do pilar", j.stiffener, p.tf / 2, true);
    }
    const auto& mine = ends.at(beam.id, j.node);
    const auto& theirs = ends.at(ridge ? 0 : oppositeOf(m, beam, j.node), j.node);
    const auto& along = ends.at(ridge ? 0 : column.id, j.node);
    const double fw = electrode(j.electrode), strip = std::min(width / 2, j.gauge / 2 + 1.75 * j.offset);
    double weak = 0, largest = 0, cut = 0, lever = 0;
    for (std::size_t i = 0; i < mine.size(); ++i) {
        const auto& e = mine[i];
        const auto& where = e.name;
        // Na viga inclinada, as duas parcelas entram sempre no sentido que piora.
        const double v = std::max(std::abs(e.vy) * cosine + std::abs(e.n) * sine, j.minimum ? kLeast : 0), tilt = std::abs(e.vy) * sine;
        const double pull = std::max(std::abs(e.mz) / z + (e.n * cosine + tilt) / 2, 0.0), push = std::max(std::abs(e.mz) / (p.d - p.tf) - (e.n * cosine - tilt) / 2, 0.0);
        weak = std::max(weak, std::abs(e.my)), largest = std::max(largest, std::abs(e.mz)), cut = std::max(cut, v);
        const double each = pull / pulled, side = v / all;
        const auto pry = prying(each, f.pull, j.offset, j.edge, strip, f.d, plate.fu);
        const double extra = pry.extra(each, j.plate);
        lever = std::max(lever, extra);
        sheet.check("Parafusos tracionados, sem alavanca", each, f.pull, where);
        sheet.check("Chapa de topo, espessura com alavanca", pry.needed, j.plate, where, Check::Unit::Length);
        sheet.check("Parafusos, corte", side, f.shear, where);
        sheet.check("Parafusos, corte com tração e alavanca", std::pow((each + extra) / f.pull, 2) + std::pow(side / f.shear, 2), 1, where, Check::Unit::Plain);
        const double clear = std::min(j.edge - dh / 2, 2 * j.offset + p.tf - dh);
        sheet.check("Chapa de topo, pressão dos parafusos", side, bearing(j.plate, plate.fu, f.d, clear), where);
        if (j.extended) {
            sheet.check("Chapa de topo, escoamento por corte junto à mesa", pull / 2, shearYield(width * j.plate, plate.fy), where);
            sheet.check("Chapa de topo, ruptura por corte junto à mesa", pull / 2, shearRupture((width - 2 * dn) * j.plate, plate.fu), where);
        }
        // As mesas levam a força até escoarem; o que passar vai pela alma, e a solda dela tem de acompanhar.
        const double most = std::max(pull, push), flange = tensionYield(p.bf * p.tf, beam.fy), rest = std::max(most - flange, 0.0) * (p.d - p.tf), modulus = p.flat * p.flat / 4;
        sheet.check("Viga junto à chapa, momento nas mesas e na alma", most * (p.d - p.tf), flange * (p.d - p.tf) + tensionYield(p.tw * modulus, beam.fy), where, Check::Unit::Moment);
        if (!j.groove) sheet.check("Solda das mesas (por mm)", std::min(most, flange) / (2 * p.bf - p.tw) / 1000, fillet(j.weld, fw) / 1000, where);
        sheet.check("Solda da alma (por mm)", std::hypot(v / (2 * p.flat), rest / (2 * modulus)) / 1000, fillet(j.webWeld, fw) / 1000, where);
        sheet.check("Alma da viga, corte com a parcela do momento", std::hypot(v / shearYield(p.tw * p.flat, beam.fy), rest / tensionYield(p.tw * modulus, beam.fy)), 1, where, Check::Unit::Plain);
        if (ridge) continue;
        // Pilar.
        sheet.check("Mesa do pilar, pressão dos parafusos", side, bearing(c.tf, column.fu, f.d, 2 * j.offset + p.tf - dh), where);
        if (j.stiffener > 0) {
            // Linhas de ruptura da mesa enrijecida, com os parafusos dos dois lados da mesa da viga (AISC 358).
            if (j.extended) {
                const double s0 = std::sqrt(c.bf * j.gauge) / 2, gap = std::min((2 * j.offset + p.tf - j.stiffener) / 2, s0), h0 = p.d - p.tf / 2 + j.offset, h1 = p.d - 1.5 * p.tf - j.offset;
                const double yc = c.bf / 2 * (h0 + h1) * (1 / s0 + 1 / gap) + 2 / j.gauge * (h0 + h1) * (s0 + gap);
                sheet.check("Mesa do pilar enrijecida, flexão", pull * (p.d - p.tf), column.fy * yc * c.tf * c.tf / kGammaYield, where, Check::Unit::Moment);
            }
        } else {
            const double b = (j.gauge - c.tw) / 2, tributary = j.extended ? std::min(3.5 * b, 1.75 * b + (2 * j.offset + p.tf) / 2) : 3.5 * b;
            sheet.check("Mesa do pilar, espessura com alavanca", prying(each, f.pull, b, (c.bf - j.gauge) / 2, tributary, f.d, column.fu).needed, c.tf, where, Check::Unit::Length);
        }
        auto web = column.web();
        web.tw += j.doubler;
        const double spread = p.tf + 2 * (j.groove ? 0.005 : j.weld) + 2 * j.plate;
        const double help = j.stiffener > 0 ? 2 * ((c.bf - c.tw) / 2 - 0.020) * j.stiffener * plate.fy / kGammaYield : 0;
        const double force = std::max(pull, push);
        sheet.check("Alma do pilar, escoamento sob a mesa da viga", force, webYield(web, spread, s.ends) + help, where);
        if (!(j.stiffener > 0)) {
            sheet.check("Alma do pilar, enrugamento", push, webCrippling(web, spread, s.ends), where);
            if (i < theirs.size() && std::abs(theirs[i].mz) > 1) sheet.check("Alma do pilar, flambagem entre as duas mesas comprimidas", push, webBuckling(web, s.ends), where);
        } else sheet.check("Solda do enrijecedor do pilar (por mm)", std::max(force - webYield(web, spread, s.ends), 0.25 * force) / (4 * ((c.bf - c.tw) / 2 - 0.020)) / 1000, fillet(std::max(minimumLeg(std::min(j.stiffener, c.tw)), std::min(0.7 * j.stiffener, 0.008)), fw) / 1000, where);
        const double net = std::abs(e.mz - (i < theirs.size() ? theirs[i].mz : 0)) / (p.d - p.tf);
        const double axial = i < along.size() ? std::abs(along[i].n) / (c.area * column.fy) : 0;
        sheet.check("Alma do pilar, corte entre as mesas da viga", net, shearYield(c.d * web.tw, column.fy) * (axial > 0.4 ? std::max(1.4 - axial, 0.1) : 1), where);
    }
    if (weak > 1e3) out.notes.push_back("Há momento de " + decimal(weak / 1e3, 1) + " kN·m no eixo fraco nesta ponta, que esta conta não inclui.");
    if (std::abs(dot(beam.out, ridge ? facing.out : column.axes.x)) > (ridge ? -2 : 0.02) && !ridge) out.notes.push_back("A viga chega inclinada " + decimal(std::atan(std::abs(slope)) * 180 / std::numbers::pi, 1) + "° e é cortada nesse ângulo. A inclinação já está nas medidas da chapa e nas forças.");
    if (ridge) out.notes.push_back("Cumeeira: uma chapa em cada viga, iguais, cortadas no ângulo do encontro.");
    if (!ridge) out.notes.push_back("O esforço é o do eixo do pilar, e não o da face, a favor da segurança. O corte do pilar não foi descontado do painel da alma.");

    // Peças.
    out.bolts = all;
    const double grip = j.plate + (ridge ? j.plate : c.tf);
    out.parts.push_back({Part::Kind::Bolt, "Parafuso " + f.text, f.grade.name, double(all), all * boltMass(f.d, grip), 1});
    out.parts.push_back({Part::Kind::Plate, plateName(width, height, j.plate), plate.name, ridge ? 2.0 : 1.0, (ridge ? 2 : 1) * plateMass(width, height, j.plate), 2});
    if (!j.groove) out.parts.push_back({Part::Kind::Weld, "Solda de filete " + mm(j.weld), j.electrode ? "E70XX" : "E60XX", (ridge ? 2 : 1) * 2 * (2 * p.bf - p.tw), (ridge ? 2 : 1) * 7850 * 2 * (2 * p.bf - p.tw) * j.weld * j.weld / 2, 3});
    else out.parts.push_back({Part::Kind::Weld, "Solda de penetração total nas mesas", j.electrode ? "E70XX" : "E60XX", (ridge ? 2 : 1) * 2 * p.bf, (ridge ? 2 : 1) * 7850 * 2 * p.bf * p.tf * p.tf / 2, 3});
    out.parts.push_back({Part::Kind::Weld, "Solda de filete " + mm(j.webWeld), j.electrode ? "E70XX" : "E60XX", (ridge ? 2 : 1) * 2 * p.flat, (ridge ? 2 : 1) * 7850 * 2 * p.flat * j.webWeld * j.webWeld / 2, 4});
    if (!ridge && j.stiffener > 0) {
        const double a = (c.bf - c.tw) / 2, h = c.d - 2 * c.tf;
        out.parts.push_back({Part::Kind::Plate, plateName(a, h, j.stiffener), plate.name, 4, 4 * plateMass(a, h, j.stiffener), 5});
    }
    if (!ridge && j.doubler > 0) out.parts.push_back({Part::Kind::Plate, plateName(c.flat, p.d + 0.10, j.doubler), plate.name, 1, plateMass(c.flat, p.d + 0.10, j.doubler), 6});
    sheet.fact("Momento e cortante de cálculo", decimal(largest / 1e3, 1) + " kN·m e " + kn(cut));
    sheet.fact("Distância entre a tração e a compressão", mm(z));
    sheet.fact("Força a mais no parafuso pela alavanca", kn(lever));
    sheet.fact("Chapa de topo", mm(width) + " × " + mm(height));
    if (out.quick) return;

    using Ink = View::Ink;
    View side{"ELEVAÇÃO", {}, {}, {}, {}};
    const double far = 0.30, top = height / 2;
    auto cutBeam = beam;  // como ela aparece na chapa
    cutBeam.p.d = 2 * half, cutBeam.p.tf = tf;
    if (ridge) {
        side.lines.push_back(rectangle(Ink::Plate, -j.plate, 0, -top, top));
        for (double y : {-half, -half + tf, half - tf, half}) side.lines.push_back(stroke(Ink::Profile, {-j.plate, y}, {-far, y + (far - j.plate) * slope}));
    } else {
        outlineSupport(side, s, -top - 0.10, top + 0.10);
        if (j.stiffener > 0)
            for (double y : {half - p.tf / 2, -half + p.tf / 2}) side.lines.push_back(rectangle(Ink::Plate, -c.d + c.tf, -c.tf, y - j.stiffener / 2, y + j.stiffener / 2));
        if (j.doubler > 0) side.lines.push_back(rectangle(Ink::Hidden, -c.d / 2 - c.flat / 2, -c.d / 2 + c.flat / 2, -half - 0.05, half + 0.05));
    }
    side.lines.push_back(rectangle(Ink::Plate, 0, j.plate, -top, top));
    const auto before = side.lines.size();
    outlineBeam(side, cutBeam, j.plate, far, {});
    for (std::size_t i = before; i < side.lines.size(); ++i)
        for (auto& q : side.lines[i].points) q.y += (q.x - j.plate) * slope;
    for (double y : rows) {
        const double back = ridge ? -j.plate : -c.tf;
        side.lines.push_back(stroke(Ink::Axis, {back - 0.035, y}, {j.plate + 0.035, y}));
        side.lines.push_back(rectangle(Ink::Plate, j.plate, j.plate + 0.65 * f.d, y - 0.75 * f.d, y + 0.75 * f.d));
        side.lines.push_back(rectangle(Ink::Plate, back - f.d, back, y - 0.75 * f.d, y + 0.75 * f.d));
    }
    side.sizes.push_back({{far + 0.03, -top}, {far + 0.03, top}, millimetres(height), -1});
    side.labels.push_back({{j.plate / 2, top - 0.01}, {far * 0.45, top + 0.07}, "2: ch. topo " + millimetres(j.plate)});
    side.labels.push_back({{j.plate, -half}, {far * 0.45, -top - 0.05}, j.groove ? "3: mesas, penetração total" : "3: mesas, filete " + millimetres(j.weld)});
    side.labels.push_back({{j.plate, 0}, {far * 0.45, 0.02}, "4: alma, filete " + millimetres(j.webWeld)});
    if (!ridge && j.stiffener > 0) side.labels.push_back({{-c.d / 2, half - p.tf / 2}, {-c.d - 0.16, top + 0.07}, "5: enrijecedor " + millimetres(j.stiffener)});
    out.views.push_back(side);
    View front{"CHAPA DE TOPO", {}, {}, {}, {}};
    front.lines.push_back(rectangle(Ink::Plate, -width / 2, width / 2, -top, top));
    profileCut(front, cutBeam.p, 0, 0, false, Ink::Hidden);
    for (double y : rows)
        for (double x : {-j.gauge / 2, j.gauge / 2}) front.dots.push_back({{x, y}, f.d, true});
    front.sizes.push_back({{-width / 2, -top - 0.03}, {width / 2, -top - 0.03}, millimetres(width), -1});
    front.sizes.push_back({{-j.gauge / 2, top + 0.02}, {j.gauge / 2, top + 0.02}, millimetres(j.gauge), 1});
    std::vector<double> stops{-top};
    stops.insert(stops.end(), rows.begin(), rows.end()), stops.push_back(top);
    for (std::size_t i = 1; i < stops.size(); ++i) front.sizes.push_back({{-width / 2 - 0.03, stops[i - 1]}, {-width / 2 - 0.03, stops[i]}, millimetres(stops[i] - stops[i - 1]), 1});
    front.labels.push_back({{j.gauge / 2, rows.back()}, {width / 2 + 0.03, top + 0.03}, "1: " + std::to_string(all) + " paraf. " + f.text});
    out.views.push_back(front);

    const double r = ridge ? 0 : s.reach;
    const Frame at{plus(m.point3d(j.node), times(upward, r * slope)), across, upward, cross(across, upward)};
    at.box(out.blocks, r, r + j.plate, -top, top, -width / 2, width / 2);
    if (ridge) at.box(out.blocks, -j.plate, 0, -top, top, -width / 2, width / 2);
    for (double y : rows)
        for (double x : {-j.gauge / 2, j.gauge / 2}) {
            at.bolt(out.blocks, 0, y, x, f.d, 0, r + j.plate, r + j.plate + 0.65 * f.d);
            at.bolt(out.blocks, 0, y, x, f.d, 0, r - (ridge ? j.plate : c.tf) - f.d, r - (ridge ? j.plate : c.tf));
        }
    if (!ridge && j.stiffener > 0)
        for (double y : {half - p.tf / 2, -half + p.tf / 2})
            for (double sign : {-1.0, 1.0}) at.box(out.blocks, r - c.d + c.tf, r - c.tf, y - j.stiffener / 2, y + j.stiffener / 2, sign > 0 ? c.tw / 2 : -c.bf / 2, sign > 0 ? c.bf / 2 : -c.tw / 2);
    // O pilar que acaba no nó tem de ir até a ponta da chapa.
    if (!ridge && s.ends) {
        const double sign = dot(s.bar.out, upward) < 0 ? 1 : -1, extra = sign * r * slope + top;
        out.notes.push_back("O perfil do pilar passa " + mm(std::ceil(extra * 1000) / 1000) + " do nó, até a ponta da chapa. O quantitativo conta as barras de nó a nó.");
        const double y0 = std::min(-r * slope, sign * top), y1 = std::max(-r * slope, sign * top);
        at.box(out.blocks, r - c.tf, r, y0, y1, -c.bf / 2, c.bf / 2);
        at.box(out.blocks, r - c.d, r - c.d + c.tf, y0, y1, -c.bf / 2, c.bf / 2);
        at.box(out.blocks, r - c.d + c.tf, r - c.tf, y0, y1, -c.tw / 2, c.tw / 2);
    }
}

// Cone de concreto de uma fileira tracionada ou das duas (ACI 318), com as bordas do bloco. across: chumbadores na
// fileira, espalhados em spread; arm: da fileira ao centro.
double coneOf(const Joint& j, double spread, int across, double arm, bool both) {
    const double side = std::max(j.blockX / 2 - spread / 2, 0.0), front = std::max(j.blockY / 2 - arm, 0.0), back = both ? front : j.blockY / 2 + arm;
    double h = j.embedment;
    // Com três ou mais bordas perto, o cone não cresce mais com a profundidade: vale a que alcança a mais longe.
    if (2 * (side < 1.5 * h) + (front < 1.5 * h) + (back < 1.5 * h) >= 3) h = std::min(h, std::max({side, front, back < 1.5 * h ? back : 0.0, spread / 2}) / 1.5);
    const double r = 1.5 * h;
    const double wide = 2 * std::min(r, side) + std::min(spread, (across - 1) * 2 * r);
    const double deep = both ? 2 * std::min(r, front) + std::min(2 * arm, 2 * r) : std::min(r, front) + std::min(r, j.blockY / 2 + arm);
    const double single = h * 1000 < 280 ? 10 * std::sqrt(j.fck / 1e6) * std::pow(h * 1000, 1.5) : 3.9 * std::sqrt(j.fck / 1e6) * std::pow(h * 1000, 5.0 / 3);
    const double near = std::min({side, front, r});
    return wide * deep / (9 * h * h) * (0.7 + 0.3 * near / r) * single / kConcrete;
}

}

// ------------------------------------------------------------------ borda do concreto sob corte (ACI 318-19, 17.7.2, 17.7.3 e 17.11.3)
double edgeBreak(const EdgeRow& w, double fck) {
    if (w.front <= 0 || w.side <= 0) return 0;
    double c = w.front;
    const double gap = w.count > 1 ? w.spread / (w.count - 1) : 0;
    // Peça estreita e rasa: a cunha não passa da que as bordas deixam.
    if (w.side < 1.5 * c && w.deep < 1.5 * c) c = std::min(c, std::max({w.side / 1.5, w.deep / 1.5, gap / 3}));
    const double r = 1.5 * c, wide = 2 * std::min(r, w.side) + (w.count > 1 ? (w.count - 1) * std::min(gap, 2 * r) : w.spread);
    const double tall = std::min(r + w.lug, w.deep), face = std::max(wide * tall - w.spread * w.lug * (w.count > 1 ? 0 : 1), 0.0);
    // Coeficientes 7 e 9 em libras e polegadas, arredondados para baixo em N, mm e MPa.
    double k = 3.7;
    if (w.diameter > 0) k = std::min(k, 0.58 * std::pow(std::min(w.grip / w.diameter, 8.0), 0.2) * std::sqrt(w.diameter * 1000));
    return face / (4.5 * c * c) * (0.7 + 0.3 * std::min(w.side, r) / r) * std::max(1.0, std::sqrt((r + w.lug) / w.deep)) * k * std::sqrt(fck / 1e6) * std::pow(c * 1000, 1.5) / kConcrete;
}
// Filas paralelas à borda, a span de distância entre a primeira e a última. Com folga entre elas, a da frente leva a parte dela e a de trás
// precisa segurar tudo; juntas, a da frente leva tudo. half: do centro à borda.
Pushed rowsAgainstEdge(EdgeRow w, double fck, double force, double half, int rows, double span) {
    w.front = half - span / 2;
    if (rows < 2) return {force, edgeBreak(w, fck)};
    if (span / (rows - 1) < w.front) return {force, edgeBreak(w, fck)};
    const Pushed first{force / rows, edgeBreak(w, fck)};
    w.front = half + span / 2;
    const Pushed last{force, edgeBreak(w, fck)};
    return first.ratio() > last.ratio() ? first : last;
}
double tiesFor(double force, double above, double reach) { return force * ((above + kTopTies / 2) / (0.85 * std::max(reach, 0.05)) + 1) / (500e6 / 1.15); }

namespace {
// A borda do lado também sente a força que corre ao longo dela, com o dobro da resistência.
double toEdge(double across, double along) { return std::hypot(across, along / 2); }
// O concreto em volta do chumbador vai pelo menos um pouco além da ponta dele.
constexpr double kBelow = 0.05;
std::string tiesText(double area) {
    return "os estribos do topo seguram a borda contra a força horizontal. São pelo menos " + decimal(area * 1e4, 2) + " cm² de CA-50 nos ramos que correm com a força, dentro dos " + millimetres(kTopTies) + " mm de cima.";
}

// Borda, arrancamento por trás e, se a mesma combinação também puxa, os dois juntos. lifting: o que a tração usa do cone.
void edgeChecks(Sheet& sheet, const std::string& of, const Pushed& edge, double force, double cone, double lifting, const std::string& where) {
    if (force <= 1) return;
    sheet.check("Concreto " + of + ", ruptura da borda pelo corte", edge.demand, edge.capacity, where);
    sheet.check("Concreto " + of + ", arrancamento por trás pelo corte", force, 2 * cone, where);
    if (lifting > 0) sheet.check("Concreto " + of + ", corte com tração", std::pow(std::min(std::max(edge.ratio(), cone > 0 ? force / (2 * cone) : 1e3), 1e3), 5.0 / 3) + std::pow(std::min(lifting, 1e3), 5.0 / 3), 1, where, Check::Unit::Plain);
}

// ------------------------------------------------------------------ base de pilar
int columnUnder(const StructuralModel& m, int node);
Point3 pushOf(const StructuralModel& m, const Bar& b, const End& e, int node);
void designBase(const StructuralModel& m, const Joint& j, const Ends& ends, JointDesign& out, Sheet& sheet) {
    Bar bar;
    if (!barOf(m, j.bar, j.node, bar)) return out.errors.push_back("A barra não é de aço ou tem um perfil que esta ligação não atende. Terça de chapa dobrada usa o suporte de terça."), void();
    if (bar.p.family == Family::Angle) return out.errors.push_back("Base de cantoneira não é verificada."), void();
    if (!m.supports().count(j.node) && !columnUnder(m, j.node)) return out.errors.push_back("O nó não tem apoio nem pedestal de concreto embaixo: a base liga o pilar à fundação."), void();
    out.place = "base de " + bar.name, out.bars = {bar.id};
    const auto& p = bar.p;
    const auto plate = plateSteels()[static_cast<std::size_t>(j.steel)];
    const auto steel = anchorSteels()[static_cast<std::size_t>(j.anchorSteel)];
    const auto& size = anchorSizes()[static_cast<std::size_t>(j.anchorSize)];
    const double d = size.diameter;
    const int each = j.anchors / 2;              // de cada lado; com 2, um de cada lado da alma, no eixo
    const bool two = j.anchors == 2 && !j.outside;
    const double arm = two ? 0 : j.outside ? p.d / 2 + j.offset : std::max(p.d / 2 - p.tf - j.offset, 0.0);
    const int across = two ? 2 : each;           // chumbadores numa fileira
    const double spread = (across - 1) * j.gauge;
    const double length = j.height > 0 ? j.height : std::ceil((j.outside ? p.d + 2 * (j.offset + j.edge) : p.d + 0.040) * 200) / 200;
    const double width = j.width > 0 ? j.width : std::ceil(std::max(p.bf + 0.040, spread + 2 * j.edge) * 200) / 200;
    const double limit = concreteLimit(j.fck, 1, std::min(j.blockX / width, j.blockY / length));
    const double pull = std::min(tensionYield(area(d), steel.fy), 0.75 * area(d) * steel.fu / kGammaRupture), shear = 0.8 * 0.4 * area(d) * steel.fu / kGammaRupture;

    if (j.blockX < width || j.blockY < length) out.failures.push_back("O bloco ou pedestal (" + mm(j.blockX) + " × " + mm(j.blockY) + ") é menor que a placa (" + mm(width) + " × " + mm(length) + ").");
    sheet.size("Comprimento da placa de base", length, p.d, true), sheet.size("Largura da placa de base", width, p.bf, true);
    if (across > 1) sheet.size("Distância entre chumbadores", j.gauge, 4 * d, true);
    sheet.size("Distância do chumbador à borda da placa", std::min((width - spread) / 2, two ? 1.0 : length / 2 - arm), 1.25 * d, true);
    if (j.outside) sheet.size("Distância do chumbador à mesa do pilar", j.offset, d + 0.015, true);
    else sheet.size("Distância entre chumbadores, pela alma do pilar", j.gauge, p.tw + 2 * (d + 0.012), true);
    sheet.size("Comprimento embutido do chumbador", j.embedment, (steel.fy < 300e6 ? 12 : 17) * d, true);
    sheet.size("Do chumbador à borda do bloco", std::min(j.blockX / 2 - spread / 2, j.blockY / 2 - arm), std::max(5 * d, 0.100), true);
    welds(sheet, "das mesas", j.weld, std::min(p.tf, j.plate), 1), welds(sheet, "da alma", j.webWeld, std::min(p.tw, j.plate), 1);

    const double m1 = (length - 0.95 * p.d) / 2, n1 = (width - (p.family == Family::Box ? 0.95 : 0.80) * p.bf) / 2, inner = std::sqrt(p.d * p.bf) / 4;
    const double fw = electrode(j.electrode);
    const auto cone = [&](bool both) { return coneOf(j, spread, across, arm, both); };
    double weak = 0, tensionMost = 0, slip = 0;
    const bool bothWays = j.outside && across > 1 && p.family == Family::I;
    const double slight = std::max(1e3, 0.02 * p.wy * bar.fy);
    // As outras barras de aço do nó (o contravento da parede) também descarregam na placa.
    std::vector<std::pair<Bar, bool>> others;
    for (int id : steelAt(m, j.node))
        if (Bar b; id != bar.id && (barOf(m, id, j.node, b) || barOf(m, id, j.node, b, true))) others.push_back({b, m.elements().at(id).steel.tie}), out.bars.push_back(id);
    const auto& own = ends.at(bar.id, j.node);
    // A força na largura passa do atrito? Então a barra de cisalhamento é em cruz. Os esforços de cada combinação, com os do contravento.
    const auto flatOf = [&](std::size_t i) {
        Point3 total = pushOf(m, bar, own[i], j.node);
        for (const auto& [b, tie] : others)
            if (const auto& list = ends.at(b.id, j.node); i < list.size()) {
                auto f = list[i];
                if (tie) f.n = std::max(2 * f.n, 0.0), f.vy = f.vz = 0;  // no X que só puxa, uma diagonal leva tudo e a outra, nada
                total = plus(total, pushOf(m, b, f, j.node));
            }
        return total;
    };
    const double lugWide = std::min(p.bf, width - 0.02), lugFree = d / 2 + 0.015;  // do eixo do chumbador à chapa da barra
    // Três chumbadores por dentro: o do meio fica no caminho da chapa que corre na altura do perfil.
    const double lugLong = std::min({p.d, length - 0.02, !two && !j.outside && across % 2 ? std::max(2 * (arm - lugFree), 0.02) : 1e3});
    // Com dois chumbadores no eixo, a chapa atravessada sai do eixo para não bater neles. A força continua passando pelo centro.
    const double lugAside = two ? std::ceil((lugFree + j.plate / 2) * 200 - 1e-6) / 200 : 0;
    bool crossed = false;
    if (j.lug > 0)
        for (std::size_t i = 0; i < own.size() && !crossed; ++i) {
            const auto total = flatOf(i);
            crossed = std::abs(dot(total, bar.axes.z)) > std::max(kFriction * std::max(-dot(total, bar.out), 0.0), 1.0);
        }
    for (std::size_t i = 0; i < own.size(); ++i) {
        const auto& e = own[i];
        const auto& where = e.name;
        double lifting = 0;  // quanto do cone a tração usa
        double n = -e.n, v = std::hypot(e.vy, e.vz), along = std::abs(e.vy), aside = std::abs(e.vz);  // na altura do perfil e na largura
        double moment = std::abs(e.mz), across1 = 0;
        // Momento também no eixo fraco: soma ao do forte, na proporção dos lados da placa e dos chumbadores, a favor da segurança.
        if (bothWays && std::abs(e.my) > slight) across1 = std::abs(e.my), moment += across1 * std::max(length / width, 2 * arm / spread);
        if (!others.empty()) {
            const Point3 total = flatOf(i);
            n = -dot(total, bar.out);
            const Point3 flat = plus(total, times(bar.out, n));
            v = std::sqrt(dot(flat, flat)), along = std::abs(dot(flat, bar.axes.y)), aside = std::sqrt(std::max(v * v - along * along, 0.0));
        }
        weak = std::max(weak, std::abs(e.my));
        const auto b = bearingOf(n, moment, length, width, arm, limit);
        if (!b.fits) {
            sheet.check("Placa de base, tamanho para a força e o momento", 2, 1, where, Check::Unit::Plain);
            continue;
        }
        // Sem compressão no concreto, a força puxa todos.
        const bool lifted = n < 0 && b.length <= 0;
        const double group = lifted ? std::abs(n) / 2 + (arm > 0 ? moment / (2 * arm) : 0) : b.tension;
        const double single = two ? (lifted ? std::abs(n) / 2 : 0) : group / each;
        tensionMost = std::max(tensionMost, single);
        if (b.pressure > 0) {
            sheet.check("Concreto sob a placa", b.pressure * width * b.length, limit * width * b.length, where);
            // Balanços da placa: além do perfil no comprimento e na largura, e a parte entre as mesas.
            const double far = b.length < m1 ? b.pressure * b.length * (m1 - b.length / 2) : b.pressure * m1 * m1 / 2;
            const double most = std::max({far, b.pressure * n1 * n1 / 2, b.tension > 0 ? 0 : b.pressure * inner * inner / 2});
            sheet.check("Placa de base, espessura pela compressão", std::sqrt(4 * most * kGammaYield / plate.fy), j.plate, where, Check::Unit::Length);
        }
        if (single > 0) {
            double needed;
            if (j.outside && !two) {
                const double x = j.offset + p.tf / 2, band = std::min(width, each * 2 * x);
                needed = std::sqrt(4 * group * x * kGammaYield / (plate.fy * band));
            } else needed = std::sqrt(2 * single * kGammaYield / plate.fy);
            sheet.check("Placa de base, espessura pela tração dos chumbadores", needed, j.plate, where, Check::Unit::Length);
            sheet.check("Chumbadores, tração", single, pull, where);
            const double head = 8 * (9 * d * d - area(d)) * j.fck / kConcrete;
            sheet.check("Chumbadores, placa da ponta no concreto", single, head, where);
            const bool both = lifted && moment < std::abs(n) * std::max(arm, 1e-9);
            if (!j.blockSteel) {
                const Pushed out1{both || two ? std::abs(n) : group, cone(both || two)};
                sheet.check("Concreto do bloco, arrancamento do cone", out1.demand, out1.capacity, where);
                lifting = out1.ratio();
            }
        }
        // Força horizontal: atrito, barra de cisalhamento ou chumbadores. Para cada borda, a força contra ela e metade da que corre ao lado.
        const double below = j.embedment + kBelow, toLong = toEdge(along, aside), toWide = toEdge(aside, along);
        const double friction = kFriction * std::max(n, 0.0);
        slip = std::max(slip, v - friction);
        if (j.lug > 0) {
            const double deep = std::max(j.lug - kGrout, 0.0);
            // A chapa atravessada segura a força na altura do perfil; a outra, em cruz com ela, a da largura.
            const auto key = [&](double force, double edge, double wide, double half, double side, double aside1) {
                sheet.check("Barra de cisalhamento, pressão no concreto", force, j.fck / kConcrete * deep * wide, where);
                sheet.check("Barra de cisalhamento, flexão", force * (kGrout + deep / 2), wide * j.plate * j.plate / 4 * plate.fy / kGammaYield, where, Check::Unit::Moment);
                if (j.blockSteel) out.ties = std::max(out.ties, tiesFor(force, 0, 2 * half));
                else sheet.check("Concreto do bloco, ruptura da borda pela barra", edge, edgeBreak({half - j.plate / 2 - aside1, side - wide / 2, wide, 1, below, 0, 0, deep}, j.fck), where);
            };
            key(crossed ? along : v, toLong, lugWide, j.blockY / 2, j.blockX / 2, lugAside);
            if (crossed) key(aside, toWide, lugLong, j.blockX / 2, j.blockY / 2, 0);
        } else if (j.anchorShear) {
            const double one = v / j.anchors;
            sheet.check("Chumbadores, corte", one, shear, where);
            sheet.check("Chumbadores, corte com tração", std::pow(one / shear, 2) + std::pow(single / pull, 2), 1, where, Check::Unit::Plain);
            const double sideX = j.blockX / 2 - spread / 2, sideY = j.blockY / 2 - arm;
            if (j.blockSteel) out.ties = std::max({out.ties, tiesFor(along, kGrout + j.plate / 2, 2 * sideY), tiesFor(aside, kGrout + j.plate / 2, 2 * sideX)});
            else {
                const auto a = rowsAgainstEdge({0, sideX, spread, across, below, d, j.embedment}, j.fck, toLong, j.blockY / 2, arm > 0 ? 2 : 1, 2 * arm);
                const auto b1 = rowsAgainstEdge({0, sideY, 2 * arm, arm > 0 ? 2 : 1, below, d, j.embedment}, j.fck, toWide, j.blockX / 2, across, spread);
                edgeChecks(sheet, "do bloco", a.ratio() > b1.ratio() ? a : b1, v, cone(true), lifting, where);
            }
        } else sheet.check("Atrito sob a placa contra o deslizamento", v, friction, where);
        const double flange = moment / (p.d - p.tf) - n / 2;
        if (flange > 0) sheet.check("Solda das mesas (por mm)", (flange / (2 * p.bf - p.tw) + 1.5 * across1 / (p.bf * p.bf)) / 1000, fillet(j.weld, fw) / 1000, where);
        sheet.check("Solda da alma (por mm)", v / (2 * p.flat) / 1000, fillet(j.webWeld, fw) / 1000, where);
    }
    if (weak > slight && bothWays) out.notes.push_back("Há momento de " + decimal(weak / 1e3, 1) + " kN·m no eixo fraco: ele foi somado ao do eixo forte, na proporção dos lados da placa.");
    else if (weak > slight) out.failures.push_back("Há momento de " + decimal(weak / 1e3, 1) + " kN·m no eixo fraco, e a base é calculada só no eixo forte. Libere o giro nessa direção no apoio, ou gire o pilar.");
    if (slip > 1 && !(j.lug > 0) && !j.anchorShear) out.notes.push_back("O atrito não segura a força horizontal: use barra de cisalhamento ou deixe os chumbadores levarem o corte.");
    if (!others.empty()) out.notes.push_back("A base leva também a força das outras barras de aço que chegam ao nó, como a diagonal do contravento da parede.");
    if (j.anchorShear) out.notes.push_back("Corte nos chumbadores: pede arruelas soldadas na placa, com furo justo.");
    if (out.ties > 0) out.notes.push_back("No bloco, " + tiesText(out.ties));
    if (j.lug > 0 && lugAside > 0) out.notes.push_back("A chapa atravessada da barra de cisalhamento fica a " + mm(lugAside) + " do eixo dos chumbadores, para não bater neles.");
    if (crossed) out.notes.push_back("Barra de cisalhamento em cruz: há força nos dois sentidos, e uma chapa só não segura a que corre ao longo dela.");
    if (j.blockSteel && tensionMost > 0) out.notes.push_back("A armadura do bloco leva o arrancamento: pelo menos " + decimal(tensionMost * (two ? 2 : each) / (500e6 / 1.15) * 1e4, 2) + " cm² de CA-50 vertical junto a cada fileira de chumbadores, ancorada além do cone.");
    out.notes.push_back("Base calculada com " + mm(kGrout) + " de argamassa sob a placa e fck de " + decimal(j.fck / 1e6, 0) + " MPa no bloco. O bloco ou a sapata é verificado à parte.");

    const double rod = std::ceil((j.embedment + kGrout + j.plate + 2.5 * d) * 200 - 1e-6) / 200;
    out.bolts = j.anchors;
    if (j.anchors < 4) out.notes.push_back("Com dois chumbadores, o pilar precisa de escora ou estai até as vigas estarem montadas.");
    out.parts.push_back({Part::Kind::Anchor, "Chumbador " + size.name + " × " + mm(rod), steel.name, double(j.anchors), j.anchors * (7850 * area(d) * rod + 7850 * (3 * d * 3 * d * 0.0125 + 3 * 1.2 * area(d) * d)), 1});
    out.parts.push_back({Part::Kind::Plate, plateName(width, length, j.plate), plate.name, 1, plateMass(width, length, j.plate), 2});
    out.parts.push_back({Part::Kind::Weld, "Solda de filete " + mm(j.weld), j.electrode ? "E70XX" : "E60XX", 2 * (2 * p.bf - p.tw), 7850 * 2 * (2 * p.bf - p.tw) * j.weld * j.weld / 2, 3});
    out.parts.push_back({Part::Kind::Weld, "Solda de filete " + mm(j.webWeld), j.electrode ? "E70XX" : "E60XX", 2 * p.flat, 7850 * 2 * p.flat * j.webWeld * j.webWeld / 2, 4});
    if (j.lug > 0) out.parts.push_back({Part::Kind::Plate, plateName(j.lug, lugWide, j.plate), plate.name, 1, plateMass(j.lug, lugWide, j.plate), 5});
    if (crossed)  // a outra chapa da cruz, em duas partes
        for (const auto& [piece, number] : {std::pair{lugLong / 2 + lugAside - j.plate / 2, 6}, std::pair{lugLong / 2 - lugAside - j.plate / 2, 7}}) {
            if (number == 7 && lugAside <= 0) break;
            const int pieces = lugAside > 0 ? 1 : 2;
            out.parts.push_back({Part::Kind::Plate, plateName(j.lug, piece, j.plate), plate.name, double(pieces), pieces * plateMass(j.lug, piece, j.plate), number});
        }
    sheet.fact("Pressão que o concreto aguenta", decimal(limit / 1e6, 1) + " MPa");
    sheet.fact("Placa de base", mm(width) + " × " + mm(length) + " × " + mm(j.plate));
    sheet.fact("Maior tração num chumbador", kn(tensionMost));
    if (out.quick) return;

    using Ink = View::Ink;
    std::vector<Spot> spots;  // x na largura, y na altura do perfil
    if (two) spots = {{-j.gauge / 2, 0}, {j.gauge / 2, 0}};
    else
        for (double y : {-arm, arm})
            for (int i = 0; i < each; ++i) spots.push_back({-spread / 2 + i * j.gauge, y});
    View top{"PLACA DE BASE", {}, {}, {}, {}};
    top.lines.push_back(rectangle(Ink::Hidden, -j.blockX / 2, j.blockX / 2, -j.blockY / 2, j.blockY / 2));
    top.lines.push_back(rectangle(Ink::Plate, -width / 2, width / 2, -length / 2, length / 2));
    profileCut(top, p, 0, 0, false);
    for (const auto& q : spots) top.dots.push_back({q, d, true});
    if (j.lug > 0) top.lines.push_back(rectangle(Ink::Hidden, -lugWide / 2, lugWide / 2, lugAside - j.plate / 2, lugAside + j.plate / 2));
    if (crossed) top.lines.push_back(rectangle(Ink::Hidden, -j.plate / 2, j.plate / 2, -lugLong / 2, lugLong / 2));
    top.sizes.push_back({{-width / 2, -j.blockY / 2 - 0.03}, {width / 2, -j.blockY / 2 - 0.03}, millimetres(width), -1});
    top.sizes.push_back({{-j.blockX / 2 - 0.03, -length / 2}, {-j.blockX / 2 - 0.03, length / 2}, millimetres(length), 1});
    if (across > 1) top.sizes.push_back({{-spread / 2, j.blockY / 2 + 0.02}, {spread / 2, j.blockY / 2 + 0.02}, pitches(across, j.gauge), 1});
    if (arm > 0) top.sizes.push_back({{j.blockX / 2 + 0.03, -arm}, {j.blockX / 2 + 0.03, arm}, millimetres(2 * arm), -1});
    top.labels.push_back({spots.back(), {j.blockX / 2 + 0.05, j.blockY / 2 + 0.05}, "1: " + std::to_string(j.anchors) + " chumb. " + size.name});
    top.labels.push_back({{width / 2 - 0.01, -length / 2 + 0.01}, {j.blockX / 2 + 0.05, -j.blockY / 2 - 0.02}, "2: placa " + millimetres(j.plate)});
    View side{"ELEVAÇÃO", {}, {}, {}, {}};
    const double low = -kGrout, half = p.d / 2, deep = low - j.embedment;
    side.lines.push_back(rectangle(Ink::Plate, -length / 2, length / 2, 0, j.plate));
    side.lines.push_back(stroke(Ink::Hidden, {-length / 2, low}, {length / 2, low}));
    side.lines.push_back({Ink::Hidden, {{-j.blockY / 2, deep - 0.08}, {-j.blockY / 2, low}, {j.blockY / 2, low}, {j.blockY / 2, deep - 0.08}}, false});
    for (double x : {-half, -half + p.tf, half - p.tf, half}) side.lines.push_back(stroke(Ink::Profile, {x, j.plate}, {x, j.plate + 0.25}));
    for (double x : two ? std::vector<double>{0} : std::vector<double>{-arm, arm}) {
        side.lines.push_back(rectangle(Ink::Plate, x - d / 2, x + d / 2, deep, j.plate + 2.5 * d));
        side.lines.push_back(rectangle(Ink::Plate, x - 1.5 * d, x + 1.5 * d, deep, deep + 0.0125));
        side.lines.push_back(rectangle(Ink::Plate, x - 0.9 * d, x + 0.9 * d, j.plate, j.plate + d));
    }
    if (j.lug > 0) side.lines.push_back(rectangle(Ink::Plate, lugAside - j.plate / 2, lugAside + j.plate / 2, -j.lug, 0)), side.labels.push_back({{lugAside, -j.lug}, {j.blockY / 2 + 0.05, -j.lug}, (crossed ? (lugAside > 0 ? "5 a 7: barras em cruz " : "5 e 6: barras em cruz ") : "5: barra de cisalh. ") + millimetres(j.lug)});
    if (crossed) side.lines.push_back(rectangle(Ink::Plate, -lugLong / 2, lugLong / 2, -j.lug, 0));
    side.sizes.push_back({{-j.blockY / 2 - 0.03, deep}, {-j.blockY / 2 - 0.03, low}, millimetres(j.embedment), 1});
    side.labels.push_back({{half, j.plate}, {j.blockY / 2 + 0.05, j.plate + 0.12}, "3: mesas, filete " + millimetres(j.weld)});
    side.labels.push_back({{0, j.plate + 0.01}, {j.blockY / 2 + 0.05, j.plate + 0.05}, "4: alma, filete " + millimetres(j.webWeld)});
    out.views.push_back(top), out.views.push_back(side);

    const Frame at{m.point3d(j.node), bar.out, bar.axes.y, cross(bar.out, bar.axes.y)};
    at.box(out.blocks, -j.plate, 0, -length / 2, length / 2, -width / 2, width / 2);
    for (const auto& q : spots) at.bolt(out.blocks, 0, q.y, q.x, 0.6 * d, 0, -j.plate - kGrout - j.embedment, 2.5 * d), at.bolt(out.blocks, 0, q.y, q.x, d, 0, 0, d);
    if (j.lug > 0) at.box(out.blocks, -j.plate - j.lug, -j.plate, lugAside - j.plate / 2, lugAside + j.plate / 2, -lugWide / 2, lugWide / 2);
    if (crossed)  // em duas partes, uma de cada lado da atravessada
        for (const auto& [from, to] : {std::pair{-lugLong / 2, lugAside - j.plate / 2}, std::pair{lugAside + j.plate / 2, lugLong / 2}}) at.box(out.blocks, -j.plate - j.lug, -j.plate, from, to, -j.plate / 2, j.plate / 2);
}

// ------------------------------------------------------------------ emenda
void designSplice(const StructuralModel& m, const Joint& j, const Ends& ends, JointDesign& out, Sheet& sheet) {
    Bar beam, other;
    if (!barOf(m, j.bar, j.node, beam)) return out.errors.push_back("A barra não é de aço ou tem um perfil que esta ligação não atende. Terça de chapa dobrada usa o suporte de terça."), void();
    if (beam.p.family != Family::I) return out.errors.push_back("A emenda com chapas serve para perfis I, H e W."), void();
    const int opposite = oppositeOf(m, beam, j.node);
    if (!opposite || !barOf(m, opposite, j.node, other)) return out.errors.push_back("A emenda precisa de duas barras em linha neste nó."), void();
    const auto& p = beam.p;
    if (other.p.family != Family::I || std::abs(other.p.bf - p.bf) > 0.012 || std::abs(other.p.d - p.d) > 0.012) return out.errors.push_back("As duas barras precisam ter perfis da mesma altura e largura, com até 12 mm de diferença."), void();
    out.place = beam.name + " com " + other.name, out.bars = {beam.id, other.id};
    const auto f = fastenerOf(j);
    const auto plate = plateSteels()[static_cast<std::size_t>(j.steel)];
    const double width = j.width > 0 ? j.width : p.bf, dh = hole(f.d), dn = netHole(f.d), gap = 0.010, tf = std::min(p.tf, other.p.tf), tw = std::min(p.tw, other.p.tw);
    const double fy = std::min(beam.fy, other.fy), fu = std::min(beam.fu, other.fu);
    const int n = j.rows;
    const double half = (n - 1) * j.pitch + 2 * j.edge, length = 2 * half + gap, tall = (j.webRows - 1) * j.pitch + 2 * j.edge, clear = std::min(j.pitch - dh, j.edge - dh / 2);
    spacing(sheet, j, f, std::min({j.plate, j.webPlate, tf, tw}), true);
    sheet.size("Distância do parafuso à borda da mesa", (std::min(width, p.bf) - j.gauge) / 2, minimumEdge(f.d), true);
    sheet.size("Distância entre as colunas de parafusos na mesa", j.gauge, p.tw + 2 * std::max(beam.k - p.tf, 0.0) + 1.6 * f.d, true);
    sheet.size("Altura da chapa da alma", tall, p.d - 2 * beam.k, false);
    std::vector<Spot> web;
    for (int i = 0; i < j.webRows; ++i) web.push_back({0, i * j.pitch});
    const double arm = gap / 2 + j.edge;
    double largest = 0, cut = 0;
    const auto& mine = ends.at(beam.id, j.node);
    const auto& theirs = ends.at(other.id, j.node);
    for (std::size_t i = 0; i < mine.size(); ++i) {
        const auto& e = mine[i];
        const auto& where = e.name;
        const double moment = std::max(std::abs(e.mz), i < theirs.size() ? std::abs(theirs[i].mz) : 0), v = std::max(std::abs(e.vy), j.minimum ? kLeast : 0);
        const double force = moment / (p.d - tf) + std::abs(e.n) / 2;  // as mesas levam o momento e a normal
        largest = std::max(largest, moment), cut = std::max(cut, v);
        sheet.check("Parafusos das mesas, corte", force / (2 * n), f.shear, where);
        sheet.check("Mesa da viga, pressão dos parafusos", force / (2 * n), bearing(tf, fu, f.d, clear), where);
        sheet.check("Chapa da mesa, pressão dos parafusos", force / (2 * n), bearing(j.plate, plate.fu, f.d, clear), where);
        sheet.check("Chapa da mesa, escoamento", force, tensionYield(width * j.plate, plate.fy), where);
        sheet.check("Chapa da mesa, ruptura nos furos", force, tensionRupture((width - 2 * dn) * j.plate, plate.fu), where);
        const auto block = [&](double wide, double t, double y, double u) {
            const double gross = 2 * ((n - 1) * j.pitch + j.edge) * t;
            return blockShear(gross, gross - 2 * (n - 0.5) * dn * t, std::min(wide - j.gauge, j.gauge) * t - dn * t, 1, y, u);
        };
        sheet.check("Chapa da mesa, rasgamento", force, block(width, j.plate, plate.fy, plate.fu), where);
        sheet.check("Mesa da viga, rasgamento", force, block(p.bf, tf, fy, fu), where);
        const double slender = 0.65 * std::max(j.pitch, gap + 2 * j.edge) / (j.plate / std::sqrt(12.0)), reduced = slender / std::numbers::pi * std::sqrt(plate.fy / kModulus);
        sheet.check("Chapa da mesa, compressão", force, (slender <= 25 ? 1 : std::pow(0.658, reduced * reduced)) * tensionYield(width * j.plate, plate.fy), where);
        // Os furos na mesa tracionada diminuem o momento da viga.
        const double gross = p.bf * p.tf, net = (p.bf - 2 * dn) * p.tf, yt = beam.fy / beam.fu <= 0.8 ? 1 : 1.1;
        if (beam.fu * net < yt * beam.fy * gross) sheet.check("Viga com os furos da mesa, momento", moment, beam.fu * net / gross * p.wx / kGammaYield, where, Check::Unit::Moment);
        sheet.check("Parafusos da alma, corte", groupForce(web, 0, v, v * arm), 2 * f.shear, where);
        sheet.check("Alma da viga, pressão dos parafusos", groupForce(web, 0, v, v * arm), bearing(tw, fu, f.d, clear), where);
        sheet.check("Chapas da alma, pressão dos parafusos", groupForce(web, 0, v, v * arm), 2 * bearing(j.webPlate, plate.fu, f.d, clear), where);
        sheet.check("Chapas da alma, escoamento por corte", v, shearYield(2 * tall * j.webPlate, plate.fy), where);
        sheet.check("Chapas da alma, ruptura por corte", v, shearRupture(2 * (tall - j.webRows * dn) * j.webPlate, plate.fu), where);
    }
    out.notes.push_back("As chapas das mesas levam o momento e a força normal; as da alma, o cortante, com a excentricidade até os parafusos.");
    if (std::abs(other.p.d - p.d) > 0.002) out.notes.push_back("Os perfis têm alturas diferentes: use calço na mesa mais baixa.");
    const int flangeBolts = 8 * n, webBolts = 2 * j.webRows;
    out.bolts = flangeBolts + webBolts;
    out.parts.push_back({Part::Kind::Bolt, "Parafuso " + f.text, f.grade.name, double(out.bolts), flangeBolts * boltMass(f.d, tf + j.plate) + webBolts * boltMass(f.d, tw + 2 * j.webPlate), 1});
    out.parts.push_back({Part::Kind::Plate, plateName(width, length, j.plate), plate.name, 2, 2 * plateMass(width, length, j.plate), 2});
    const double webLong = 4 * j.edge + gap;
    out.parts.push_back({Part::Kind::Plate, plateName(webLong, tall, j.webPlate), plate.name, 2, 2 * plateMass(webLong, tall, j.webPlate), 3});
    sheet.fact("Momento e cortante de cálculo", decimal(largest / 1e3, 1) + " kN·m e " + kn(cut));
    sheet.fact("Força nas chapas das mesas", kn(largest / (p.d - tf)));
    if (out.quick) return;

    using Ink = View::Ink;
    View side{"ELEVAÇÃO", {}, {}, {}, {}}, top{"MESA, VISTA DE CIMA", {}, {}, {}, {}};
    const double far = length / 2 + 0.12, h = p.d / 2;
    for (double sign : {-1.0, 1.0}) {
        for (double y : {-h, -h + p.tf, h - p.tf, h}) side.lines.push_back(stroke(Ink::Profile, {sign * gap / 2, y}, {sign * far, y}));
        side.lines.push_back(stroke(Ink::Profile, {sign * gap / 2, -h}, {sign * gap / 2, h}));
        side.lines.push_back(rectangle(Ink::Plate, -length / 2, length / 2, sign > 0 ? h : -h - j.plate, sign > 0 ? h + j.plate : -h));
        for (int i = 0; i < j.webRows; ++i) side.dots.push_back({{sign * arm, (i - (j.webRows - 1) / 2.0) * j.pitch}, f.d, false});
        top.lines.push_back({Ink::Profile, {{sign * far, -p.bf / 2}, {sign * gap / 2, -p.bf / 2}, {sign * gap / 2, p.bf / 2}, {sign * far, p.bf / 2}}, false});
        for (int i = 0; i < n; ++i)
            for (double y : {-j.gauge / 2, j.gauge / 2}) top.dots.push_back({{sign * (gap / 2 + j.edge + i * j.pitch), y}, f.d, false});
        for (int i = 0; i < n; ++i)
            for (double y : {-1.0, 1.0}) side.lines.push_back(stroke(Ink::Axis, {sign * (gap / 2 + j.edge + i * j.pitch), y * (h - p.tf - 0.02)}, {sign * (gap / 2 + j.edge + i * j.pitch), y * (h + j.plate + 0.02)}));
    }
    side.lines.push_back(rectangle(Ink::Plate, -webLong / 2, webLong / 2, -tall / 2, tall / 2));
    side.sizes.push_back({{webLong / 2 + 0.03, -tall / 2}, {webLong / 2 + 0.03, tall / 2}, millimetres(tall), -1});
    side.labels.push_back({{length / 2 - 0.01, h + j.plate / 2}, {far + 0.03, h + 0.06}, "2: ch. mesa " + millimetres(j.plate)});
    side.labels.push_back({{webLong / 2, 0}, {far + 0.03, 0.0}, "3: 2 ch. alma " + millimetres(j.webPlate)});
    side.labels.push_back({{arm, -(j.webRows - 1) / 2.0 * j.pitch}, {far + 0.03, -h * 0.5}, "1: " + std::to_string(webBolts) + " paraf. na alma"});
    top.lines.push_back(rectangle(Ink::Plate, -length / 2, length / 2, -width / 2, width / 2));
    top.sizes.push_back({{-length / 2, -p.bf / 2 - 0.03}, {length / 2, -p.bf / 2 - 0.03}, millimetres(length), -1});
    top.sizes.push_back({{length / 2 + 0.03, -j.gauge / 2}, {length / 2 + 0.03, j.gauge / 2}, millimetres(j.gauge), -1});
    if (n > 1) top.sizes.push_back({{gap / 2 + j.edge, p.bf / 2 + 0.02}, {gap / 2 + j.edge + (n - 1) * j.pitch, p.bf / 2 + 0.02}, pitches(n, j.pitch), 1});
    top.labels.push_back({{-gap / 2 - j.edge, j.gauge / 2}, {far + 0.03, p.bf / 2 + 0.05}, "1: " + std::to_string(4 * n) + " paraf. " + f.text + " por mesa"});
    out.views.push_back(side), out.views.push_back(top);

    const Frame at{m.point3d(j.node), beam.out, beam.axes.y, cross(beam.out, beam.axes.y)};
    for (double sign : {-1.0, 1.0}) {
        at.box(out.blocks, -length / 2, length / 2, sign > 0 ? h : -h - j.plate, sign > 0 ? h + j.plate : -h, -width / 2, width / 2);
        at.box(out.blocks, -webLong / 2, webLong / 2, -tall / 2, tall / 2, sign > 0 ? p.tw / 2 : -p.tw / 2 - j.webPlate, sign > 0 ? p.tw / 2 + j.webPlate : -p.tw / 2);
        for (double end : {-1.0, 1.0}) {
            for (int i = 0; i < n; ++i)
                for (double z : {-j.gauge / 2, j.gauge / 2}) at.bolt(out.blocks, end * (gap / 2 + j.edge + i * j.pitch), 0, z, f.d, 1, sign > 0 ? h + j.plate : -h - j.plate, sign > 0 ? h + j.plate + 0.65 * f.d : -h - j.plate - 0.65 * f.d);
            for (int i = 0; i < j.webRows; ++i) at.bolt(out.blocks, end * arm, (i - (j.webRows - 1) / 2.0) * j.pitch, 0, f.d, 2, sign * (p.tw / 2 + j.webPlate), sign * (p.tw / 2 + j.webPlate + 0.65 * f.d));
        }
    }
}

// ------------------------------------------------------------------ nó com chapa gusset
double turn(const Spot& o, const Spot& a, const Spot& b) { return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x); }
std::vector<Spot> hull(std::vector<Spot> points) {
    std::sort(points.begin(), points.end(), [](const Spot& a, const Spot& b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
    std::vector<Spot> out(2 * points.size());
    std::size_t k = 0;
    for (std::size_t i = 0; i < points.size(); ++i) {
        while (k >= 2 && turn(out[k - 2], out[k - 1], points[i]) <= 0) --k;
        out[k++] = points[i];
    }
    for (std::size_t i = points.size() - 1, low = k + 1; i-- > 0;) {
        while (k >= low && turn(out[k - 2], out[k - 1], points[i]) <= 0) --k;
        out[k++] = points[i];
    }
    out.resize(k > 1 ? k - 1 : k);
    return out;
}

bool openU(const Profile& p) { return p.family == Family::Channel || (p.family == Family::Folded && !p.zed && !p.hat && !p.tube); }

double chordCentre(const Profile& p) {
    if (p.family == Family::Folded) return sections::propertiesOf(metal::cold::foldedOf(p)).centre;
    const double web = p.d - 2 * p.tf;
    return (p.tf * p.bf * p.bf + web * p.tw * p.tw / 2) / p.area;
}

// Quem chega ao nó na linha da terça e a viga em que o suporte é soldado.
struct PurlinSeat {
    std::vector<Bar> ends;   // a da ligação e, se houver, a do outro lado
    Bar beam;
    bool sheet = false;      // a viga é de chapa dobrada (o banzo de uma tesoura)
    bool lying = false;      // com a alma deitada, virada para cima
    double top = 0;          // do eixo da viga à face em que o suporte é soldado
    double across = 0, depth = 0;  // largura dessa face, ao longo da terça, e altura da viga
    bool through = false;    // a mesma terça passa pelo nó
    bool girt = false;       // longarina em pilar de aço: a "viga" é ele, e "para cima" é para fora da parede
    bool fitted = false;     // e chega pelo lado da alma: a chapa encaixa entre as duas mesas
    int column = 0;          // longarina: o pilar de concreto em que a chapa é chumbada; a "viga" é essa chapa
    double face = 0, deep = 0;  // dele: largura da face e profundidade, atravessada à parede
    std::string error;
};
// O pilar de concreto que passa ou acaba no nó; 0 se não há.
int concreteColumn(const StructuralModel& m, int node) {
    for (int id : m.elementsOf(node)) {
        if (metal::isSteel(m, id) || !m.vertical(id)) continue;
        const auto section = m.sections().find(m.elements().at(id).section);
        if (section != m.sections().end() && !section->second.dimensions.empty() && (section->second.shape == "rectangle" || section->second.shape == "square" || section->second.shape == "circle")) return id;
    }
    return 0;
}
// Barra de chapa dobrada deitada com a alma na horizontal: a altura do perfil trabalha contra o vento da parede.
bool lyingGirt(const Bar& b) { return std::abs(b.axes.x.z) < 0.2 && std::abs(b.axes.y.z) < 0.1; }
bool foldedBar(const StructuralModel& m, int id) {
    const auto section = m.sections().find(m.elements().at(id).section);
    return section != m.sections().end() && sections::isFolded(section->second.shape);
}
PurlinSeat purlinSeat(const StructuralModel& m, int node, int bar) {
    PurlinSeat out;
    Bar own;
    if (!barOf(m, bar, node, own, true) || own.p.hat || own.p.tube) return out.error = "O suporte de terça é para terça de chapa dobrada (Ue, U ou Ze).", out;
    out.ends.push_back(own);
    if (lyingGirt(own) && concreteColumn(m, node)) return out.error = "Longarina em pilar de concreto usa o suporte de longarina.", out;
    double most = 0;
    for (int id : steelAt(m, node)) {
        if (id == bar) continue;
        Bar other;
        if (lyingGirt(own) && m.vertical(id) && barOf(m, id, node, other)) {
            if (other.p.family != Family::I) continue;
            out.girt = true, out.fitted = std::abs(dot(other.axes.y, own.axes.y)) < 0.7, most = 1e9, out.beam = other;
            out.top = (out.fitted ? other.p.bf : other.p.d) / 2, out.across = out.fitted ? other.p.d - 2 * other.p.tf : other.p.bf, out.depth = 2 * out.top;
            continue;
        }
        if (barOf(m, id, node, other, true)) {
            if (dot(other.out, own.out) < -0.999) out.ends.push_back(other);
            continue;
        }
        if (!barOf(m, id, node, other) || other.p.family == Family::Angle || other.p.family == Family::Pipe) continue;
        if (std::abs(other.axes.x.z) > 0.7 || std::abs(dot(other.out, own.out)) > 0.2 || other.p.d <= most) continue;
        most = other.p.d, out.beam = other;
        out.top = other.p.d / 2, out.across = other.p.bf, out.depth = other.p.d;
    }
    // Sem perfil laminado ou soldado, o banzo de chapa dobrada que passa ou acaba no nó: o mais deitado.
    double flat = 0.7;
    for (int id : out.beam.id ? std::vector<int>{} : steelAt(m, node)) {
        Bar other;
        if (id == bar || !barOf(m, id, node, other, true) || std::abs(dot(other.out, own.out)) > 0.2 || std::abs(other.axes.x.z) > flat || other.p.zed) continue;
        const bool lying = std::abs(other.axes.z.z) > std::abs(other.axes.y.z);
        if (lying && (other.p.hat || (!other.p.tube && other.axes.z.z > 0))) continue;  // aberto para cima
        const double centre = sections::propertiesOf(metal::cold::foldedOf(other.p)).centre;
        flat = std::abs(other.axes.x.z) - 0.01, out.beam = other, out.sheet = true, out.lying = lying;
        out.top = lying ? centre : other.p.hat ? centre : other.p.d / 2, out.across = lying ? other.p.d : other.p.bf, out.depth = lying ? other.p.bf : other.p.d;
    }
    if (out.beam.id == 0) return out.error = "Não há viga de aço atravessada neste nó em que soldar o suporte da terça, com a face de cima fechada.", out;
    if (std::abs(own.axes.x.z) > 0.2) return out.error = "O suporte de terça é para barra deitada.", out;
    if (out.ends.size() == 2) {
        const auto &a = m.elements().at(out.ends[0].id), &b = m.elements().at(out.ends[1].id);
        const auto released = [&](const model::Element& e) { return ((e.start == node ? e.releaseStart : e.releaseEnd) & model::kReleaseMoment) != 0; };
        out.through = a.section == b.section && !released(a) && !released(b) && !m.hinges().count(node);
    }
    return out;
}

// Longarina que chega ao pilar de concreto, por fora dele. A chapa chumbada na face faz o papel da mesa da viga; "para cima" é para fora da parede.
PurlinSeat girtSeat(const StructuralModel& m, const Joint& j) {
    PurlinSeat out;
    Bar own;
    if (!barOf(m, j.bar, j.node, own, true) || own.p.hat || own.p.tube) return out.error = "O suporte de longarina é para perfil de chapa dobrada (Ue, U ou Ze).", out;
    if (!lyingGirt(own)) return out.error = "A longarina precisa estar deitada, com a alma na horizontal (giro de 90°): a altura do perfil é que resiste ao vento.", out;
    out.column = concreteColumn(m, j.node);
    if (!out.column) return out.error = "Não há pilar de concreto retangular, quadrado ou circular neste nó em que chumbar o suporte.", out;
    out.ends.push_back(own);
    for (int id : steelAt(m, j.node))
        if (Bar other; id != j.bar && barOf(m, id, j.node, other, true) && dot(other.out, own.out) < -0.999) out.ends.push_back(other);
    const auto& section = m.sections().at(m.elements().at(out.column).section);
    const auto axes = solver::localAxes(m, out.column);
    const double wide = section.dimensions[0], tall = section.shape == "rectangle" ? section.dimensions[1] : wide;
    const bool strong = std::abs(dot(axes.y, own.axes.y)) > 0.7;  // a altura da seção atravessa a parede
    out.deep = strong ? tall : wide, out.face = strong ? wide : tall;
    auto& plate = out.beam;
    plate.id = out.column, plate.name = m.elementName(out.column), plate.section = section.name;
    const auto steel = plateSteels()[static_cast<std::size_t>(j.steel)];
    plate.fy = steel.fy, plate.fu = steel.fu;
    plate.p.tf = plate.p.tw = j.webPlate, plate.p.d = out.deep, plate.p.bf = out.face;
    plate.axes.x = {0, 0, 1}, plate.axes.y = own.axes.y, plate.axes.z = cross(plate.axes.x, plate.axes.y);
    out.top = out.deep / 2 + j.webPlate, out.across = out.face, out.depth = out.deep;
    if (out.ends.size() == 2) {
        const auto &a = m.elements().at(out.ends[0].id), &b = m.elements().at(out.ends[1].id);
        const auto released = [&](const model::Element& e) { return ((e.start == j.node ? e.releaseStart : e.releaseEnd) & model::kReleaseMoment) != 0; };
        out.through = a.section == b.section && !released(a) && !released(b) && !m.hinges().count(j.node);
    }
    return out;
}
PurlinSeat seatOf(const StructuralModel& m, const Joint& j) { return j.kind == JointKind::Girt ? girtSeat(m, j) : purlinSeat(m, j.node, j.bar); }

// ------------------------------------------------------------------ nó de treliça com as barras soldadas dentro do banzo U
struct TrussNode {
    Bar chord;                    // o U em que as outras entram
    int beyond = 0;               // o mesmo banzo do outro lado
    std::vector<Bar> braces;      // diagonais e montantes
    std::vector<Bar> peers;       // outro banzo que acaba aqui (cumeeira, apoio)
    std::string error;
};
bool anyBar(const StructuralModel& m, int id, int node, Bar& out) { return barOf(m, id, node, out) || barOf(m, id, node, out, true); }

TrussNode trussNode(const StructuralModel& m, int node) {
    TrussNode out;
    std::vector<Bar> all;
    for (int id : steelAt(m, node))
        if (Bar b; anyBar(m, id, node, b) && openU(b.p) && !(b.p.lip > 0)) all.push_back(b);  // com enrijecedor na borda, nada entra no U
    // O banzo: o U mais alto que tem outra barra no plano das mesas dele.
    const auto inPlane = [](const Bar& chord, const Bar& b) { return std::abs(dot(b.out, chord.axes.y)) < 0.02; };
    int best = -1;
    double most = 0;
    for (std::size_t i = 0; i < all.size(); ++i) {
        int inside = 0, beyond = 0;
        bool fits = false;  // há alguma com a altura atravessada, como a de uma diagonal; a terça deitada por cima não conta
        for (const auto& b : all) {
            if (b.id == all[i].id || !inPlane(all[i], b)) continue;
            if (dot(b.out, all[i].out) < -0.999) ++beyond;
            else if (b.p.d < all[i].p.d - 1e-6) ++inside, fits = fits || std::abs(dot(b.axes.y, all[i].axes.y)) > 0.98;
        }
        if (!inside) continue;
        if (const double rank = all[i].p.d + (beyond ? 1e-3 : 0) + (fits ? 10 : 0); rank > most) most = rank, best = static_cast<int>(i);
    }
    if (best < 0) return out.error = "Não há banzo em U com diagonais mais estreitas, no plano das mesas dele, neste nó.", out;
    out.chord = all[static_cast<std::size_t>(best)];
    for (const auto& b : all) {
        if (b.id == out.chord.id || !inPlane(out.chord, b)) continue;
        if (dot(b.out, out.chord.out) < -0.999) out.beyond = b.id;
        else if (b.p.d < out.chord.p.d - 1e-6) out.braces.push_back(b);
        else out.peers.push_back(b);
    }
    return out;
}
// O U em cuja quina cabe o gusset de um contravento: o mais largo com a alma no plano da diagonal; -1 se não há.
int edgeOf(const std::vector<Bar>& all, const Bar& tie) {
    int out = -1;
    double wide = 0;
    for (std::size_t i = 0; i < all.size(); ++i)
        if (const auto& b = all[i]; b.id != tie.id && b.p.family == Family::Folded && openU(b.p) && !(b.p.lip > 0) && b.p.d > wide && std::abs(dot(tie.out, b.axes.z)) < 0.03 && std::abs(dot(tie.out, b.out)) < 0.95) wide = b.p.d, out = static_cast<int>(i);
    return out;
}
// O pilar I em pé que recebe uma diagonal quase deitada; -1 se não há.
int levelOn(const std::vector<Bar>& all, const Bar& tie) {
    for (std::size_t i = 0; i < all.size(); ++i)
        if (const auto& b = all[i]; b.id != tie.id && b.p.family == Family::I && std::abs(b.axes.x.z) > 0.99 && std::abs(tie.out.z) < 0.5 && std::abs(dot(tie.out, b.axes.z)) > 0.2) return static_cast<int>(i);
    return -1;
}
// Do pilar à ponta da diagonal, fora das mesas dele.
double levelStart(const Bar& post, const Bar& tie) {
    const double up = std::abs(dot(tie.out, post.axes.z)), along = std::sqrt(std::max(0.0, 1 - up * up));
    return (post.p.bf / 2 + 0.012 + tie.p.d / 2 * along) / up;
}
// Do eixo do U ao meio da alma dele.
Point3 webOf(const Bar& b) { return times(b.axes.z, b.p.tw / 2 - chordCentre(b.p)); }

void designGusset(const StructuralModel& m, const Joint& j, const Ends& ends, JointDesign& out, Sheet& sheet) {
    std::vector<Bar> all, braces;
    // Num contravento, os banzos da tesoura entram mesmo com a terça por cima: é neles que a chapa é soldada.
    std::set<int> chords;
    if (j.bar && m.elements().count(j.bar) && m.elements().at(j.bar).steel.tie)
        if (const auto truss = trussNode(m, j.node); truss.error.empty()) {
            chords = {truss.chord.id, truss.beyond};
            for (const auto& b : truss.peers) chords.insert(b.id);
        }
    for (int id : steelAt(m, j.node))
        if (Bar b; barOf(m, id, j.node, b) || (barOf(m, id, j.node, b, true) && (chords.count(id) || !purlinSeat(m, j.node, id).error.empty()))) all.push_back(b);  // a terça passa por cima
    const auto slim = [](const Profile& p) { return p.family == Family::Angle || openU(p); };  // o que se parafusa na chapa
    const auto across = [&](const Bar& b) {  // a barra do outro lado do nó, na mesma linha
        for (const auto& o : all)
            if (o.id != b.id && dot(o.out, b.out) < -0.999) return o.id;
        return 0;
    };
    // Banzo: a maior peça que não é cantoneira nem U; numa treliça só de cantoneiras, as duas em linha.
    int chord = -1;
    for (std::size_t i = 0; i < all.size(); ++i)
        if (!slim(all[i].p) && (chord < 0 || all[i].p.d > all[static_cast<std::size_t>(chord)].p.d)) chord = static_cast<int>(i);
    for (std::size_t i = 0; chord < 0 && i < all.size(); ++i)
        if (across(all[i])) chord = static_cast<int>(i);
    bool level = false;  // chapa deitada entre as mesas do pilar
    bool flush = false;  // chapa no plano da alma de um U, soldada na quina dele
    // Gusset de um plano só: a peça em que a chapa encosta de frente, com a diagonal no plano de um dos eixos dela
    // (a do telhado vai na viga do pórtico; a da lateral, no pilar).
    if (const auto chosen = std::find_if(all.begin(), all.end(), [&](const Bar& b) { return b.id == j.bar; }); j.bar) {
        if (chosen == all.end() || !slim(chosen->p)) return out.errors.push_back("No gusset de um plano só, a barra precisa ser uma das diagonais (cantoneira ou U) do nó."), void();
        double best = 1;
        for (std::size_t i = 0; i < all.size(); ++i) {
            if (slim(all[i].p)) continue;
            const double off = std::min(std::abs(dot(chosen->out, all[i].axes.y)), std::abs(dot(chosen->out, all[i].axes.z)));
            const bool better = off < best - 0.02 || (off < best + 0.02 && chord >= 0 && all[i].p.d > all[static_cast<std::size_t>(chord)].p.d);
            if (better && std::abs(dot(chosen->out, all[i].out)) < 0.98) best = std::min(best, off), chord = static_cast<int>(i);
        }
        // Contravento sem peça laminada no plano dele: a quina de um U (banzo ou montante de tesoura), com a chapa no plano da alma.
        if (best > 0.1 && m.elements().at(j.bar).steel.tie) {
            // No topo de um pilar de aço, o contravento do telhado vai à alma dele, com a chapa deitada entre as duas mesas.
            if (const int post = levelOn(all, *chosen); post >= 0) chord = post, level = true;
            else if (const int edge = edgeOf(all, *chosen); edge >= 0) chord = edge, flush = true;
        }
    }
    // Na quebra do banzo (a cumeeira da tesoura de banzos paralelos) nenhum dos dois segue em linha: vale o mais largo.
    bool bent = false;
    if (const auto chosen = std::find_if(all.begin(), all.end(), [&](const Bar& b) { return b.id == j.bar; }); chord < 0 && chosen != all.end())
        for (std::size_t i = 0; i < all.size(); ++i)
            if (const auto& b = all[i]; b.id != j.bar && openU(b.p) && std::abs(dot(chosen->out, b.out)) < 0.3 && std::abs(b.out.z) < 0.6 && (chord < 0 || b.p.d > all[static_cast<std::size_t>(chord)].p.d)) chord = static_cast<int>(i), bent = true;
    // Mão-francesa que chega de través no banzo de uma tesoura: a chapa encosta na mesa do montante, que está no plano dela.
    double crossed = 0;  // até onde o banzo ocupa a mesa do montante
    if (const auto chosen = std::find_if(all.begin(), all.end(), [&](const Bar& b) { return b.id == j.bar; });
        chosen != all.end() && chord >= 0 && openU(all[static_cast<std::size_t>(chord)].p) && std::abs(dot(chosen->out, all[static_cast<std::size_t>(chord)].out)) < (bent ? 0.3 : 0.02)) {
        const Bar& across = all[static_cast<std::size_t>(chord)];
        int post = -1;
        double best = 0.98;
        for (std::size_t i = 0; i < all.size(); ++i) {
            const double line = dot(chosen->out, all[i].out);
            if (static_cast<int>(i) == chord || all[i].id == chosen->id || !openU(all[i].p) || std::abs(line) > 0.95) continue;
            if (const double facing = std::abs(dot(chosen->out, all[i].axes.y)) / std::sqrt(1 - line * line); facing > best) best = facing, post = static_cast<int>(i);
        }
        if (post >= 0) crossed = (dot(across.axes.z, all[static_cast<std::size_t>(post)].out) > 0 ? across.p.bf - chordCentre(across.p) : chordCentre(across.p)) + 0.005, chord = post;
    }
    // Na ponta do U, a chapa começa depois da outra peça que ocupa o nó: o banzo.
    if (flush) {
        const Bar& edge = all[static_cast<std::size_t>(chord)];
        for (const auto& b : all)
            if (openU(b.p) && b.p.d > edge.p.d && std::abs(dot(b.out, edge.out)) < 0.5) crossed = std::max(crossed, (dot(b.axes.z, edge.out) > 0 ? b.p.bf - chordCentre(b.p) : chordCentre(b.p)) + 0.005);
    }
    if (chord < 0) return out.errors.push_back("A chapa gusset precisa de uma peça contínua neste nó (banzo, viga ou pilar) em que ser soldada."), void();
    const Bar main = all[static_cast<std::size_t>(chord)];
    const int beyond = across(main);
    for (const auto& b : all)
        if (b.id != main.id && b.id != beyond && slim(b.p)) braces.push_back(b);
    if (j.bar) {
        std::stable_partition(braces.begin(), braces.end(), [&](const Bar& b) { return b.id == j.bar; });
        const Point3 side = cross(level ? main.axes.z : main.axes.x, braces.front().out);
        const double size = std::sqrt(dot(side, side));
        std::erase_if(braces, [&](const Bar& b) { return size > 1e-6 && std::abs(dot(b.out, side)) > 0.02 * size; });
    }
    if (braces.empty()) return out.errors.push_back("Não há cantoneira nem U chegando a este nó para parafusar no gusset."), void();
    // O plano: a linha do banzo e a primeira diagonal.
    const Point3 along = [&] {
        if (!level) return main.axes.x;
        const Point3 v = plus(braces[0].out, times(main.axes.z, -dot(braces[0].out, main.axes.z)));
        const double l = std::sqrt(dot(v, v));
        return l > 1e-6 ? times(v, 1 / l) : main.axes.y;
    }();
    Point3 up = plus(braces[0].out, times(along, -dot(braces[0].out, along)));
    const double size = std::sqrt(dot(up, up));
    if (size < 0.05) return out.errors.push_back("A diagonal é paralela à peça em que a chapa seria soldada."), void();
    up = times(up, 1 / size);
    const Point3 normal = cross(along, up);
    std::string names;
    for (const auto& b : braces) {
        if (std::abs(dot(b.out, normal)) > 0.02) return out.errors.push_back("As barras deste nó não estão num plano só: faça uma ligação em cada plano, com o nome de uma diagonal dele."), void();
        names += (names.empty() ? "" : ", ") + b.name, out.bars.push_back(b.id);
    }
    out.place = names + " em " + main.name, out.bars.push_back(main.id);
    const auto f = fastenerOf(j);
    const auto plate = plateSteels()[static_cast<std::size_t>(j.steel)];
    const double t = j.plate, dh = hole(f.d), dn = netHole(f.d), fw = electrode(j.electrode);
    const double face = level ? main.p.tw / 2 : std::abs(dot(up, main.axes.y)) > 0.7 ? main.p.d / 2 : main.p.family == Family::Box || main.p.tube ? main.p.bf / 2 : main.p.tw / 2;
    const double wall = level ? main.p.tw : std::abs(dot(up, main.axes.y)) > 0.7 || main.p.family == Family::Box || main.p.tube ? main.p.tf : main.p.tw;
    spacing(sheet, j, f, t, true);
    welds(sheet, "do gusset", j.weld, std::min(t, wall), 1);
    out.views.push_back({"NÓ", {}, {}, {}, {}});
    auto& view = out.views.front();
    using Ink = View::Ink;
    const Point3 rise = level ? Point3{0, 0, kLevel} : flush ? webOf(main) : landing(m, braces.front().id, j.node);  // a terça passa por cima do banzo
    const Frame at{plus(m.point3d(j.node), rise), along, up, normal};
    int total = 0;
    double boltMassSum = 0, weldLength = 0;
    double left = 1e30, right = -1e30, high = 0, low = 0;
    Spot centre;  // de uma das chapas, para a chamada
    for (double sign : {1.0, -1.0}) {
        struct Placed {
            const Bar* bar;
            Spot u;          // direção no plano
            int bolts = 2;
            double half = 0, start = 0, end = 0;
        };
        std::vector<Placed> side;
        for (const auto& b : braces) {
            const Spot u{dot(b.out, along), dot(b.out, up)};
            if (u.y * sign > 0.05) side.push_back({&b, u, 2, b.p.d / 2, 0, 0});
        }
        if (side.empty()) continue;
        for (auto& q : side) {
            const auto& p = q.bar->p;
            // Afastamento do nó para não bater nas outras barras.
            for (const auto& o : all) {
                if (o.id == q.bar->id || std::abs(dot(o.out, normal)) > 0.3) continue;  // fora do plano da chapa
                for (double way : {1.0, -1.0}) {
                    if (way < 0 && o.id != main.id) continue;
                    const Spot w{way * dot(o.out, along), way * dot(o.out, up)};
                    const double cosine = q.u.x * w.x + q.u.y * w.y, sine = std::abs(q.u.x * w.y - q.u.y * w.x);
                    if (sine < 0.05 || cosine < -0.3) continue;
                    const double other = o.id == main.id ? face : slim(o.p) ? o.p.d / 2 : (std::abs(dot(normal, o.axes.z)) > 0.7 ? o.p.d : o.p.bf) / 2;
                    q.start = std::max(q.start, (q.half * cosine + other + 0.012) / sine);
                }
            }
            if (level) q.start = std::max(q.start, levelStart(main, *q.bar));
            q.start = std::ceil(std::max(q.start, 0.0) * 200) / 200;
            // Parafusos: os que o maior esforço pede, dos dois lados da chapa e da barra.
            const bool tie = m.elements().at(q.bar->id).steel.tie;
            const double thick = p.family == Family::Channel ? p.tw : p.tf;
            const bool thin = p.family == Family::Folded;  // regras de chapa fina (NBR 14762)
            const double free1 = std::min(j.pitch - dh, j.edge - dh / 2), press = thin ? thinBearing(thick, q.bar->fu, f.d, free1) : bearing(thick, q.bar->fu, f.d, free1);
            double most = 0;
            for (const auto& e : ends.at(q.bar->id, j.node)) most = std::max(most, std::abs(e.n) * (tie ? 2 : 1));
            const double one = std::min({f.shear, press, bearing(t, plate.fu, f.d, std::min(j.pitch - dh, j.edge - dh / 2))});
            q.bolts = std::clamp(static_cast<int>(std::ceil(most / one - 1e-6)), std::max(j.rows, 2), 14);
            const double span = (q.bolts - 1) * j.pitch;
            q.end = q.start + span + 2 * j.edge;
            const double centre = thin ? chordCentre(p) - p.tw / 2 : p.family == Family::Angle ? (p.d * p.d + p.d * p.tw - p.tw * p.tw) / (2 * (2 * p.d - p.tw)) : p.wy > 0 ? p.bf - p.iy / p.wy : 0;
            const double ct = thin ? std::clamp(1 - 1.2 * centre / span, 0.4, 0.9) : std::clamp(1 - centre / span, 0.3, 0.9), net = (p.area - dn * thick) * ct;
            const double whitmore = 2 * span * std::tan(std::numbers::pi / 6);
            const double free = std::max(q.start + j.edge - face / std::max(std::abs(q.u.y), 0.2), 0.02);  // do banzo ao primeiro parafuso
            const std::string who = q.bar->name;
            sheet.size(who + ", distância do parafuso à borda da aba", p.d / 2, minimumEdge(f.d), true);
            for (const auto& e : ends.at(q.bar->id, j.node)) {
                const double n = tie ? 2 * std::abs(e.n) : std::abs(e.n);
                const bool pulls = tie || e.n > 0;
                const auto& where = e.name;
                sheet.check(who + ", parafusos, corte", n / q.bolts, f.shear, where);
                sheet.check(who + ", pressão dos parafusos na barra", n / q.bolts, press, where);
                sheet.check(who + ", pressão dos parafusos no gusset", n / q.bolts, bearing(t, plate.fu, f.d, std::min(j.pitch - dh, j.edge - dh / 2)), where);
                sheet.check(who + ", gusset na largura de Whitmore, escoamento", n, tensionYield(std::max(whitmore, 2 * minimumEdge(f.d)) * t, plate.fy), where);
                if (pulls) {
                    sheet.check(who + ", ruptura na seção dos furos (Ct " + written(ct, 2) + ")", n, thin ? thinRupture(net, 1, q.bar->fu) : tensionRupture(net, q.bar->fu), where);
                    const double gross = (span + j.edge) * thick;
                    sheet.check(who + ", rasgamento da barra", n, (thin ? 1.35 / 1.65 : 1) * blockShear(gross, gross - (q.bolts - 0.5) * dn * thick, (p.d / 2 - 0.5 * dn) * thick, 1, q.bar->fy, q.bar->fu), where);
                    sheet.check(who + ", gusset na largura de Whitmore, ruptura", n, tensionRupture((std::max(whitmore, 2 * minimumEdge(f.d)) - dn) * t, plate.fu), where);
                } else {
                    const double slender = 0.65 * free / (t / std::sqrt(12.0)), reduced = slender / std::numbers::pi * std::sqrt(plate.fy / kModulus);
                    const double chi = reduced <= 1.5 ? std::pow(0.658, reduced * reduced) : 0.877 / (reduced * reduced);
                    sheet.check(who + ", gusset, flambagem", n, chi * tensionYield(std::max(whitmore, 2 * minimumEdge(f.d)) * t, plate.fy), where);
                }
            }
            total += q.bolts, boltMassSum += q.bolts * boltMass(f.d, thick + t);
        }
        // Contorno: as pontas das barras e o pé na face do banzo.
        std::vector<Spot> points;
        double x0 = 1e30, x1 = -1e30;
        for (const auto& q : side) {
            const Spot n{-q.u.y, q.u.x};
            for (double s : {-1.0, 1.0}) points.push_back({q.u.x * q.end + s * n.x * (q.half + 0.005), q.u.y * q.end + s * n.y * (q.half + 0.005)});
            const double foot = q.u.x * face / std::abs(q.u.y), reach = (q.half + 0.02) / std::abs(q.u.y);
            x0 = std::min(x0, foot - reach), x1 = std::max(x1, foot + reach);
        }
        // Outra peça grande no nó (o pilar junto à viga): a chapa começa na face dela.
        // Nesse caso ela só cresce para o outro lado, até onde a barra acaba.
        const double away = side.front().u.x > 0 ? 1 : -1;
        // A peça que acaba no nó (o pé do pilar, sobre a placa de base) também limita: a chapa não passa da ponta dela.
        const double stop = level || beyond || dot(main.out, along) * away < 0 ? -1 : crossed > 0 ? crossed : m.supports().count(j.node) || concreteColumn(m, j.node) ? 0.020 : 0;
        bool blocked = stop >= 0;
        if (blocked) (away > 0 ? x0 : x1) = away > 0 ? std::max(x0, stop) : std::min(x1, -stop);
        for (const auto& o : all) {
            if (o.id == main.id || o.id == beyond || slim(o.p) || dot(o.out, up) * sign < 0.7) continue;
            const double block = (std::abs(dot(normal, o.axes.z)) > 0.7 ? o.p.d : o.p.bf) / 2;
            (away > 0 ? x0 : x1) = away > 0 ? std::max(x0, block) : std::min(x1, -block), blocked = true;
        }
        const double least = std::max(j.width, 0.05);
        if (level) x0 = -(main.p.d / 2 - main.p.tf), x1 = -x0;
        else if (blocked) {
            const double end = j.width > 0 ? 0 : std::abs(side.front().u.x) * side.front().end;
            if (away > 0) x1 = std::max({x1, x0 + least, end});
            else x0 = std::min({x0, x1 - least, -end});
        } else if (x1 - x0 < least) {
            const double grow = (least - (x1 - x0)) / 2;
            x0 -= grow, x1 += grow;
        }
        points.push_back({x0, sign * face}), points.push_back({x1, sign * face});
        for (auto& q : points) q.y = sign > 0 ? std::max(q.y, face) : std::min(q.y, -face);
        const auto shape = hull(points);
        const double weld = x1 - x0, middle = (x0 + x1) / 2;
        const std::size_t cases = ends.at(side.front().bar->id, j.node).size();
        for (std::size_t i = 0; i < cases; ++i) {
            double fx = 0, fy = 0;
            for (const auto& q : side) {
                const auto& own = ends.at(q.bar->id, j.node);
                if (i < own.size()) {
                    const bool tie = m.elements().at(q.bar->id).steel.tie;
                    const double n = tie ? 2 * std::abs(own[i].n) : own[i].n;
                    fx += n * q.u.x, fy += n * q.u.y;
                }
            }
            const auto& where = ends.at(side.front().bar->id, j.node)[i].name;
            const double moment = std::abs(fx) * face + std::abs(fy * middle);
            const double per = std::hypot(fx / (2 * weld), std::abs(fy) / (2 * weld) + 3 * moment / (weld * weld));
            sheet.check("Solda do gusset (por mm)", per / 1000, fillet(j.weld, fw) / 1000, where);
            const double cut = fx / shearYield(weld * t, plate.fy), axial = fy / tensionYield(weld * t, plate.fy), bent = moment / (t * weld * weld / 4 * plate.fy / kGammaYield);
            sheet.check("Gusset junto à solda", std::hypot(std::abs(axial) + bent, cut), 1, where, Check::Unit::Plain);
            sheet.check("Parede da peça soldada (por mm)", per / 1000, (main.p.family == Family::Folded ? thinFillet(wall, 25 * wall, main.fu, 1, fw) / (25 * wall) : 0.6 * main.fu * wall / kGammaRupture) / 1000, where);
        }
        weldLength += 2 * weld;
        double x = 0;
        for (std::size_t i = 0; i < shape.size(); ++i) x += (shape[i].x * shape[(i + 1) % shape.size()].y - shape[(i + 1) % shape.size()].x * shape[i].y) / 2;
        double a0 = 1e30, a1 = -1e30, b0 = 1e30, b1 = -1e30;
        for (const auto& q : shape) a0 = std::min(a0, q.x), a1 = std::max(a1, q.x), b0 = std::min(b0, q.y), b1 = std::max(b1, q.y);
        out.parts.push_back({Part::Kind::Plate, plateName(a1 - a0, b1 - b0, t) + " (gusset, recortar)", plate.name, 1, 7850 * std::abs(x) * t, 2});
        centre = {};
        for (const auto& q : shape) centre.x += q.x / static_cast<double>(shape.size()), centre.y += q.y / static_cast<double>(shape.size());
        left = std::min(left, a0), right = std::max(right, a1), high = std::max(high, b1), low = std::min(low, b0);

        view.lines.push_back({Ink::Plate, shape, true});
        view.lines.push_back(stroke(Ink::Weld, {x0, sign * (face + 0.001)}, {x1, sign * (face + 0.001)}));
        view.sizes.push_back({{x0, sign > 0 ? -face - 0.03 : face + 0.02}, {x1, sign > 0 ? -face - 0.03 : face + 0.02}, millimetres(weld), sign > 0 ? -1.0 : 1.0});
        Block body{{}, times(normal, t)};
        for (const auto& q : shape) body.outline.push_back(at.point(q.x, q.y, -t / 2));
        out.blocks.push_back(std::move(body));
        for (const auto& q : side) {
            const Spot n{-q.u.y, q.u.x};
            const auto along2 = [&](double s, double w) { return Spot{q.u.x * s + n.x * w, q.u.y * s + n.y * w}; };
            const double far = q.end + 0.15;
            view.lines.push_back({Ink::Profile, {along2(far, -q.half), along2(q.start, -q.half), along2(q.start, q.half), along2(far, q.half)}, false});
            view.lines.push_back(stroke(Ink::Axis, along2(0, 0), along2(far + 0.04, 0)));
            for (int i = 0; i < q.bolts; ++i) {
                const Spot c = along2(q.start + j.edge + i * j.pitch, 0);
                view.dots.push_back({c, f.d, false});
                at.bolt(out.blocks, c.x, c.y, 0, f.d, 2, -t / 2 - 0.65 * f.d, t / 2 + (q.bar->p.family == Family::Channel ? q.bar->p.tw : q.bar->p.tf) + 0.65 * f.d);
            }
            left = std::min(left, along2(far, 0).x), right = std::max(right, along2(far, 0).x);
            const Spot tip = along2(far + 0.05, 0);
            view.labels.push_back({along2(q.start + j.edge, 0), {tip.x, tip.y + sign * 0.03}, q.bar->name + ": " + std::to_string(q.bolts) + " paraf. c/ " + millimetres(j.pitch) + ", bordas " + millimetres(j.edge)});
        }
    }
    if (total == 0) return out.errors.push_back("As diagonais são quase paralelas à peça em que a chapa seria soldada."), void();
    for (double y : {-face, face}) view.lines.push_back(stroke(Ink::Profile, {left - 0.05, y}, {right + 0.05, y}));
    view.labels.push_back({centre, {left - 0.10, high > 0 ? high + 0.06 : low - 0.06}, "2: gusset " + millimetres(t)});
    view.labels.push_back({{(left + right) / 2, face}, {right + 0.08, -face - 0.08}, "3: filete " + millimetres(j.weld) + ", 2 lados; 1: " + f.text});
    out.bolts = total;
    out.parts.insert(out.parts.begin(), {Part::Kind::Bolt, "Parafuso " + f.text, f.grade.name, double(total), boltMassSum, 1});
    out.parts.push_back({Part::Kind::Weld, "Solda de filete " + mm(j.weld), j.electrode ? "E70XX" : "E60XX", weldLength, 7850 * weldLength * j.weld * j.weld / 2, 3});
    out.notes.push_back("Os parafusos ficam no eixo da aba. A flexão da alma ou da mesa da peça em que o gusset é soldado não é verificada.");
    if (level) out.notes.push_back("Chapa deitada, encaixada entre as duas mesas do pilar e soldada na alma e nelas: assim a força não dobra a alma. A conta usa só a solda na alma.");
    if (flush) out.notes.push_back("A chapa fica no plano da alma do " + main.section + ", na quina dele: assim a força entra pela alma e não dobra a mesa.");
    if (!beyond && all.size() > braces.size() + 1) out.notes.push_back("A chapa foi calculada como soldada só em " + main.name + ", a favor da segurança.");
}

// ------------------------------------------------------------------ suporte de terça

void designPurlin(const StructuralModel& m, const Joint& j, const Ends& ends, JointDesign& out, Sheet& sheet) {
    const auto seat = seatOf(m, j);
    if (!seat.error.empty()) return out.errors.push_back(seat.error), void();
    const Bar &own = seat.ends.front(), &beam = seat.beam;
    const bool girt = seat.column > 0, lying = girt || seat.girt;
    const std::string what = lying ? "longarina" : "terça", What = lying ? "Longarina" : "Terça";
    out.bars.clear();
    std::string names;
    for (const auto& b : seat.ends) names += (names.empty() ? "" : " e ") + b.name, out.bars.push_back(b.id);
    out.bars.push_back(beam.id), out.place = (seat.girt ? (seat.ends.size() > 1 ? "longarinas " : "longarina ") : "") + names + " em " + beam.name;
    const auto f = fastenerOf(j);
    const auto plate = plateSteels()[static_cast<std::size_t>(j.steel)];
    const int n = j.rows, c = j.columns, groups = seat.through ? 1 : static_cast<int>(seat.ends.size());
    const double dh = hole(f.d), dn = netHole(f.d), t = j.plate, tw = own.p.tw, gap = j.seat && !girt ? 0 : j.offset;
    // x ao longo da terça, a partir do eixo da viga.
    const double first = seat.through ? -(c - 1) * j.pitch / 2 : kPurlinGap / 2 + j.edge, centre = seat.through ? 0 : first + (c - 1) * j.pitch / 2;
    const double wide = j.width > 0 ? j.width : 2 * (std::abs(seat.through ? (c - 1) * j.pitch / 2 : first + (c - 1) * j.pitch) + j.edge);
    const double lever = gap + own.p.d / 2, high = lever + (n - 1) * j.pitch / 2 + j.edge, weld = std::min(wide, seat.across);
    const double inner = seat.fitted ? (beam.p.bf - beam.p.tw) / 2 : 0;  // quanto a chapa entra entre as mesas do pilar, até a alma
    // Medidas. Na chapa fina, a norma mede o que sobra entre os furos.
    if (n > 1 || c > 1) sheet.size("Chapa livre entre os furos", j.pitch - dh, 2 * f.d, true);
    sheet.size("Do furo à borda, chapa livre", j.edge - dh / 2, f.d, true);
    sheet.size("Distância do parafuso à borda", j.edge, minimumEdge(f.d), true);
    sheet.size("Altura do grupo de parafusos na alma da terça", (n - 1) * j.pitch + 2 * f.d, own.p.flat, false);
    if (j.width > 0 && wide < 2 * (std::abs(seat.through ? (c - 1) * j.pitch / 2 : first + (c - 1) * j.pitch) + minimumEdge(f.d)) - 1e-6) out.failures.push_back("O suporte é estreito demais para os parafusos: deixe 0 para o programa ajustar.");
    if (n * c < 2) out.failures.push_back("Use pelo menos 2 parafusos por terça.");
    if (n < 2 && !seat.through) out.failures.push_back("Use pelo menos 2 fileiras na altura: com uma só, nada impede a terça de tombar no suporte.");
    welds(sheet, girt ? "do suporte na chapa do pilar" : seat.girt ? "do suporte no pilar" : "do suporte na viga", j.weld, std::min(t, beam.p.tf), t);
    std::vector<Spot> bolts;
    for (int r = 0; r < n; ++r)
        for (int k = 0; k < c; ++k) bolts.push_back({k * j.pitch, r * j.pitch});
    const double clear = std::min(j.edge - dh / 2, n > 1 || c > 1 ? j.pitch - dh : 1e9);
    const double hold = thinBearing(tw, own.fu, f.d, clear), carry = thinBearing(t, plate.fu, f.d, clear);
    // Seção líquida da alma na ligação, com a terça presa só pela alma.
    const auto shape = sections::propertiesOf(metal::cold::foldedOf(own.p));
    const double offAxis = own.p.zed ? 0 : shape.centre - tw / 2;
    const double ct = c > 1 ? std::clamp(1 - 1.2 * offAxis / ((c - 1) * j.pitch), 0.4, 0.9) : std::min(1.0, 2.5 * f.d / std::max(j.pitch, 2 * j.edge));
    const double net = own.p.area - n * dn * tw;
    const metal::Steel sheetSteel{own.fy, own.fu};
    const double contact = seat.through ? seat.across : (seat.across - kPurlinGap) / 2;
    const auto crushed = metal::cold::webCrushing(own.p, sheetSteel, contact, !seat.through);
    const double bendingLimit = metal::cold::sectionMoment(own.p, sheetSteel) * metal::cold::kGammaBend;  // nominal
    if (j.seat && !crushed.error.empty()) out.failures.push_back("Esmagamento da alma sem verificação: " + crushed.error + ". Deixe a terça suspensa no suporte.");
    const Point3 along = own.out, rise = seat.lying ? beam.axes.z : beam.axes.y, up = lying ? own.axes.y : rise.z >= 0 ? rise : times(rise, -1), side = beam.axes.x;
    // Longarina: a chapa chumbada na face do pilar, com os chumbadores acima e abaixo do suporte.
    const auto& anchorSize = anchorSizes()[static_cast<std::size_t>(j.anchorSize)];
    const auto anchorSteel = anchorSteels()[static_cast<std::size_t>(j.anchorSteel)];
    const auto upTo = [](double v) { return std::ceil(v * 200 - 1e-6) / 200; };
    const double da = anchorSize.diameter, margin = upTo(std::max(1.5 * da, 0.025)), spread = girt && j.anchors == 4 ? j.leg : 0;
    const double baseWide = upTo(std::max({wide + 0.010, spread + 2 * margin, 0.100})), baseHigh = upTo(j.gauge + 2 * margin);
    const double anchorPull = std::min(tensionYield(area(da), anchorSteel.fy), 0.75 * area(da) * anchorSteel.fu / kGammaRupture), anchorShear = 0.8 * 0.4 * area(da) * anchorSteel.fu / kGammaRupture;
    auto block = j;  // para o cone: a face do pilar, comprida na altura
    block.blockX = seat.face, block.blockY = 6 * j.embedment + j.gauge;
    const double girtCone = girt ? coneOf(block, spread, j.anchors / 2, j.gauge / 2, true) : 0;
    if (girt) {
        if (j.anchors != 2 && j.anchors != 4) out.failures.push_back("Use 2 ou 4 chumbadores: metade acima e metade abaixo do suporte.");
        if (baseWide > seat.face + 1e-9) out.failures.push_back("A chapa (" + mm(baseWide) + ") é mais larga que a face do pilar (" + mm(seat.face) + ").");
        sheet.size("Distância entre chumbadores, na altura", j.gauge, std::max(4 * da, t + 2 * (da + 0.012)), true);
        if (spread > 0) sheet.size("Distância entre chumbadores, na largura", spread, 4 * da, true);
        sheet.size("Do chumbador à borda do pilar", seat.face / 2 - spread / 2, std::max(5 * da, 0.070), true);
        sheet.size("Comprimento embutido do chumbador", j.embedment, (anchorSteel.fy < 300e6 ? 12 : 17) * da, true);
        sheet.size("Folga entre a longarina e a chapa, para a porca", j.offset, 1.5 * da + 0.001, true);  // a mesa de dentro passa por cima do chumbador
        sheet.size("Comprimento embutido, dentro do pilar", j.embedment, seat.deep - 0.040, false);
    }
    double anchorMost = 0;
    const double fw = electrode(j.electrode);
    const auto& mine = ends.at(own.id, j.node);
    double most = 0, lift = 0;
    for (std::size_t i = 0; i < mine.size(); ++i) {
        const auto& where = mine[i].name;
        // O que cada ponta entrega ao suporte, nos eixos da viga.
        struct Push {
            double axial = 0, down = 0, lateral = 0, moment = 0;
        };
        std::vector<Push> pushes(static_cast<std::size_t>(groups));
        for (std::size_t k = 0; k < seat.ends.size(); ++k) {
            const auto& b = seat.ends[k];
            const auto& all = ends.at(b.id, j.node);
            if (i >= all.size()) continue;
            const auto& e = all[i];
            const double sign = m.elements().at(b.id).start == j.node ? 1 : -1;
            const Point3 force = times(plus(times(b.axes.x, e.n), plus(times(b.axes.y, -e.vy), times(b.axes.z, -e.vz))), sign);
            auto& to = pushes[seat.through ? 0 : k];
            to.axial += dot(force, along), to.down -= dot(force, up), to.lateral += dot(force, side);
            to.moment = std::max(to.moment, std::abs(e.mz));
        }
        double total = 0, sideways = 0, pull = 0, bend = 0, uplift = 0;
        for (std::size_t g = 0; g < pushes.size(); ++g) {
            const auto& q = pushes[g];
            const double onBolts = j.seat ? std::min(q.down, 0.0) : q.down;  // sentada, só o arrancamento fica nos parafusos
            most = std::max(most, std::abs(q.down)), lift = std::max(lift, -q.down);
            const double force = groupForce(bolts, std::abs(q.axial), std::abs(onBolts), std::abs(onBolts) * centre), out1 = std::abs(q.lateral) / (n * c);
            sheet.check("Parafusos, corte", force, f.shear, where);
            if (out1 > 1) sheet.check("Parafusos, corte com tração", std::pow(force / f.shear, 2) + std::pow(out1 / f.pull, 2), 1, where, Check::Unit::Plain);
            sheet.check("Alma da " + what + ", pressão e rasgamento nos furos", force, hold, where);
            sheet.check("Suporte, pressão e rasgamento nos furos", force, carry, where);
            // Tração na terça: positiva se a barra puxa o nó para o lado dela.
            const double tension = seat.through ? 0 : g == 0 ? q.axial : -q.axial;
            if (tension > 1) sheet.check(What + ", seção líquida na ligação", tension, thinRupture(net, ct, own.fu), where);
            if (j.seat && q.down > 0 && crushed.error.empty()) {
                sheet.check("Terça, esmagamento da alma no apoio", q.down, crushed.value, where);
                if (seat.through && q.moment > 0.3 * bendingLimit) sheet.check("Terça, esmagamento da alma com momento", 0.91 * q.down / (1.35 * crushed.value) + q.moment / bendingLimit, 1.33 * 0.9, where, Check::Unit::Plain);
            }
            total += onBolts, sideways += q.lateral, pull += q.axial, uplift += -std::min(q.down, 0.0);
            bend += onBolts * centre * (g == 0 ? 1 : -1);
        }
        const double inPlane = std::abs(bend) + std::abs(pull) * lever, across = std::abs(sideways) * lever;
        // O suporte: chapa em balanço, com a flexão nos dois eixos.
        sheet.check("Suporte, flexão no pé", inPlane / (t * weld * weld / 4 * plate.fy / kGammaYield) + across / (weld * t * t / 4 * plate.fy / kGammaYield) + std::abs(total) / tensionYield(weld * t, plate.fy), 1, where, Check::Unit::Plain);
        sheet.check("Suporte, corte", std::abs(pull), shearYield(weld * t, plate.fy), where);
        // Dois filetes, um de cada lado da chapa.
        const double normal = std::abs(total) / (2 * weld) + 3 * inPlane / (weld * weld) + across / ((t + 0.7 * j.weld) * weld), shear = std::hypot(pull, sideways) / (2 * weld);
        sheet.check(girt ? "Solda do suporte na chapa (por mm)" : seat.girt ? "Solda do suporte no pilar (por mm)" : "Solda do suporte na viga (por mm)", std::hypot(normal, shear) / 1000, fillet(j.weld, fw) / 1000, where);
        if (seat.sheet) sheet.check("Parede do banzo junto à solda (por mm)", std::hypot(normal, shear) / 1000, thinFillet(std::min(t, beam.p.tw), weld, beam.fu, j.weld, fw) / weld / 1000, where);
        else if (girt) {
            // Sucção puxa todos; o peso, no braço até a alma da longarina, e a força ao longo dela puxam os de um lado.
            const double arm = lever + j.webPlate, high1 = 0.9 * (j.gauge + margin), wide1 = 0.9 * (spread > 0 ? spread + (baseWide - spread) / 2 : baseWide / 2);
            const double turned = std::abs(bend) + std::abs(pull) * arm;
            const double outwards = std::max(-total, 0.0), couple = std::abs(sideways) * arm / high1 / (j.anchors / 2) + turned / wide1 / (spread > 0 ? j.anchors / 2 : j.anchors);
            const double each = outwards / j.anchors + couple, cut = std::hypot(pull, sideways) / j.anchors;
            anchorMost = std::max(anchorMost, each);
            if (each > 0) {
                sheet.check("Chumbadores, tração", each, anchorPull, where);
                const double reach = std::max(j.gauge / 2 - t / 2, da), band = std::min(baseWide / (spread > 0 ? 2 : 1), 2 * reach);
                sheet.check("Chapa do pilar, espessura pela tração dos chumbadores", std::sqrt(4 * each * reach * kGammaYield / (beam.fy * band)), j.webPlate, where, Check::Unit::Length);
                sheet.check("Chumbadores, placa da ponta no concreto", each, 8 * (9 * da * da - area(da)) * j.fck / kConcrete, where);
                if (!j.blockSteel) sheet.check("Concreto do pilar, arrancamento do cone", each * j.anchors, girtCone, where);
            }
            sheet.check("Chumbadores, corte", cut, anchorShear, where);
            // A força ao longo da longarina vai contra a borda do lado; o peso desce ao longo dela.
            if (!j.blockSteel) edgeChecks(sheet, "do pilar", rowsAgainstEdge({0, 1e3, j.gauge, j.anchors / (spread > 0 ? 2 : 1), seat.deep, da, j.embedment}, j.fck, toEdge(pull, sideways), seat.face / 2, spread > 0 ? 2 : 1, spread), std::hypot(pull, sideways), girtCone, each > 0 ? each * j.anchors / std::max(girtCone, 1.0) : 0, where);
            if (each > 0) sheet.check("Chumbadores, corte com tração", std::pow(cut / anchorShear, 2) + std::pow(each / anchorPull, 2), 1, where, Check::Unit::Plain);
        } else if (uplift > 1 && !seat.fitted) sheet.check(seat.girt ? "Mesa do pilar, flexão pela sucção" : "Mesa da viga, flexão pelo arrancamento", uplift, 6.25 * beam.p.tf * beam.p.tf * beam.fy / kGammaYield, where);
        if (!girt && !seat.fitted && std::abs(total) > 1 && beam.p.family == Family::I) sheet.check(seat.girt ? "Alma do pilar sob o suporte" : "Alma da viga sob o suporte", std::abs(total), webYield(beam.web(), t + 2 * j.weld, false), where);
    }
    sheet.fact(lying ? "Maior força do vento no pilar" : "Maior força da terça na viga", kn(most));
    if (lift > 1) sheet.fact("Maior arrancamento", kn(lift));
    sheet.fact(girt ? "Da chapa do pilar ao centro dos parafusos" : seat.girt ? "Da face do pilar ao centro dos parafusos" : "Da mesa da viga ao centro dos parafusos", mm(lever));
    if (girt) sheet.fact("Chapa do pilar", mm(baseWide) + " × " + mm(baseHigh) + " × " + mm(j.webPlate));
    if (j.seat && !girt) sheet.fact("Apoio da alma na viga", mm(contact));
    out.notes.push_back(seat.through ? "A " + what + " passa contínua pelo suporte." : groups == 2 ? "As duas " + what + "s acabam no mesmo suporte, com 10 mm entre as pontas." : "Uma " + what + " só: o suporte fica centrado " + (lying ? "no pilar." : "na viga."));
    if (girt) {
        out.notes.push_back("Chumbadores com chapinha na ponta, postos antes da concretagem, com 2 na face de fora do pilar em cada altura de longarina (ou 4).");
        if (j.blockSteel && anchorMost > 0) out.notes.push_back("A armadura do pilar leva o arrancamento: ponha junto destes chumbadores pelo menos " + decimal(anchorMost * j.anchors / (500e6 / 1.15) * 1e4, 2) + " cm² de estribos a mais, abraçando as barras da face de dentro. Eles também dispensam a conta da borda.");
        for (int id : steelAt(m, j.node))
            if (Bar b; barOf(m, id, j.node, b, true) && lyingGirt(b) && std::abs(dot(b.out, own.out)) < 0.5) {
                out.notes.push_back("Pilar de canto: os chumbadores das duas paredes entram na mesma altura. Se se cruzarem, suba ou desça uma das chapas alguns centímetros.");
                break;
            }
        if (j.offset > kGirtGap + 0.001) out.notes.push_back("A folga de " + mm(j.offset) + " alinha as longarinas por fora, porque os pilares desta parede têm profundidades diferentes.");
    } else if (seat.girt) {
        if (seat.fitted) out.notes.push_back("Esta parede fica do lado da alma do pilar: a chapa do suporte encaixa entre as duas mesas, soldada nelas e na alma. A conta usa só a solda na alma.");
        if (j.offset > 0.0105) out.notes.push_back("A folga de " + mm(j.offset) + " alinha as longarinas por fora, porque os pilares desta parede têm profundidades diferentes.");
    } else if (m.elements().at(own.id).steel.sheeted) out.notes.push_back("A telha também segura a terça de lado; a força ao longo da viga foi toda para o suporte.");

    const int bolt = groups * n * c;
    out.bolts = bolt;
    out.parts.push_back({Part::Kind::Bolt, "Parafuso " + f.text, f.grade.name, double(bolt), bolt * boltMass(f.d, tw + t), 1});
    out.parts.push_back({Part::Kind::Plate, plateName(wide, high + inner, t) + " (suporte de " + what + ")", plate.name, 1, plateMass(wide, high + inner, t), 2});
    out.parts.push_back({Part::Kind::Weld, "Solda de filete " + mm(j.weld), j.electrode ? "E70XX" : "E60XX", 2 * weld, 7850 * 2 * weld * j.weld * j.weld / 2, 3});
    if (girt) {
        const double rod = std::ceil((j.embedment + j.webPlate + 2.5 * da) * 200 - 1e-6) / 200;
        out.bolts += j.anchors;
        out.parts.push_back({Part::Kind::Plate, plateName(baseWide, baseHigh, j.webPlate) + " (no pilar)", plate.name, 1, plateMass(baseWide, baseHigh, j.webPlate), 4});
        out.parts.push_back({Part::Kind::Anchor, "Chumbador " + anchorSize.name + " × " + mm(rod), anchorSteel.name, double(j.anchors), j.anchors * (7850 * area(da) * rod + 7850 * (3 * da * 3 * da * 0.0125 + 3 * 1.2 * area(da) * da)), 5});
    }
    if (out.quick) return;

    using Ink = View::Ink;
    const double h = own.p.d, low = gap, reach = std::max(wide / 2 + 0.12, 0.20);
    // De frente para a alma da terça: a viga aparece em corte.
    View front{lying ? "VISTA DE CIMA" : "VISTA PELA ALMA DA TERÇA", {}, {}, {}, {}};
    if (girt) {
        front.lines.push_back(rectangle(Ink::Hidden, -seat.face / 2, seat.face / 2, -j.webPlate - seat.deep, -j.webPlate));
        front.lines.push_back(rectangle(Ink::Plate, -baseWide / 2, baseWide / 2, -j.webPlate, 0));
        for (double x : spread > 0 ? std::vector<double>{-spread / 2, spread / 2} : std::vector<double>{0}) front.lines.push_back(rectangle(Ink::Plate, x - da / 2, x + da / 2, -j.webPlate - j.embedment, 1.5 * da));
    } else if (seat.sheet) {
        for (const auto& loop : sections::drawn(metal::cold::foldedOf(beam.p), 4)) {
            View::Line line{Ink::Profile, {}, true};
            for (const auto& q : loop) line.points.push_back(seat.lying ? Spot{q[1], -seat.top + (beam.axes.z.z > 0 ? q[0] : -q[0])} : Spot{q[0], -seat.top + q[1]});
            front.lines.push_back(line);
        }
    } else if (seat.fitted) profileCut(front, beam.p, 0, -beam.p.bf / 2, true), front.lines.push_back(rectangle(Ink::Plate, -weld / 2, weld / 2, -inner, 0));
    else profileCut(front, beam.p, 0, -beam.p.d / 2, false);
    front.lines.push_back(rectangle(Ink::Plate, -wide / 2, wide / 2, 0, high));
    for (std::size_t g = 0; g < seat.ends.size(); ++g) {
        const double s = g == 0 ? 1 : -1, from = seat.through ? 0 : kPurlinGap / 2;
        std::vector<Spot> edge{{s * reach, low}, {s * from, low}, {s * from, low + h}, {s * reach, low + h}};
        if (seat.through) front.lines.push_back(stroke(Ink::Profile, edge[0], edge[1])), front.lines.push_back(stroke(Ink::Profile, edge[2], edge[3]));
        else front.lines.push_back({Ink::Profile, edge, false});
        for (double y : {low + tw, low + h - tw}) front.lines.push_back(stroke(Ink::Profile, {s * from, y}, {s * reach, y}));
    }
    for (int g = 0; g < groups; ++g)
        for (const auto& b : bolts) front.dots.push_back({{(g == 0 ? 1 : -1) * (first + b.x), low + h / 2 - (n - 1) * j.pitch / 2 + b.y}, f.d, false});
    const double rx = reach + 0.03;
    if (!j.seat) front.sizes.push_back({{rx, 0}, {rx, low}, millimetres(low), -1});
    front.sizes.push_back({{rx, low}, {rx, low + h / 2 - (n - 1) * j.pitch / 2}, millimetres(h / 2 - (n - 1) * j.pitch / 2), -1});
    if (n > 1) front.sizes.push_back({{rx, low + h / 2 - (n - 1) * j.pitch / 2}, {rx, low + h / 2 + (n - 1) * j.pitch / 2}, pitches(n, j.pitch), -1});
    front.sizes.push_back({{-wide / 2, std::max(high, low + h) + 0.03}, {wide / 2, std::max(high, low + h) + 0.03}, millimetres(wide), 1});
    if (!seat.through) front.sizes.push_back({{kPurlinGap / 2, -0.03}, {first, -0.03}, millimetres(j.edge), -1});
    if (c > 1) front.sizes.push_back({{first, -0.03}, {first + j.pitch, -0.03}, millimetres(j.pitch), -1});
    front.labels.push_back({{first, low + h / 2 + (n - 1) * j.pitch / 2}, {rx + 0.05, low + h + 0.05}, "1: " + std::to_string(bolt) + " paraf. " + f.text});
    front.labels.push_back({{wide / 2 - 0.005, low + 0.01}, {rx + 0.05, low + h + 0.02}, "2: ch. " + millimetres(t)});
    front.labels.push_back({{weld / 2 - 0.01, 0}, {rx + 0.05, -beam.p.tf - 0.05}, "3: filete " + millimetres(j.weld) + ", 2 lados"});
    out.views.push_back(front);
    // Ao longo da terça: o perfil em corte e o suporte de topo.
    View cut{lying ? "CORTE, COM A PARTE DE FORA PARA CIMA" : "CORTE DA TERÇA", {}, {}, {}, {}};
    const double wing = std::max({0.16, own.p.bf + 0.10, girt ? baseHigh / 2 + 0.06 : 0.0});
    if (girt) {
        for (double y : {-j.webPlate, -j.webPlate - seat.deep}) cut.lines.push_back(stroke(Ink::Hidden, {-wing, y}, {wing, y}));
        cut.lines.push_back(rectangle(Ink::Plate, -baseHigh / 2, baseHigh / 2, -j.webPlate, 0));
        for (double s : {-1.0, 1.0}) {
            const double x = s * j.gauge / 2;
            cut.lines.push_back(rectangle(Ink::Plate, x - da / 2, x + da / 2, -j.webPlate - j.embedment, 1.5 * da));
            cut.lines.push_back(rectangle(Ink::Plate, x - 1.5 * da, x + 1.5 * da, -j.webPlate - j.embedment, -j.webPlate - j.embedment + 0.0125));
            cut.lines.push_back(rectangle(Ink::Plate, x - 0.9 * da, x + 0.9 * da, 0, da));
        }
        cut.sizes.push_back({{-j.gauge / 2, -j.webPlate - seat.deep - 0.03}, {j.gauge / 2, -j.webPlate - seat.deep - 0.03}, millimetres(j.gauge), -1});
        cut.sizes.push_back({{wing, -j.webPlate - j.embedment}, {wing, -j.webPlate}, millimetres(j.embedment), -1});
        cut.labels.push_back({{-j.gauge / 2, -j.webPlate - j.embedment / 2}, {-wing - 0.03, -j.webPlate - seat.deep - 0.05}, "5: " + std::to_string(j.anchors) + " chumb. " + anchorSize.name});
    } else for (double y : {0.0, -beam.p.tf, -seat.depth + beam.p.tf, -seat.depth}) cut.lines.push_back(stroke(Ink::Profile, {-wing, y}, {wing, y}));
    cut.lines.push_back(rectangle(Ink::Plate, -t, 0, 0, high));
    View::Line profile{Ink::Profile, {}, true};
    for (const auto& q : sections::outline(metal::cold::foldedOf(own.p), 4)) profile.points.push_back({q[0], low + h / 2 + q[1]});
    cut.lines.push_back(profile);
    for (int r = 0; r < n; ++r) {
        const double y = low + h / 2 + (r - (n - 1) / 2.0) * j.pitch;
        cut.lines.push_back(stroke(Ink::Plate, {-t - 0.8 * f.d, y}, {tw + 0.8 * f.d, y}));
    }
    for (double s : {-t - 0.001, 0.001}) cut.lines.push_back(stroke(Ink::Weld, {s, 0}, {s, j.weld}));
    cut.sizes.push_back({{-wing, 0}, {-wing, high}, millimetres(high), 1});
    cut.labels.push_back({{own.p.bf / 2, low + h}, {wing + 0.04, low + h + 0.04}, own.section});
    cut.labels.push_back({{wing - 0.02, -seat.depth / 2}, {wing + 0.04, -seat.depth / 2}, lying ? beam.name + (girt ? "" : ": " + beam.section) : beam.section});
    out.views.push_back(cut);

    // No espaço, junto da terça como ela é desenhada.
    const Point3 z = own.axes.z, y = own.axes.y;
    const double face = -(own.p.zed ? tw / 2 : shape.centre);
    const double floor = seat.top;
    const Frame at{m.point3d(j.node), along, y, z};
    at.box(out.blocks, -wide / 2, wide / 2, floor, floor + high, face - t, face);
    if (seat.fitted) at.box(out.blocks, -weld / 2, weld / 2, floor - inner, floor, face - t, face);
    for (int g = 0; g < groups; ++g)
        for (const auto& b : bolts) at.bolt(out.blocks, (g == 0 ? 1 : -1) * (first + b.x), floor + low + h / 2 - (n - 1) * j.pitch / 2 + b.y, 0, f.d, 2, face - t - 0.65 * f.d, face + tw + 0.65 * f.d);
    if (girt) {
        const double middle = face - t / 2;  // os chumbadores ficam dos dois lados da chapa do suporte
        at.box(out.blocks, -baseWide / 2, baseWide / 2, floor - j.webPlate, floor, middle - baseHigh / 2, middle + baseHigh / 2);
        for (double s : {-1.0, 1.0})
            for (double x : spread > 0 ? std::vector<double>{-spread / 2, spread / 2} : std::vector<double>{0}) at.bolt(out.blocks, x, 0, middle + s * j.gauge / 2, da, 1, floor - j.webPlate, floor + da);
    }
}

// ------------------------------------------------------------------ dentro do banzo U
// Folga total entre a barra e as duas mesas do banzo.
double playOf(const Bar& chord, const Bar& brace) { return chord.p.d - 2 * chord.p.tf - brace.p.d; }
constexpr double kPlay = 0.0070;

// Uma diagonal ou montante dentro do banzo.
struct InChord {
    const Bar* bar;
    double s = 0, c = 0;         // seno e cosseno com o banzo
    double line = 0;             // comprimento do filete na borda da mesa
    double at = 0, natural = 0;  // onde o eixo cruza a borda, e onde cruzaria sem afastar
    double side = 0;             // do eixo da barra ao meio da mesa dela, atravessado (+ para a frente do banzo)
    double middle() const { return at + side / s; }  // o meio do filete na borda
    double toe() const { return side * c + bar->p.bf / 2 * std::abs(c); }  // quanto o canto da ponta desce abaixo do eixo
    double room = 0;             // até onde dá para soldar ao longo da barra
    double least = 0;            // força mínima
};
InChord inChord(const Bar& chord, const Bar& b) {
    const double s = dot(b.out, chord.axes.z), c = dot(b.out, chord.axes.x), edge = chord.p.bf - chordCentre(chord.p);
    const double off = (b.p.bf / 2 - chordCentre(b.p)) * (dot(b.axes.z, chord.axes.x) < 0 ? -1 : 1);
    return {&b, s, c, b.p.bf / s, edge * c / s, edge * c / s, off, 0, 0};
}
// Quem se cruzaria na borda do banzo se afasta por igual; o que anda vira excentricidade.
void spread(std::vector<InChord>& placed, double gap) {
    std::sort(placed.begin(), placed.end(), [](const auto& a, const auto& b) { return a.middle() < b.middle(); });
    for (int round = 0; round < 200; ++round) {
        bool moved = false;
        for (std::size_t i = 0; i + 1 < placed.size(); ++i) {
            auto &a = placed[i], &b = placed[i + 1];
            if (const double lack = a.middle() + a.line / 2 + gap - (b.middle() - b.line / 2); lack > 1e-6) a.at -= lack / 2, b.at += lack / 2, moved = true;
        }
        if (!moved) break;
    }
}

void designTruss(const StructuralModel& m, const Joint& j, const Ends& ends, JointDesign& out, Sheet& sheet) {
    const auto node = trussNode(m, j.node);
    if (!node.error.empty()) return out.errors.push_back(node.error), void();
    const Bar& chord = node.chord;
    // Eixos do plano: ao longo do banzo e para o lado aberto dele.
    const Point3 along = chord.axes.x, open = chord.axes.z;
    const double centre = chordCentre(chord.p), edge = chord.p.bf - centre, tc = chord.p.tf, fw = electrode(j.electrode);
    std::vector<InChord> placed;
    std::string names;
    for (const auto& b : node.braces) {
        const double s = dot(b.out, open), c = dot(b.out, along);
        names += (names.empty() ? "" : ", ") + b.name, out.bars.push_back(b.id);
        if (s < 0.17) return out.errors.push_back(b.name + (s < 0 ? " chega pelas costas do banzo. A abertura do U precisa olhar para as diagonais: mude o giro do banzo em 180°." : " chega quase paralela ao banzo: o ângulo precisa ser de pelo menos 10°.")), void();
        if (std::abs(std::abs(dot(b.axes.y, chord.axes.y)) - 1) > 0.02) return out.errors.push_back(b.name + " está de lado: a altura do perfil dela precisa ficar atravessada no banzo (giro de 90°)."), void();
        const double play = playOf(chord, b);
        if (play < -0.0011 || play > kPlay + 1e-6)
            out.failures.push_back(b.name + (play < 0 ? " não entra no banzo" : " fica folgada dentro do banzo") + ": tem " + mm(b.p.d) + " de altura, e o espaço entre as mesas é de " + mm(chord.p.d - 2 * tc) + ". Use uma altura até " + millimetres(kPlay) + " mm menor que ele.");
        placed.push_back(inChord(chord, b));
    }
    out.place = names + " em " + chord.name, out.bars.push_back(chord.id);
    spread(placed, j.offset);
    for (std::size_t i = 0; i < placed.size(); ++i) {
        auto& q = placed[i];
        double depth = chord.p.bf - chord.p.tw;
        for (std::size_t k : {i - 1, i + 1}) {
            if (k >= placed.size()) continue;
            const auto& o = placed[k];
            const double gap = std::abs(q.middle() - o.middle()) - (q.line + o.line) / 2, closing = k > i ? o.c / o.s - q.c / q.s : q.c / q.s - o.c / o.s;  // por metro para dentro
            if (closing > 1e-6) depth = std::min(depth, gap / closing);
        }
        q.room = std::max(0.0, depth / q.s);
        if (j.width > q.room + 1e-6) out.failures.push_back(q.bar->name + ": só há " + mm(std::floor(q.room * 1000) / 1000) + " para soldar ao longo da barra dentro do banzo, e foram pedidos " + mm(j.width) + ". Aumente a folga entre as barras ou diminua o filete.");
        // Metade da resistência, na solicitação que manda na barra.
        const double length = m.length(q.bar->id);
        const metal::Steel steel{q.bar->fy, q.bar->fu};
        const double pull = metal::tension(q.bar->p, steel, 1).value, push = metal::compression(q.bar->p, steel, length, length, length).value;
        double mostPull = 0, mostPush = 0;
        for (const auto& e : ends.at(q.bar->id, j.node)) mostPull = std::max(mostPull, e.n), mostPush = std::max(mostPush, -e.n);
        if (j.minimum) q.least = 0.5 * (mostPush / push > mostPull / pull ? push : pull);
    }
    sheet.size("Solda, perna", j.weld, tc, false);
    sheet.size("Solda, perna", j.weld, 0.0015, true);

    double weldLength = 0;
    for (const auto& q : placed) {
        const auto& p = q.bar->p;
        const double t = std::min(tc, p.tf), fu = std::min(chord.fu, q.bar->fu), play = std::max(playOf(chord, *q.bar), 0.0) / 2;
        const double leg = play > 0.0015 ? std::max(j.weld - play, 0.0) : j.weld;  // folga grande come a perna
        // Excentricidade do eixo da barra até o meio da mesa dela, num filete todo plastificado.
        const double off = std::abs(p.bf / 2 - chordCentre(p)) / p.bf, share = std::sqrt(1 + 4 * off * off) - 2 * off;
        // O metal da solda é verificado à parte, porque com folga a perna encolhe mesmo em chapa fina.
        const auto fillets = [&](double length) { return std::min(thinFillet(t, length, fu, leg, fw), play > 0.0015 ? 0.75 * 0.7 * leg * length * fw / 1.65 : 1e30); };
        const double side = std::min(j.width, q.room), carry = 2 * share * fillets(q.line) + 4 * fillets(side);
        weldLength += 2 * q.line + 4 * side;
        const double joined = 2 * p.bf * p.tf, ct = side > 0 ? std::clamp(1 - 0.36 * chordCentre(p) / side, 0.5, 0.9) : 0;
        const double tear = std::max(thinRupture(joined, 1, q.bar->fu), thinRupture(p.area, ct, q.bar->fu)), crush = std::max(joined, ct * p.area) * q.bar->fy / 1.20;
        for (const auto& e : ends.at(q.bar->id, j.node)) {
            // Barra engastada no banzo: o momento vira força nas mesas (fora do plano) e nas pontas do filete (no plano).
            const double n = std::max(std::abs(e.n) + 2 * std::abs(e.mz) / p.d + 4 * std::abs(e.my) / p.bf, q.least);
            sheet.check(q.bar->name + ", solda nas mesas do banzo", n, carry, e.name);
            if (e.n >= 0) sheet.check(q.bar->name + ", ruptura só com as mesas presas", n, tear, e.name);
            else sheet.check(q.bar->name + ", esmagamento só com as mesas presas", n, crush, e.name);
        }
    }
    // O banzo entre uma barra e outra: corte nas duas mesas e o momento do afastamento.
    const metal::Steel steel{chord.fy, chord.fu};
    const double cut = metal::shearWeak(chord.p, steel).value, bend = metal::bendingWeak(chord.p, steel).value, squash = metal::tension(chord.p, steel, 1).value;
    const auto& mine = ends.at(chord.id, j.node);
    const auto& theirs = ends.at(node.beyond, j.node);
    for (std::size_t i = 0; i < mine.size(); ++i) {
        double most = 0, moment = 0;
        for (const auto& q : placed) {
            const auto& own = ends.at(q.bar->id, j.node);
            if (i >= own.size()) continue;
            const double across = own[i].n * q.s;
            most = std::max(most, std::abs(across)), moment += across * (q.at - q.natural);
        }
        if (placed.size() > 1) sheet.check("Banzo, corte nas mesas entre as barras", most, cut, mine[i].name);
        const double shared = std::abs(moment) / (node.beyond ? 2 : 1), axial = std::max(std::abs(mine[i].n), i < theirs.size() ? std::abs(theirs[i].n) : 0.0);
        if (shared > 1) sheet.check("Banzo, normal com o momento da excentricidade", axial / squash + shared / bend, 1, mine[i].name, Check::Unit::Plain);
    }
    double shift = 0;
    for (const auto& q : placed) shift = std::max(shift, std::abs(q.at - q.natural));
    if (shift > 5e-4) sheet.fact("Afastamento das barras, na borda do banzo", mm(std::ceil(shift * 1000) / 1000));
    for (const auto& q : placed)
        if (q.least > 0) sheet.fact(q.bar->name + ", força mínima", kn(q.least));
    // Virar a abertura de uma das barras pode trazer as mesas para mais perto do eixo do nó.
    if (shift > 5e-4 && !out.quick) {
        const auto widest = [&](std::vector<InChord> all) {
            for (auto& q : all) q.at = q.natural;
            spread(all, j.offset);
            double most = 0;
            for (const auto& q : all) most = std::max(most, std::abs(q.at - q.natural));
            return most;
        };
        double best = shift - 0.003;
        std::string turned;
        for (std::size_t i = 0; i < placed.size(); ++i) {
            auto other = placed;
            other[i].side = -other[i].side;
            if (const double now = widest(other); now < best) best = now, turned = placed[i].bar->name;
        }
        if (!turned.empty()) out.notes.push_back("Com a abertura do U da " + turned + " virada para o outro lado (giro mais 180°), o afastamento cai para " + mm(std::ceil(best * 1000) / 1000) + ", e com ele o momento no banzo.");
    }
    for (const auto& peer : node.peers) out.notes.push_back(peer.name + " é outro banzo que acaba neste nó: una os dois com solda de topo em toda a volta, com penetração total. Ela resiste como o perfil e não é calculada aqui.");
    out.notes.push_back("O filete corre na borda das duas mesas do banzo, em toda a largura da barra. Corte a ponta da barra para ela não encostar na alma do banzo.");

    out.parts.push_back({Part::Kind::Weld, "Solda de filete " + mm(j.weld), j.electrode ? "E70XX" : "E60XX", weldLength, 7850 * weldLength * j.weld * j.weld / 2, 1});
    if (out.quick) return;
    using Ink = View::Ink;
    View view{"NÓ", {}, {}, {}, {}};
    double reach = 0.20;
    for (const auto& q : placed) reach = std::max(reach, std::abs(q.middle()) + q.line / 2 + 0.08);
    // Na ponta, o banzo passa da última barra; na quebra, para no nó.
    double before = 0, after = 0;
    if (node.peers.empty())
        for (const auto& q : placed) before = std::min(before, q.middle() - q.line / 2 - 0.010), after = std::max(after, q.middle() + q.line / 2 + 0.010);
    const double left = node.beyond || dot(chord.out, along) < 0 ? -reach : before, right = node.beyond || dot(chord.out, along) > 0 ? reach : after;
    for (double y : {-centre, -centre + chord.p.tw}) view.lines.push_back(stroke(Ink::Profile, {left, y}, {right, y}));
    view.lines.push_back(stroke(Ink::Profile, {left, edge}, {right, edge}));
    view.lines.push_back(stroke(Ink::Axis, {left - 0.03, 0}, {right + 0.03, 0}));
    view.lines.push_back(stroke(Ink::Axis, {0, -centre - 0.06 - 0.035 * static_cast<double>(placed.size())}, {0, edge + 0.04}));  // o nó
    int number = 0, offsets = 0;
    for (const auto& q : placed) {
        const double half = q.bar->p.bf / 2, far = edge + 0.22;
        // A linha média das mesas da barra, a partir de onde ela cruza a borda.
        const auto spot = [&](double y, double w) { return Spot{q.at + (y - edge) * q.c / q.s + w * q.s, y - w * q.c}; };
        const double low = -centre + chord.p.tw + 0.004 + q.toe(), w0 = q.side - half, w1 = q.side + half;
        view.lines.push_back({Ink::Profile, {spot(far, w0), spot(low, w0), spot(low, w1), spot(far, w1)}, false});
        view.lines.push_back(stroke(Ink::Axis, spot(low, 0), spot(far + 0.03, 0)));
        view.lines.push_back(stroke(Ink::Weld, {q.middle() - q.line / 2, edge + 0.001}, {q.middle() + q.line / 2, edge + 0.001}));
        const double side = std::min(j.width, q.room);
        for (double w : {w0, w1})
            if (side > 0) view.lines.push_back(stroke(Ink::Weld, spot(edge, w), spot(edge - side * q.s, w)));
        const Spot tip = spot(far + 0.05, 0);
        view.labels.push_back({spot(far - 0.04, 0), {tip.x, tip.y + 0.015 * (number++ % 2)}, q.bar->name + ": " + q.bar->section});
        view.sizes.push_back({{q.middle() - q.line / 2, -centre - 0.03}, {q.middle() + q.line / 2, -centre - 0.03}, millimetres(std::round(q.line * 1000) / 1000), -1});
        // Do nó (o eixo em linha tracejada) ao meio do filete: onde pôr a barra na montagem.
        if (std::abs(q.middle()) > 0.0015) {
            const double row = -centre - 0.070 - 0.035 * offsets++;
            view.sizes.push_back({{std::min(0.0, q.middle()), row}, {std::max(0.0, q.middle()), row}, millimetres(std::round(std::abs(q.middle()) * 1000) / 1000), -1});
        }
    }
    view.labels.push_back({{left + 0.02, -centre / 2}, {left - 0.05, -centre - 0.06}, chord.name + ": " + chord.section});
    view.labels.push_back({{placed.back().middle() + placed.back().line / 2 - 0.005, edge}, {right + 0.05, edge + 0.05}, "1: filete " + millimetres(j.weld) + ", nas 2 mesas"});
    out.views.push_back(view);
    // Corte atravessado: o U aberto com a barra dentro.
    View cutView{"CORTE NO BANZO", {}, {}, {}, {}};
    if (chord.p.family == Family::Folded)
        for (const auto& loop : sections::drawn(metal::cold::foldedOf(chord.p), 4)) {
            View::Line line{Ink::Profile, {}, true};
            for (const auto& q : loop) line.points.push_back({q[1], q[0]});
            cutView.lines.push_back(line);
        }
    else cutView.lines.push_back({Ink::Profile, {{-chord.p.d / 2, edge}, {-chord.p.d / 2, -centre}, {chord.p.d / 2, -centre}, {chord.p.d / 2, edge}, {chord.p.d / 2 - tc, edge}, {chord.p.d / 2 - tc, -centre + chord.p.tw}, {-chord.p.d / 2 + tc, -centre + chord.p.tw}, {-chord.p.d / 2 + tc, edge}}, true});
    const auto& first = *placed.front().bar;
    const double wide = first.p.d / 2, far = edge + 0.12;
    cutView.lines.push_back({Ink::Profile, {{-wide, far}, {-wide, -centre + chord.p.tw + 0.006}, {wide, -centre + chord.p.tw + 0.006}, {wide, far}}, false});
    for (double x : {-wide + first.p.tf, wide - first.p.tf}) cutView.lines.push_back(stroke(Ink::Profile, {x, -centre + chord.p.tw + 0.006}, {x, far}));
    for (double x : {-1.0, 1.0}) cutView.lines.push_back({Ink::Weld, {{x * wide, edge}, {x * (wide + j.weld), edge}, {x * wide, edge + j.weld}}, true});
    cutView.sizes.push_back({{-wide, far + 0.02}, {wide, far + 0.02}, millimetres(first.p.d), 1});
    cutView.sizes.push_back({{-chord.p.d / 2, -centre - 0.02}, {chord.p.d / 2, -centre - 0.02}, millimetres(chord.p.d), -1});
    out.views.push_back(cutView);
}

// ------------------------------------------------------------------ apoio de tesoura

// O pilar de concreto que acaba embaixo do nó; 0 se não há.
int columnUnder(const StructuralModel& m, int node) {
    for (int id : m.elementsOf(node)) {
        const auto& e = m.elements().at(id);
        const auto section = m.sections().find(e.section);
        if (section == m.sections().end() || metal::isSteel(m, id) || !m.vertical(id)) continue;
        if (m.point3d(e.start == node ? e.end : e.start).z < m.point3d(node).z) return id;
    }
    return 0;
}

// Chapa sob a ponta do banzo de baixo, soldada nele e chumbada no pilar de concreto. x ao longo do banzo, y atravessado.
void designSeat(const StructuralModel& m, const Joint& j, const Ends& ends, JointDesign& out, Sheet& sheet) {
    const auto node = trussNode(m, j.node);
    if (!node.error.empty()) return out.errors.push_back("O apoio de tesoura vai na ponta de um banzo em U com barras dentro dele. " + node.error), void();
    const Bar& chord = node.chord;
    const int column = columnUnder(m, j.node);
    if (!m.supports().count(j.node) && !column) return out.errors.push_back("Não há apoio nem pilar de concreto embaixo deste nó."), void();
    if (chord.axes.z.z < 0.7) return out.errors.push_back("O banzo precisa estar deitado, com a abertura para cima: a alma dele é que assenta na chapa."), void();
    out.place = chord.name + (column ? " em " + m.elementName(column) : " no apoio");
    const auto& p = chord.p;
    const auto plate = plateSteels()[static_cast<std::size_t>(j.steel)];
    const auto steel = anchorSteels()[static_cast<std::size_t>(j.anchorSteel)];
    const auto& size = anchorSizes()[static_cast<std::size_t>(j.anchorSize)];
    const double d = size.diameter, centre = chordCentre(p);
    if (j.outside ? j.anchors != 2 && j.anchors != 4 : j.anchors != 2) return out.errors.push_back(j.outside ? "Use 2 ou 4 chumbadores." : "Em linha com o banzo cabem 2 chumbadores."), void();
    // De cada lado do banzo, ou em linha com ele: um atrás da ponta e outro dentro do U.
    std::vector<Spot> spots;
    const double aside = j.outside ? p.d / 2 + j.offset : 0, along = j.outside && j.anchors == 2 ? 0 : j.gauge / 2;
    if (!j.outside) spots = {{-along, 0}, {along, 0}};
    else
        for (double x : along > 0 ? std::vector<double>{-along, along} : std::vector<double>{0})
            for (double y : {-aside, aside}) spots.push_back({x, y});
    const double width = j.width > 0 ? j.width : std::ceil(std::max(p.d + 0.040, 2 * aside + (j.outside ? 2 * j.edge : 0)) * 200) / 200;
    const double length = j.height > 0 ? j.height : std::ceil(std::max(0.150, 2 * along + 2 * j.edge) * 200) / 200;
    const double limit = concreteLimit(j.fck, 1, std::min(j.blockX / width, j.blockY / length));
    const double pull = std::min(tensionYield(area(d), steel.fy), 0.75 * area(d) * steel.fu / kGammaRupture), shear = 0.8 * 0.4 * area(d) * steel.fu / kGammaRupture;
    if (j.blockX < width || j.blockY < length) out.failures.push_back("O topo do pilar (" + mm(j.blockX) + " × " + mm(j.blockY) + ") é menor que a chapa (" + mm(width) + " × " + mm(length) + ").");
    sheet.size("Largura da chapa, atravessada ao banzo", width, p.d + 2 * j.weld, true), sheet.size("Comprimento da chapa, ao longo do banzo", length, 0.100, true);
    sheet.size("Distância do chumbador à borda da chapa", std::min(width / 2 - aside, length / 2 - along), 1.25 * d, true);
    if (along > 0) sheet.size("Distância entre chumbadores", 2 * along, 4 * d, true);
    if (j.outside) sheet.size("Distância do chumbador à mesa do banzo", j.offset, d + 0.010, true);
    sheet.size("Comprimento embutido do chumbador", j.embedment, (steel.fy < 300e6 ? 12 : 17) * d, true);
    // Com o arrancamento na armadura do pilar, a borda só precisa do cobrimento (ACI 318: sem torque, vale o do pilar).
    sheet.size("Do chumbador à borda do pilar", std::min(j.blockX / 2 - aside, j.blockY / 2 - along), j.blockSteel ? std::max(0.040 + d / 2, 3 * d) : std::max(5 * d, 0.100), true);
    // O chumbador de dentro do U precisa caber entre as barras que entram nele, com a porca e a chave.
    if (!j.outside) {
        double gap = 0.010;
        for (const auto& [id, other] : m.joints())
            if (other.kind == JointKind::Truss && other.node == j.node) gap = other.offset;
        std::vector<InChord> placed;
        for (const auto& b : node.braces)
            if (dot(b.out, chord.axes.z) >= 0.17) placed.push_back(inChord(chord, b));
        spread(placed, gap);
        const double inward = dot(chord.out, chord.axes.x) > 0 ? 1 : -1, wrench = 0.9 * d + 0.008, depth = p.bf - p.tw;
        for (const auto& q : placed) {
            // Do fundo do U à borda dele, a barra ocupa este trecho.
            const double top = q.middle(), low = top - depth * q.c / q.s, from = std::min(top, low) - q.line / 2, to = std::max(top, low) + q.line / 2;
            if (inward * along > from - wrench && inward * along < to + wrench)
                out.failures.push_back("O chumbador de dentro do banzo bate em " + q.bar->name + ": aumente a distância entre os dois ou ponha-os dos dois lados do banzo.");
        }
    }
    welds(sheet, "do banzo na chapa", j.weld, std::min(p.tw, j.plate), 1);
    sheet.size("Solda do banzo, perna", j.weld, std::max(p.tw, 0.003), false);

    const double fw = electrode(j.electrode), bearing = std::min(length, p.bf * 2 + length / 2);
    const double line = thinFillet(std::min(p.tw, j.plate), length / 2, chord.fu, j.weld, fw);  // de um lado; o banzo cobre metade da chapa
    const double overhang = std::max((width - 0.95 * p.d) / 2, 0.0), lever = j.outside ? j.offset : along, band = std::min(j.outside ? length : width, 2 * lever * (j.outside && j.anchors == 4 ? 2 : 1));
    const int count = static_cast<int>(spots.size());
    double lifted = 0, pressed = 0, pushed = 0, tensionMost = 0;
    const double cone = coneOf(j, 2 * aside, j.outside ? 2 : 1, along, true);
    // Tudo o que chega ao nó, menos o pilar.
    std::vector<std::pair<Bar, const std::vector<End>*>> arriving;
    std::size_t cases = 0;
    for (int id : m.elementsOf(j.node)) {
        if (id == column) continue;
        Bar b;
        if (!anyBar(m, id, j.node, b)) {
            out.failures.push_back(m.elementName(id) + " também chega aqui e não é uma barra de aço que o programa saiba medir.");
            continue;
        }
        out.bars.push_back(id);
        arriving.push_back({b, &ends.at(id, j.node)}), cases = std::max(cases, arriving.back().second->size());
    }
    for (std::size_t i = 0; i < cases; ++i) {
        Point3 total{};
        std::string where;
        for (const auto& [b, list] : arriving) {
            if (i >= list->size()) continue;
            const auto& e = (*list)[i];
            const double sign = m.elements().at(b.id).start == j.node ? 1 : -1;
            total = plus(total, times(plus(times(b.axes.x, e.n), plus(times(b.axes.y, -e.vy), times(b.axes.z, -e.vz))), sign));
            where = e.name;
        }
        const double down = -total.z, sideways = std::hypot(total.x, total.y), up = std::max(-down, 0.0);
        lifted = std::max(lifted, up), pressed = std::max(pressed, down), pushed = std::max(pushed, sideways);
        // A força horizontal passa no eixo do banzo: o binário até a chapa vai para os chumbadores ou para o concreto.
        const double tip = sideways * (centre + j.plate);
        if (down > 0) {
            const double share = std::max(1 - 2 * tip / std::max(down, 1.0) / length, 0.25);  // área comprimida, com a força fora do centro
            sheet.check("Concreto sob a chapa", down, limit * width * length * share, where);
            const double pressure = down / (width * length * share);
            sheet.check("Chapa, espessura pela compressão", std::sqrt(4 * pressure * overhang * overhang / 2 * kGammaYield / plate.fy), j.plate, where, Check::Unit::Length);
            sheet.check("Mesas do banzo, compressão no apoio", down, 2 * p.tf * bearing * chord.fy / 1.20, where);
        }
        const double each = up / count + (tip > 0 && down < 2 * tip / length ? tip / std::max(length - j.edge, 0.05) / std::max(count / 2, 1) : 0);
        tensionMost = std::max(tensionMost, each);
        if (each > 0) {
            sheet.check("Chumbadores, tração", each, pull, where);
            sheet.check("Chapa, espessura pela tração dos chumbadores", std::sqrt(4 * each * (j.outside && j.anchors == 4 ? 2 : 1) * lever * kGammaYield / (plate.fy * band)), j.plate, where, Check::Unit::Length);
            sheet.check("Chumbadores, placa da ponta no concreto", each, 8 * (9 * d * d - area(d)) * j.fck / kConcrete, where);
            if (!j.blockSteel) sheet.check("Concreto do pilar, arrancamento do cone", each * count, cone, where);
        }
        sheet.check("Solda do banzo na chapa", std::hypot(up, sideways), 2 * line, where);
        if (j.anchorShear) {
            const double one = sideways / count, forward = std::abs(dot(total, chord.axes.x)), across = std::sqrt(std::max(sideways * sideways - forward * forward, 0.0));
            const double sideX = j.blockX / 2 - aside, sideY = j.blockY / 2 - along, below = j.embedment + kBelow;
            if (j.blockSteel) out.ties = std::max({out.ties, tiesFor(forward, kGrout + j.plate / 2, 2 * sideY), tiesFor(across, kGrout + j.plate / 2, 2 * sideX)});
            else {
                const int rowsX = aside > 0 ? 2 : 1, rowsY = along > 0 ? 2 : 1;
                const auto a = rowsAgainstEdge({0, sideX, 2 * aside, rowsX, below, d, j.embedment}, j.fck, toEdge(forward, across), j.blockY / 2, rowsY, 2 * along);
                const auto b = rowsAgainstEdge({0, sideY, 2 * along, rowsY, below, d, j.embedment}, j.fck, toEdge(across, forward), j.blockX / 2, rowsX, 2 * aside);
                edgeChecks(sheet, "do pilar", a.ratio() > b.ratio() ? a : b, sideways, cone, each > 0 ? each * count / std::max(cone, 1.0) : 0, where);
            }
            sheet.check("Chumbadores, corte", one, shear, where);
            sheet.check("Chumbadores, corte com tração", std::pow(one / shear, 2) + std::pow(each / pull, 2), 1, where, Check::Unit::Plain);
        } else sheet.check("Atrito sob a chapa contra o deslizamento", sideways, kFriction * std::max(down, 0.0), where);
    }
    if (j.anchorShear) out.notes.push_back("Corte nos chumbadores: pede arruelas soldadas na chapa, com furo justo.");
    if (out.ties > 0) out.notes.push_back("No pilar, " + tiesText(out.ties));
    if (j.blockSteel && tensionMost > 0) out.notes.push_back("A armadura do pilar leva o arrancamento: pelo menos " + decimal(tensionMost * count / (500e6 / 1.15) * 1e4, 2) + " cm² de CA-50 vertical ao lado dos chumbadores, ancorada além do cone. As barras longitudinais do pilar já servem, se chegarem ao topo.");
    if (!j.outside) out.notes.push_back("Um chumbador atrás da ponta do banzo e outro dentro do U, com a porca apertando a alma dele na chapa.");
    if (m.supports().count(j.node) && (!m.supports().at(j.node).ux || !m.supports().at(j.node).ud)) out.notes.push_back("Este apoio desliza numa direção: use furos alongados nela e porca sem aperto total.");
    out.notes.push_back("Chapa com " + mm(kGrout) + " de argamassa embaixo e fck de " + decimal(j.fck / 1e6, 0) + " MPa no pilar. O banzo cobre metade do comprimento da chapa, e só essa parte da solda conta.");

    const double rod = std::ceil((j.embedment + kGrout + j.plate + 2.5 * d) * 200 - 1e-6) / 200;
    out.bolts = count;
    out.parts.push_back({Part::Kind::Anchor, "Chumbador " + size.name + " × " + mm(rod), steel.name, double(count), count * (7850 * area(d) * rod + 7850 * (3 * d * 3 * d * 0.0125 + 3 * 1.2 * area(d) * d)), 1});
    out.parts.push_back({Part::Kind::Plate, plateName(width, length, j.plate), plate.name, 1, plateMass(width, length, j.plate), 2});
    out.parts.push_back({Part::Kind::Weld, "Solda de filete " + mm(j.weld), j.electrode ? "E70XX" : "E60XX", length, 7850 * length * j.weld * j.weld / 2, 3});
    sheet.fact("Maior força para baixo", kn(pressed)), sheet.fact("Maior arrancamento", kn(lifted)), sheet.fact("Maior força horizontal", kn(pushed));
    sheet.fact("Chapa", mm(width) + " × " + mm(length) + " × " + mm(j.plate));
    if (out.quick) return;

    using Ink = View::Ink;
    const double inward = dot(chord.out, chord.axes.x) > 0 ? 1 : -1;
    View top{"CHAPA, VISTA DE CIMA", {}, {}, {}, {}}, side{"ELEVAÇÃO", {}, {}, {}, {}};
    top.lines.push_back(rectangle(Ink::Hidden, -j.blockY / 2, j.blockY / 2, -j.blockX / 2, j.blockX / 2));
    top.lines.push_back(rectangle(Ink::Plate, -length / 2, length / 2, -width / 2, width / 2));
    const double far = j.blockY / 2 + 0.12;
    const double from = node.beyond ? -far : 0;  // sobre um pilar de oitão, o banzo passa direto
    for (double y : {-p.d / 2, -p.d / 2 + p.tf, p.d / 2 - p.tf, p.d / 2}) top.lines.push_back(stroke(Ink::Profile, {from, y}, {far, y}));
    if (!node.beyond) top.lines.push_back(stroke(Ink::Profile, {0, -p.d / 2}, {0, p.d / 2}));
    for (double y : {-1.0, 1.0}) top.lines.push_back(stroke(Ink::Weld, {0, y * (p.d / 2 + 0.001)}, {length / 2, y * (p.d / 2 + 0.001)}));
    for (const auto& q : spots) top.dots.push_back({q, d, true});
    top.sizes.push_back({{-length / 2, -j.blockX / 2 - 0.03}, {length / 2, -j.blockX / 2 - 0.03}, millimetres(length), -1});
    top.sizes.push_back({{-j.blockY / 2 - 0.03, -width / 2}, {-j.blockY / 2 - 0.03, width / 2}, millimetres(width), 1});
    if (along > 0) top.sizes.push_back({{-along, j.blockX / 2 + 0.02}, {along, j.blockX / 2 + 0.02}, millimetres(2 * along), 1});
    if (aside > 0) top.sizes.push_back({{far + 0.03, -aside}, {far + 0.03, aside}, millimetres(2 * aside), -1});
    top.labels.push_back({spots.front(), {-j.blockY / 2 - 0.02, j.blockX / 2 + 0.07}, "1: " + std::to_string(count) + " chumb. " + size.name});
    top.labels.push_back({{-length / 2 + 0.01, -width / 2 + 0.01}, {-j.blockY / 2 - 0.02, -j.blockX / 2 - 0.08}, "2: chapa " + millimetres(j.plate)});
    top.labels.push_back({{length / 4, p.d / 2}, {far + 0.02, j.blockX / 2 + 0.07}, "3: filete " + millimetres(j.weld) + ", dos 2 lados"});
    const double low = -j.plate - kGrout, deep = low - j.embedment;
    side.lines.push_back(rectangle(Ink::Plate, -length / 2, length / 2, -j.plate, 0));
    side.lines.push_back({Ink::Hidden, {{-j.blockY / 2, deep - 0.08}, {-j.blockY / 2, low}, {j.blockY / 2, low}, {j.blockY / 2, deep - 0.08}}, false});
    if (node.beyond)
        for (double y : {0.0, p.bf}) side.lines.push_back(stroke(Ink::Profile, {from, y}, {far, y}));
    else side.lines.push_back({Ink::Profile, {{far, 0}, {0, 0}, {0, p.bf}, {far, p.bf}}, false});
    side.lines.push_back(stroke(Ink::Profile, {from, p.tw}, {far, p.tw}));
    for (const auto& q : spots) {
        if (q.y < 0) continue;
        const double seat = !j.outside && q.x > 0 ? p.tw : 0;
        side.lines.push_back(rectangle(Ink::Plate, q.x - d / 2, q.x + d / 2, deep, seat + 2.5 * d));
        side.lines.push_back(rectangle(Ink::Plate, q.x - 1.5 * d, q.x + 1.5 * d, deep, deep + 0.0125));
        side.lines.push_back(rectangle(Ink::Plate, q.x - 0.9 * d, q.x + 0.9 * d, seat, seat + d));
    }
    side.sizes.push_back({{-j.blockY / 2 - 0.03, deep}, {-j.blockY / 2 - 0.03, low}, millimetres(j.embedment), 1});
    side.labels.push_back({{far - 0.02, p.bf / 2}, {far + 0.03, p.bf + 0.04}, chord.name + ": " + chord.section});
    out.views.push_back(top), out.views.push_back(side);

    // No 3D: x do nó para dentro do vão, y para cima.
    const Point3 across = chord.axes.y, inside = times(chord.axes.x, inward);
    const Point3 flat = [&] {
        Point3 v{inside.x, inside.y, 0};
        return times(v, 1 / std::sqrt(dot(v, v)));
    }();
    const Frame at{plus(m.point3d(j.node), {0, 0, -centre}), flat, {0, 0, 1}, across};
    at.box(out.blocks, -length / 2, length / 2, -j.plate, 0, -width / 2, width / 2);
    for (const auto& q : spots) {
        const double seat = !j.outside && q.x > 0 ? p.tw : 0;
        at.bolt(out.blocks, q.x, 0, q.y, 0.6 * d, 1, deep, seat + 2.5 * d), at.bolt(out.blocks, q.x, 0, q.y, d, 1, seat, seat + d);
    }
}

// ------------------------------------------------------------------ pilar de aço com tesoura
// O pilar I, H ou W que passa ou acaba no nó.
struct Post {
    Bar bar;
    bool below = false, above = false;  // de que lado do nó ele está
};
std::optional<Post> steelPost(const StructuralModel& m, int node) {
    std::optional<Post> out;
    for (int id : steelAt(m, node))
        if (Bar b; m.vertical(id) && barOf(m, id, node, b) && b.p.family == Family::I) {
            if (!out) out = Post{b, false, false};
            (b.out.z < 0 ? out->below : out->above) = true;
            if (b.out.z < 0) out->bar = b;
        }
    return out;
}

// Banzo e diagonais de chapa dobrada que chegam à mesa do pilar, cortados rente à chapa de topo.
struct PortalNode {
    Post post;
    Point3 inward, side;      // da mesa para o vão; atravessado à tesoura
    std::vector<Bar> bars;    // da de baixo para a de cima
    std::size_t chord = 0;    // o banzo: a mais larga
    std::string error;
};
// bar: uma das barras do lado que se quer; 0, o único lado.
PortalNode portalNode(const StructuralModel& m, int node, int bar = 0) {
    PortalNode out;
    const auto post = steelPost(m, node);
    if (!post) return out.error = "Não há pilar de aço I, H ou W de pé neste nó.", out;
    out.post = *post;
    const auto& axes = post->bar.axes;
    double way = 0;
    if (Bar own; bar && barOf(m, bar, node, own, true)) way = dot(own.out, axes.y);
    for (int id : steelAt(m, node)) {
        Bar b;
        if (m.vertical(id) || m.elements().at(id).steel.sheeted || !barOf(m, id, node, b, true) || !openU(b.p) || b.p.lip > 0) continue;
        const double towards = dot(b.out, axes.y);
        if (std::abs(dot(b.out, axes.z)) > 0.02 || std::abs(towards) < 0.2 || std::abs(dot(b.axes.y, axes.z)) < 0.98) continue;  // de través, em pé ou de lado
        if (bar && way * towards < 0) continue;
        if (way * towards < 0) return out.error = "Há tesoura dos dois lados do pilar: diga uma barra do lado desta chapa.", out;
        way = towards, out.bars.push_back(b);
    }
    if (out.bars.empty() || (bar && std::none_of(out.bars.begin(), out.bars.end(), [&](const Bar& b) { return b.id == bar; }))) return out.error = "Não há banzo nem diagonal em U chegando de frente à mesa do pilar neste nó.", out;
    out.inward = times(axes.y, way > 0 ? 1 : -1), out.side = axes.z;
    std::sort(out.bars.begin(), out.bars.end(), [](const Bar& a, const Bar& b) { return a.out.z < b.out.z; });
    for (std::size_t i = 0; i < out.bars.size(); ++i)
        if (out.bars[i].p.d > out.bars[out.chord].p.d + 1e-6) out.chord = i;
    return out;
}
// Cada barra na face da chapa: y para cima, a partir do nó.
struct OnPlate {
    const Bar* bar;
    double c = 0, y = 0, low = 0, high = 0, moved = 0;  // cosseno com a horizontal; eixo, beiradas e quanto andou
};
constexpr double kBetween = 0.010;  // entre uma barra e outra, para as duas soldas
std::vector<OnPlate> onPlate(const PortalNode& node, double reach) {
    std::vector<OnPlate> out;
    for (const auto& b : node.bars) {
        OnPlate q{&b, dot(b.out, node.inward), 0, 0, 0, 0};
        const double centre = chordCentre(b.p), up = b.axes.z.z > 0 ? b.p.bf - centre : centre;
        q.y = reach * b.out.z / q.c, q.high = q.y + up / q.c, q.low = q.y - (b.p.bf - up) / q.c;
        out.push_back(q);
    }
    // O banzo fica no lugar; quem encosta nele se afasta.
    const auto shift = [](OnPlate& q, double by) { q.y += by, q.low += by, q.high += by, q.moved += by; };
    for (std::size_t i = node.chord + 1; i < out.size(); ++i)
        if (const double lack = out[i - 1].high + kBetween - out[i].low; lack > 0) shift(out[i], lack);
    for (std::size_t i = node.chord; i-- > 0;)
        if (const double lack = out[i].high + kBetween - out[i + 1].low; lack > 0) shift(out[i], -lack);
    return out;
}
// Do nó à face de dentro da chapa de topo, ao longo de uma barra presa à mesa do pilar; 0 se ela não é uma delas.
double plateAt(const StructuralModel& m, const PortalNode& portal, int node) {
    for (const auto& [id, j] : m.joints())
        if (j.kind == JointKind::Portal && j.node == node && (!j.bar || std::any_of(portal.bars.begin(), portal.bars.end(), [&, bar = j.bar](const Bar& b) { return b.id == bar; }))) return j.plate;
    return 0.0125;
}
double portalReach(const StructuralModel& m, int node, const Bar& bar) {
    if (!steelPost(m, node)) return 0;
    const auto portal = portalNode(m, node, bar.id);
    if (!portal.error.empty()) return 0;
    return (portal.post.bar.p.d / 2 + plateAt(m, portal, node)) / dot(bar.out, portal.inward);
}
// Força que a barra faz no nó.
Point3 pushOf(const StructuralModel& m, const Bar& b, const End& e, int node) {
    const double sign = m.elements().at(b.id).start == node ? 1 : -1;
    return times(plus(times(b.axes.x, e.n), plus(times(b.axes.y, -e.vy), times(b.axes.z, -e.vz))), sign);
}

// As barras soldadas de topo numa chapa, e a chapa aparafusada na mesa do pilar com uma fileira acima e outra abaixo delas.
void designPortal(const StructuralModel& m, const Joint& j, const Ends& ends, JointDesign& out, Sheet& sheet) {
    const auto node = portalNode(m, j.node, j.bar);
    if (!node.error.empty()) return out.errors.push_back(node.error), void();
    const Bar& column = node.post.bar;
    const auto& c = column.p;
    const auto f = fastenerOf(j);
    const auto plate = plateSteels()[static_cast<std::size_t>(j.steel)];
    const double reach = c.d / 2 + j.plate, dh = hole(f.d), dn = netHole(f.d), fw = electrode(j.electrode);
    const auto placed = onPlate(node, reach);
    const Bar& chord = node.bars[node.chord];
    std::string names;
    for (const auto& b : node.bars) names += (names.empty() ? "" : ", ") + b.name, out.bars.push_back(b.id);
    out.bars.push_back(column.id), out.place = names + " em " + column.name;
    const double y1 = placed.front().low - j.offset, y2 = placed.back().high + j.offset, apart = y2 - y1, low = y1 - j.edge, high = y2 + j.edge, height = high - low;
    const double width = j.width > 0 ? j.width : std::ceil(std::max(chord.p.d + 2 * (j.weld + 0.005), j.gauge + 2 * j.edge) * 200 - 1e-6) / 200;
    sheet.size("Distância entre as colunas de parafusos, pela alma do pilar", j.gauge, std::max(c.tw + 2 * std::max(column.k - c.tf, 0.0) + 1.5 * f.d, minimumPitch(f.d)), true);
    sheet.size("Distância do parafuso às barras", j.offset, f.d + 0.012, true);
    sheet.size("Distância do parafuso à borda", std::min(j.edge, (width - j.gauge) / 2), minimumEdge(f.d), true);
    sheet.size("Distância do parafuso à borda da mesa do pilar", (c.bf - j.gauge) / 2, minimumEdge(f.d), true);
    sheet.size("Largura da chapa de topo", width, chord.p.d + 2 * j.weld, true);
    if (chord.p.d > c.bf + 1e-6) out.failures.push_back("O banzo tem " + mm(chord.p.d) + " de largura e a mesa do pilar só " + mm(c.bf) + ": escolha um pilar de mesa mais larga ou um banzo mais estreito.");
    double moved = 0;
    for (const auto& q : placed) moved = std::max(moved, std::abs(q.moved));
    sheet.size("Afastamento da diagonal na chapa", moved, c.d / 4, false);
    for (const auto& b : node.bars) sheet.size("Solda das barras, perna", j.weld, std::max(1.5 * b.p.tf, 0.004), false), sheet.size("Solda das barras, perna", j.weld, std::min(b.p.tf, 0.003), true);

    const double strip = std::min(width / 2, j.gauge / 2 + 1.75 * j.offset), bending = width * j.plate * j.plate / 4 * plate.fy / kGammaYield;
    auto web = column.web();
    const auto& first = ends.at(chord.id, j.node);
    double pullMost = 0, pushMost = 0, slideMost = 0, turnMost = 0;
    for (std::size_t i = 0; i < first.size(); ++i) {
        const auto& where = first[i].name;
        double v = 0, s = 0, turn = 0, spin = 0, top = 0, bottom = 0, pulling = 0, net = 0;
        std::vector<double> pulls(placed.size(), 0);
        for (std::size_t k = 0; k < placed.size(); ++k) {
            const auto& q = placed[k];
            const auto& own = ends.at(q.bar->id, j.node);
            if (i >= own.size()) continue;
            const auto& e = own[i];
            const Point3 force = pushOf(m, *q.bar, e, j.node);
            const double h = dot(force, node.inward), up = force.z, aside = dot(force, node.side);
            v += up, s += aside, net += h;
            turn += (std::hypot(e.vy, e.vz)) * reach / q.c + std::abs(e.my);  // o cortante da barra, do eixo do pilar até a chapa, e o momento no plano da tesoura, se ela não é rotulada
            spin += std::abs(e.mz);  // de lado
            turnMost = std::max(turnMost, std::abs(h * q.moved));
            // Quem empurra encosta direto na mesa; só quem puxa vai para os parafusos.
            if (h > 0) pulls[k] = h, pulling += h, top += h * (q.y - y1) / apart, bottom += h * (y2 - q.y) / apart;
            else {
                const double spread = q.high - q.low + 2 * j.weld + 2 * j.plate;
                const bool end = !(node.post.above && node.post.below) && std::min(high - q.y, q.y - low) < c.d;
                sheet.check("Alma do pilar, escoamento sob a barra comprimida", -h, webYield(web, spread, end), where);
                sheet.check("Alma do pilar, enrugamento", -h, webCrippling(web, spread, end), where);
                pushMost = std::max(pushMost, -h);
            }
            // Solda em toda a volta do U.
            const double around = 2 * q.bar->p.bf + q.bar->p.d, t = std::min(q.bar->p.tf, j.plate), fu = std::min(q.bar->fu, plate.fu);
            // De frente, a chapa fina resiste t · fu / 1,55; ao longo, só a parcela do filete longitudinal. Em chapa acima de 2,5 mm conta também o metal da solda.
            // A normal da barra se espalha em toda a volta; inclinada, parte dela corre ao longo da solda. O cortante fica nas mesas, que estão de pé, e o de lado, na alma.
            const double wide = q.bar->p.d, tall = q.bar->p.bf, low1 = tall * tall / around, upright = 2 * (tall * tall * tall / 12 + tall * (tall / 2 - low1) * (tall / 2 - low1)) + wide * low1 * low1;
            const double across = std::abs(e.n) / around + std::abs(e.mz) / (tall * wide + wide * wide / 6) + std::abs(e.my) * std::max(tall - low1, low1) / upright, lengthwise = std::hypot(across * std::sqrt(std::max(0.0, 1 - q.c * q.c)) + std::abs(e.vz) / (2 * q.bar->p.bf), e.vy / q.bar->p.d);
            sheet.check("Chapa das barras junto à solda", std::hypot(across / (t * fu / 1.55), lengthwise / (thinFillet(t, 25 * t, fu, 1, fw) / (25 * t))), 1, where, Check::Unit::Plain);
            if (t > 0.0025) sheet.check("Solda das barras na chapa (por mm)", std::hypot(across, lengthwise) / 1000, std::min(0.75 * 0.7 * j.weld * fw / 1.65, fillet(j.weld, fw)) / 1000, where);
        }
        top += turn / apart, bottom += turn / apart;
        pullMost = std::max(pullMost, pulling), slideMost = std::max(slideMost, std::hypot(v, s));
        const double cut = std::hypot(v, s) / 4, row = std::max(top, bottom) + spin / j.gauge, each = row / 2;
        sheet.check("Parafusos, corte", cut, f.shear, where);
        sheet.check("Chapa de topo, pressão dos parafusos", cut, bearing(j.plate, plate.fu, f.d, std::min(j.edge, j.offset) - dh / 2), where);
        sheet.check("Mesa do pilar, pressão dos parafusos", cut, bearing(c.tf, column.fu, f.d, 2 * f.d), where);
        if (each < 1) continue;
        const auto pry = prying(each, f.pull, j.offset, j.edge, strip, f.d, plate.fu);
        const double extra = pry.extra(each, j.plate);
        sheet.check("Parafusos tracionados, sem alavanca", each, f.pull, where);
        sheet.check("Chapa de topo, espessura com alavanca", pry.needed, j.plate, where, Check::Unit::Length);
        sheet.check("Parafusos, corte com tração e alavanca", std::pow((each + extra) / f.pull, 2) + std::pow(cut / f.shear, 2), 1, where, Check::Unit::Plain);
        // Entre uma barra e outra a chapa vence o vão sozinha.
        for (std::size_t k = 0; k + 1 < placed.size(); ++k)
            for (double y : {placed[k].high, placed[k + 1].low}) {
                double moment = top * (y2 - y);
                for (std::size_t o = k + 1; o < placed.size(); ++o) moment -= pulls[o] * (placed[o].y - y);
                sheet.check("Chapa de topo entre as barras, flexão", moment, bending, where, Check::Unit::Moment);
            }
        // Mesa do pilar: como na viga com chapa de topo, com a fileira de cima perto da ponta se o pilar acaba aqui.
        const double b = (j.gauge - c.tw) / 2, far = std::min(3.5 * b, 1.75 * b + apart / 2), near = node.post.above && node.post.below ? far : std::min(far, 1.75 * b + j.edge);
        sheet.check("Mesa do pilar, espessura com alavanca", prying(each, f.pull, b, (c.bf - j.gauge) / 2, near, f.d, column.fu).needed, c.tf, where, Check::Unit::Length);
        sheet.check("Alma do pilar, tração junto aos parafusos", row, tensionYield(near * c.tw, column.fy), where);
    }
    sheet.fact("Maior força que puxa a chapa", kn(pullMost)), sheet.fact("Maior força que empurra", kn(pushMost)), sheet.fact("Maior força ao longo da chapa", kn(slideMost));
    sheet.fact("Chapa de topo", mm(width) + " × " + mm(std::ceil(height * 1000 - 1e-6) / 1000) + " × " + mm(j.plate));
    if (moved > 5e-4) {
        sheet.fact("Afastamento da diagonal na chapa", mm(std::ceil(moved * 1000) / 1000));
        out.notes.push_back("A diagonal anda na chapa para não encostar no banzo. Ela deixa de cruzar o eixo do pilar e leva a ele até " + decimal(turnMost / 1e3, 1) + " kN·m, que a verificação da barra não inclui.");
    }
    out.notes.push_back("As pontas das barras são cortadas rente à chapa e soldadas em toda a volta. A ligação foi calculada como rótula no eixo do pilar: o engaste vem dos dois banzos.");
    const double length = [&] {
        double sum = 0;
        for (const auto& b : node.bars) sum += 2 * b.p.bf + b.p.d;
        return sum;
    }();
    out.bolts = 4;
    out.parts.push_back({Part::Kind::Bolt, "Parafuso " + f.text, f.grade.name, 4, 4 * boltMass(f.d, j.plate + c.tf), 1});
    out.parts.push_back({Part::Kind::Plate, plateName(width, height, j.plate), plate.name, 1, plateMass(width, height, j.plate), 2});
    out.parts.push_back({Part::Kind::Weld, "Solda de filete " + mm(j.weld), j.electrode ? "E70XX" : "E60XX", length, 7850 * length * j.weld * j.weld / 2, 3});
    if (out.quick) return;
    (void)dn;

    using Ink = View::Ink;
    // Elevação: x para dentro do vão, y para cima.
    View side{"ELEVAÇÃO", {}, {}, {}, {}}, front{"CHAPA DE TOPO, DE FRENTE", {}, {}, {}, {}};
    const double face = c.d / 2, far = reach + 0.25, above = node.post.above || !node.post.below ? high + 0.12 : high, below = node.post.below ? low - 0.12 : low;
    for (double x : {-face, -face + c.tf, face - c.tf, face}) side.lines.push_back(stroke(Ink::Profile, {x, below}, {x, above}));
    if (!node.post.above) side.lines.push_back(stroke(Ink::Profile, {-face, above}, {face, above}));
    side.lines.push_back(rectangle(Ink::Plate, face, reach, low, high));
    int number = 0;
    for (const auto& q : placed) {
        const double slope = q.bar->out.z / q.c, t = q.bar->p.tw / q.c;
        const auto at = [&](double x, double y) { return Spot{x, y + (x - reach) * slope}; };
        side.lines.push_back({Ink::Profile, {at(far, q.low), at(reach, q.low), at(reach, q.high), at(far, q.high)}, false});
        const double back = q.bar->axes.z.z > 0 ? q.low + t : q.high - t;
        side.lines.push_back(stroke(Ink::Profile, at(reach, back), at(far, back)));
        side.lines.push_back(stroke(Ink::Axis, {0, q.y - reach * slope}, at(far + 0.03, q.y)));
        for (double y : {q.low, q.high}) side.lines.push_back(stroke(Ink::Weld, {reach + 0.001, y}, {reach + 0.001, y + (y == q.low ? 0.006 : -0.006)}));
        const Spot tip = at(far + 0.05, q.y);
        side.labels.push_back({at(far - 0.02, q.y), {tip.x, tip.y + 0.01 * (number++ % 2)}, q.bar->name + ": " + q.bar->section});
        front.lines.push_back({Ink::Profile, {{-q.bar->p.d / 2, q.low}, {q.bar->p.d / 2, q.low}, {q.bar->p.d / 2, q.high}, {-q.bar->p.d / 2, q.high}}, true});
        const double tw = q.bar->p.tf, open = q.bar->axes.z.z > 0 ? q.high : q.low, shut = q.bar->axes.z.z > 0 ? q.low + t : q.high - t;
        front.lines.push_back({Ink::Profile, {{-q.bar->p.d / 2 + tw, open}, {-q.bar->p.d / 2 + tw, shut}, {q.bar->p.d / 2 - tw, shut}, {q.bar->p.d / 2 - tw, open}}, false});
    }
    for (double y : {y1, y2}) side.lines.push_back(rectangle(Ink::Plate, face - c.tf - 0.8 * f.d, reach + 0.7 * f.d, y - f.d / 2, y + f.d / 2));
    side.sizes.push_back({{-face - 0.03, y1}, {-face - 0.03, y2}, millimetres(std::round(apart * 1000) / 1000), 1});
    side.labels.push_back({{face + j.plate / 2, high - 0.005}, {far + 0.03, high + 0.06}, "2: chapa " + millimetres(j.plate)});
    side.labels.push_back({{-face, (low + below) / 2}, {-face - 0.10, below - 0.02}, column.name + ": " + column.section});
    for (double x : {-c.bf / 2, c.bf / 2}) front.lines.push_back(stroke(Ink::Hidden, {x, low - 0.06}, {x, node.post.above ? high + 0.06 : high}));
    front.lines.push_back(rectangle(Ink::Plate, -width / 2, width / 2, low, high));
    for (double y : {y1, y2})
        for (double x : {-1.0, 1.0}) front.dots.push_back({{x * j.gauge / 2, y}, f.d, false});
    front.sizes.push_back({{-j.gauge / 2, high + 0.03}, {j.gauge / 2, high + 0.03}, millimetres(j.gauge), 1});
    front.sizes.push_back({{-width / 2, low - 0.03}, {width / 2, low - 0.03}, millimetres(width), -1});
    front.sizes.push_back({{width / 2 + 0.03, low}, {width / 2 + 0.03, y1}, millimetres(j.edge), -1});
    front.sizes.push_back({{width / 2 + 0.03, y1}, {width / 2 + 0.03, y2}, millimetres(std::round(apart * 1000) / 1000), -1});
    front.labels.push_back({{j.gauge / 2, y2}, {width / 2 + 0.08, high + 0.05}, "1: 4 paraf. " + f.text});
    front.labels.push_back({{chord.p.d / 2, placed[node.chord].low + 0.01}, {width / 2 + 0.08, low - 0.05}, "3: filete " + millimetres(j.weld) + " em volta"});
    out.views.push_back(side), out.views.push_back(front);

    const Frame at{m.point3d(j.node), node.inward, {0, 0, 1}, node.side};
    at.box(out.blocks, face, reach, low, high, -width / 2, width / 2);
    for (double y : {y1, y2})
        for (double z : {-1.0, 1.0}) at.bolt(out.blocks, 0, y, z * j.gauge / 2, f.d, 0, reach, reach + 0.65 * f.d), at.bolt(out.blocks, 0, y, z * j.gauge / 2, f.d, 0, face - c.tf - 0.8 * f.d, face - c.tf);
}

// Chapa soldada sob o banzo de baixo, aparafusada na chapa que fecha o topo do pilar. x ao longo do banzo, y atravessado.
void designCap(const StructuralModel& m, const Joint& j, const Ends& ends, JointDesign& out, Sheet& sheet) {
    const auto node = trussNode(m, j.node);
    if (!node.error.empty()) return out.errors.push_back("O apoio de tesoura vai num banzo em U com barras dentro dele. " + node.error), void();
    const Bar& chord = node.chord;
    const auto post = steelPost(m, j.node);
    if (!post || post->above) return out.errors.push_back("Não há pilar de aço I, H ou W acabando embaixo deste nó."), void();
    if (chord.axes.z.z < 0.7) return out.errors.push_back("O banzo precisa estar deitado, com a abertura para cima: a alma dele é que assenta na chapa."), void();
    const Bar& column = post->bar;
    const auto &p = chord.p, &c = column.p;
    out.place = chord.name + " em " + column.name;
    const auto f = fastenerOf(j);
    const auto plate = plateSteels()[static_cast<std::size_t>(j.steel)];
    const Point3 across = chord.axes.y;
    const bool strong = std::abs(dot(column.axes.y, across)) > 0.7;  // a altura do pilar atravessa a tesoura
    const double halfAcross = (strong ? c.d : c.bf) / 2, halfAlong = (strong ? c.bf : c.d) / 2, centre = chordCentre(p), fw = electrode(j.electrode);
    const double aside = std::max(p.d / 2, halfAcross) + j.offset;
    const double width = j.width > 0 ? j.width : std::ceil(2 * (aside + j.edge) * 200 - 1e-6) / 200, length = j.height > 0 ? j.height : std::ceil(std::max({2 * halfAlong + 0.010, 2 * j.edge, 0.100}) * 200 - 1e-6) / 200;
    sheet.size("Distância do parafuso ao banzo e ao pilar", j.offset, f.d + 0.012, true);
    sheet.size("Distância do parafuso à borda", std::min(length / 2, width / 2 - aside), minimumEdge(f.d), true);
    sheet.size("Comprimento da chapa, ao longo do banzo", length, 2 * halfAlong, true);
    welds(sheet, "do banzo na chapa", j.weld, std::min(p.tw, j.plate), 1);
    sheet.size("Solda do banzo, perna", j.weld, std::max(p.tw, 0.003), false);
    welds(sheet, "da chapa no pilar", j.webWeld, std::min(c.tw, j.plate), 1);
    std::vector<std::pair<Bar, const std::vector<End>*>> arriving;
    std::size_t cases = 0;
    for (int id : m.elementsOf(j.node)) {
        if (id == column.id) continue;
        Bar b;
        if (!anyBar(m, id, j.node, b)) {
            out.failures.push_back(m.elementName(id) + " também chega aqui e não é uma barra de aço que o programa saiba medir.");
            continue;
        }
        out.bars.push_back(id), arriving.push_back({b, &ends.at(id, j.node)}), cases = std::max(cases, arriving.back().second->size());
    }
    out.bars.push_back(column.id);
    const double line = 2 * thinFillet(std::min(p.tw, j.plate), length, chord.fu, j.weld, fw), lever = aside - std::min(p.d / 2, halfAcross), band = std::min(length, 2 * lever);
    const double walls = p.tf + 4 * j.plate;  // a mesa do banzo cruza a alma do pilar: a força espalha a 45° nas duas chapas
    double lifted = 0, pressed = 0, pushed = 0;
    for (std::size_t i = 0; i < cases; ++i) {
        Point3 total{};
        std::string where;
        for (const auto& [b, list] : arriving) {
            if (i >= list->size()) continue;
            total = plus(total, pushOf(m, b, (*list)[i], j.node)), where = (*list)[i].name;
        }
        const double down = std::max(-total.z, 0.0), up = std::max(total.z, 0.0), h1 = std::abs(dot(total, across)), h2 = std::abs(dot(total, chord.axes.x)), sideways = std::hypot(h1, h2);
        lifted = std::max(lifted, up), pressed = std::max(pressed, down), pushed = std::max(pushed, sideways);
        // A força horizontal passa no eixo do banzo: o binário até a junta das chapas vai para os parafusos.
        const double tip = centre + j.plate, each = std::max(up / 2 + h1 * tip / (2 * aside) + h2 * tip / length - down / 2, 0.0), cut = sideways / 2;
        sheet.check("Parafusos, corte", cut, f.shear, where);
        sheet.check("Chapas, pressão dos parafusos", cut, bearing(j.plate, plate.fu, f.d, std::min(length / 2, width / 2 - aside) - hole(f.d) / 2), where);
        if (each > 1) {
            sheet.check("Parafusos, tração", each, f.pull, where);
            sheet.check("Parafusos, corte com tração", std::pow(cut / f.shear, 2) + std::pow(each / f.pull, 2), 1, where, Check::Unit::Plain);
            sheet.check("Chapas, espessura pela tração dos parafusos", std::sqrt(4 * each * lever * kGammaYield / (plate.fy * band)), j.plate, where, Check::Unit::Length);
        }
        sheet.check("Mesas do banzo, compressão no apoio", down, 2 * p.tf * std::min(c.tw + 4 * j.plate, length) * chord.fy / 1.20, where);
        sheet.check("Alma do pilar sob as mesas do banzo", down, strong ? 2 * tensionYield(walls * c.tw, column.fy) : tensionYield(std::min(c.flat, p.d + walls) * c.tw, column.fy), where);
        sheet.check("Solda do banzo na chapa", std::hypot(up, sideways), line, where);
        sheet.check("Solda da chapa no pilar (por mm)", std::hypot(up, sideways) / (2 * c.flat) / 1000, fillet(j.webWeld, fw) / 1000, where);
    }
    sheet.fact("Maior força para baixo", kn(pressed)), sheet.fact("Maior arrancamento", kn(lifted)), sheet.fact("Maior força horizontal", kn(pushed));
    sheet.fact("Chapas", "2 de " + mm(width) + " × " + mm(length) + " × " + mm(j.plate));
    out.notes.push_back("Duas chapas iguais: uma soldada embaixo do banzo, na oficina, e outra fechando o topo do pilar, com um parafuso de cada lado. A de baixo leva filete em toda a volta do pilar; só os da alma contam.");
    out.bolts = 2;
    const double first = 2 * length, second = 2 * c.flat + 4 * c.bf - 2 * c.tw;
    out.parts.push_back({Part::Kind::Bolt, "Parafuso " + f.text, f.grade.name, 2, 2 * boltMass(f.d, 2 * j.plate), 1});
    out.parts.push_back({Part::Kind::Plate, plateName(width, length, j.plate), plate.name, 2, 2 * plateMass(width, length, j.plate), 2});
    out.parts.push_back({Part::Kind::Weld, "Solda de filete " + mm(j.weld), j.electrode ? "E70XX" : "E60XX", first, 7850 * first * j.weld * j.weld / 2, 3});
    out.parts.push_back({Part::Kind::Weld, "Solda de filete " + mm(j.webWeld), j.electrode ? "E70XX" : "E60XX", second, 7850 * second * j.webWeld * j.webWeld / 2, 4});
    if (out.quick) return;

    using Ink = View::Ink;
    View top{"CHAPA, VISTA DE CIMA", {}, {}, {}, {}}, cut{"CORTE ATRAVESSADO AO BANZO", {}, {}, {}, {}};
    const double far = length / 2 + 0.12;
    top.lines.push_back(rectangle(Ink::Plate, -length / 2, length / 2, -width / 2, width / 2));
    profileCut(top, c, 0, 0, !strong, Ink::Hidden);
    for (double y : {-p.d / 2, -p.d / 2 + p.tf, p.d / 2 - p.tf, p.d / 2}) top.lines.push_back(stroke(Ink::Profile, {-far, y}, {far, y}));
    for (double y : {-1.0, 1.0}) {
        top.lines.push_back(stroke(Ink::Weld, {-length / 2, y * (p.d / 2 + 0.001)}, {length / 2, y * (p.d / 2 + 0.001)}));
        top.dots.push_back({{0, y * aside}, f.d, false});
    }
    top.sizes.push_back({{-length / 2, -width / 2 - 0.03}, {length / 2, -width / 2 - 0.03}, millimetres(length), -1});
    top.sizes.push_back({{-far - 0.03, -width / 2}, {-far - 0.03, width / 2}, millimetres(width), 1});
    top.sizes.push_back({{far + 0.03, -aside}, {far + 0.03, aside}, millimetres(std::round(2 * aside * 1000) / 1000), -1});
    top.labels.push_back({{0, aside}, {far + 0.05, width / 2 + 0.05}, "1: 2 paraf. " + f.text});
    top.labels.push_back({{length / 2 - 0.01, -width / 2 + 0.01}, {far + 0.05, -width / 2 - 0.05}, "2: 2 chapas " + millimetres(j.plate)});
    cut.lines.push_back(rectangle(Ink::Plate, -width / 2, width / 2, 0, j.plate)), cut.lines.push_back(rectangle(Ink::Plate, -width / 2, width / 2, -j.plate, 0));
    if (p.family == Family::Folded)
        for (const auto& loop : sections::drawn(metal::cold::foldedOf(p), 4)) {
            View::Line shape{Ink::Profile, {}, true};
            for (const auto& q : loop) shape.points.push_back({q[1], j.plate + centre + q[0]});
            cut.lines.push_back(shape);
        }
    for (double x : strong ? std::vector<double>{-c.d / 2, -c.d / 2 + c.tf, c.d / 2 - c.tf, c.d / 2} : std::vector<double>{-c.bf / 2, -c.tw / 2, c.tw / 2, c.bf / 2}) cut.lines.push_back(stroke(Ink::Profile, {x, -j.plate}, {x, -j.plate - 0.20}));
    for (double y : {-1.0, 1.0}) {
        cut.lines.push_back(rectangle(Ink::Plate, y * aside - f.d / 2, y * aside + f.d / 2, -j.plate - 1.3 * f.d, j.plate + 0.7 * f.d));
        cut.lines.push_back(stroke(Ink::Weld, {y * (p.d / 2 + 0.001), j.plate}, {y * (p.d / 2 + 0.001), j.plate + j.weld}));
    }
    cut.labels.push_back({{p.d / 2, j.plate + j.weld}, {width / 2 + 0.05, j.plate + 0.06}, "3: filete " + millimetres(j.weld) + ", dos 2 lados"});
    cut.labels.push_back({{halfAcross, -j.plate - 0.003}, {width / 2 + 0.05, -j.plate - 0.05}, "4: filete " + millimetres(j.webWeld) + " em volta"});
    cut.labels.push_back({{0, j.plate + p.bf}, {width / 2 + 0.05, j.plate + p.bf + 0.06}, chord.name + ": " + chord.section});
    cut.labels.push_back({{-halfAcross, -j.plate - 0.15}, {-width / 2 - 0.05, -j.plate - 0.17}, column.name + ": " + column.section});
    out.views.push_back(top), out.views.push_back(cut);
    const Frame at{plus(m.point3d(j.node), {0, 0, -centre}), chord.axes.x, {0, 0, 1}, across};
    at.box(out.blocks, -length / 2, length / 2, -j.plate, 0, -width / 2, width / 2), at.box(out.blocks, -length / 2, length / 2, -2 * j.plate, -j.plate, -width / 2, width / 2);
    for (double y : {-1.0, 1.0}) at.bolt(out.blocks, 0, 0, y * aside, f.d, 1, 0, 0.65 * f.d), at.bolt(out.blocks, 0, 0, y * aside, f.d, 1, -2 * j.plate - 0.8 * f.d, -2 * j.plate);
}

// Terça que acaba na alma do pilar de aço, entre as mesas dele.
struct FinSeat {
    Bar own, column;
    std::string error;
};
FinSeat finSeat(const StructuralModel& m, int node, int bar) {
    FinSeat out;
    if (!barOf(m, bar, node, out.own, true) || out.own.p.hat || out.own.p.tube) return out.error = "A chapa na alma do pilar é para perfil de chapa dobrada (Ue, U ou Ze).", out;
    const auto post = steelPost(m, node);
    if (!post) return out.error = "Não há pilar de aço I, H ou W de pé neste nó.", out;
    out.column = post->bar;
    if (lyingGirt(out.own)) return out.error = "Longarina usa o suporte na face do pilar.", out;
    if (std::abs(dot(out.own.out, out.column.axes.z)) < 0.98) return out.error = "A barra não chega de frente à alma do pilar.", out;
    return out;
}
// Onde a escora passa pelos contraventos da parede: o nó da outra ponta deste trecho, com as diagonais contínuas e o trecho seguinte.
struct Crossing {
    int node = 0, next = 0;          // next: a escora do outro lado
    std::vector<int> ties;           // um trecho de cada diagonal
};
Crossing crossingOf(const StructuralModel& m, int node, int bar) {
    Crossing out;
    const auto& e = m.elements().at(bar);
    if (e.steel.sheeted) return out;
    const int far = e.start == node ? e.end : e.start;
    Bar own;
    if (!barOf(m, bar, far, own, true)) return out;
    for (int id : m.elementsOf(far)) {
        if (id == bar) continue;
        const auto& o = m.elements().at(id);
        Bar b;
        if (!barOf(m, id, far, b, !o.steel.tie)) continue;
        if (o.section == e.section && dot(b.out, own.out) < -0.999) out.next = id;
        if (!o.steel.tie || (o.start == far ? o.releaseStart : o.releaseEnd) != 0) continue;
        // Cada diagonal aparece duas vezes, uma de cada lado do nó.
        Bar other;
        if (std::none_of(out.ties.begin(), out.ties.end(), [&](int known) { return barOf(m, known, far, other) && std::abs(dot(other.out, b.out)) > 0.999; })) out.ties.push_back(id);
    }
    if (out.next && !out.ties.empty()) out.node = far;
    return out;
}
void designFin(const StructuralModel& m, const Joint& j, const Ends& ends, JointDesign& out, Sheet& sheet) {
    const auto seat = finSeat(m, j.node, j.bar);
    if (!seat.error.empty()) return out.errors.push_back(seat.error), void();
    const Bar &own = seat.own, &column = seat.column;
    const auto& c = column.p;
    out.bars = {own.id, column.id}, out.place = own.name + " em " + column.name + " (alma do pilar)";
    const auto f = fastenerOf(j);
    const auto plate = plateSteels()[static_cast<std::size_t>(j.steel)];
    const int n = j.rows, k = j.columns;
    const double dh = hole(f.d), dn = netHole(f.d), t = j.plate, tw = own.p.tw, fw = electrode(j.electrode);
    const double high = (n - 1) * j.pitch + 2 * j.edge, wide = j.offset + 2 * j.edge + (k - 1) * j.pitch, arm = j.offset + j.edge + (k - 1) * j.pitch / 2;
    if (n > 1 || k > 1) sheet.size("Chapa livre entre os furos", j.pitch - dh, 2 * f.d, true);
    sheet.size("Do furo à borda, chapa livre", j.edge - dh / 2, f.d, true);
    sheet.size("Distância do parafuso à borda", j.edge, minimumEdge(f.d), true);
    sheet.size("Altura do grupo de parafusos na alma da terça", (n - 1) * j.pitch + 2 * f.d, own.p.flat, false);
    sheet.size("Largura da terça, entre as mesas do pilar", own.p.bf + 0.010, c.d - 2 * c.tf, false);
    if (n < 2) out.failures.push_back("Use pelo menos 2 fileiras na altura: com uma só, nada impede a terça de tombar.");
    welds(sheet, "da chapa na alma do pilar", j.weld, std::min(t, c.tw), t);
    std::vector<Spot> bolts;
    for (int r = 0; r < n; ++r)
        for (int q = 0; q < k; ++q) bolts.push_back({q * j.pitch, r * j.pitch});
    const double clear = std::min(j.edge - dh / 2, j.pitch - dh), hold = thinBearing(tw, own.fu, f.d, clear), carry = thinBearing(t, plate.fu, f.d, clear);
    const auto shape = sections::propertiesOf(metal::cold::foldedOf(own.p));
    const double offAxis = own.p.zed ? 0 : shape.centre - tw / 2;
    const double ct = k > 1 ? std::clamp(1 - 1.2 * offAxis / ((k - 1) * j.pitch), 0.4, 0.9) : std::min(1.0, 2.5 * f.d / std::max(j.pitch, 2 * j.edge));
    // Alma do pilar puxada de frente pela chapa: linhas de ruptura da parede presa nas duas mesas (como a chapa ao longo de um tubo, AISC 360, K1).
    const double beta = 1 - t / c.flat, yielding = column.fy * c.tw * c.tw / beta * (2 * high / c.flat + 4 * std::sqrt(beta)) / kGammaYield;
    double most = 0, lift = 0, along = 0;
    for (const auto& e : ends.at(own.id, j.node)) {
        const auto& where = e.name;
        const Point3 force = pushOf(m, own, e, j.node);
        const double axial = dot(force, own.out), down = -dot(force, own.axes.y) * (own.axes.y.z >= 0 ? 1 : -1), lateral = dot(force, own.axes.z), moment = std::abs(down) * arm;
        most = std::max(most, std::abs(down)), lift = std::max(lift, -down), along = std::max(along, std::abs(axial));
        const double each = groupForce(bolts, std::abs(axial), std::abs(down), moment), out1 = std::abs(lateral) / (n * k);
        sheet.check("Parafusos, corte", each, f.shear, where);
        if (out1 > 1) sheet.check("Parafusos, corte com tração", std::pow(each / f.shear, 2) + std::pow(out1 / f.pull, 2), 1, where, Check::Unit::Plain);
        sheet.check("Alma da terça, pressão e rasgamento nos furos", each, hold, where);
        sheet.check("Chapa, pressão e rasgamento nos furos", each, carry, where);
        if (axial > 1) sheet.check("Terça, seção líquida na ligação", axial, thinRupture(own.p.area - n * dn * tw, ct, own.fu), where);
        sheet.check("Chapa, flexão junto ao pilar", moment / (t * high * high / 4 * plate.fy / kGammaYield) + std::abs(lateral) * arm / (high * t * t / 4 * plate.fy / kGammaYield) + std::abs(axial) / tensionYield(high * t, plate.fy), 1, where, Check::Unit::Plain);
        sheet.check("Chapa, corte", std::abs(down), std::min(shearYield(high * t, plate.fy), shearRupture((high - n * dn) * t, plate.fu)), where);
        const double normal = std::abs(axial) / (2 * high) + 3 * moment / (high * high) + std::abs(lateral) * arm / ((t + 0.7 * j.weld) * high);
        sheet.check("Solda da chapa no pilar (por mm)", std::hypot(normal, std::hypot(down, lateral) / (2 * high)) / 1000, fillet(j.weld, fw) / 1000, where);
        sheet.check("Alma do pilar, flexão pela chapa", std::abs(axial) + 4 * moment / high, yielding, where);
    }
    // No cruzamento, um parafuso por diagonal, do mesmo tamanho, prende a escora nos contraventos. Um só leva tudo: a diagonal comprimida não conta.
    const auto cross = crossingOf(m, j.node, own.id);
    double held = 0;
    if (cross.node) {
        const auto &mine = ends.at(own.id, cross.node), &theirs = ends.at(cross.next, cross.node);
        for (std::size_t i = 0; i < mine.size(); ++i) {
            // A favor da segurança: as forças dos dois trechos, com a de segurar os pilares, somadas no mesmo sentido.
            const double force = std::abs(mine[i].n) + (i < theirs.size() ? std::abs(theirs[i].n) : 0);
            held = std::max(held, force);
            sheet.check("Cruzamento, corte do parafuso", force, f.shear, mine[i].name);
            sheet.check("Cruzamento, alma da terça no furo", force, thinBearing(tw, own.fu, f.d, 2 * f.d), mine[i].name);
            for (int id : cross.ties)
                if (Bar tie; barOf(m, id, cross.node, tie)) sheet.check("Cruzamento, cantoneira no furo", force, bearing(tie.p.tf, tie.fu, f.d, tie.p.d / 2 - dh / 2), mine[i].name);
        }
        for (int id : cross.ties) {
            Bar tie;
            if (!barOf(m, id, cross.node, tie)) continue;
            sheet.size("Cruzamento, do furo à borda da cantoneira", tie.p.d / 2, minimumEdge(f.d), true);
            for (const auto& e : ends.at(id, cross.node)) sheet.check("Cruzamento, cantoneira com o furo", 2 * std::abs(e.n), tensionRupture(tie.p.area - dn * tie.p.tf, tie.fu), e.name);
        }
    }
    sheet.fact("Maior força da terça no pilar", kn(most));
    if (lift > 1) sheet.fact("Maior arrancamento", kn(lift));
    sheet.fact("Maior força ao longo da terça", kn(along)), sheet.fact("Da alma do pilar ao centro dos parafusos", mm(arm));
    const bool stay = !m.elements().at(own.id).steel.sheeted && !purlinSeat(m, j.node, j.bar).error.empty();
    out.notes.push_back((stay ? "A escora entra entre as mesas do pilar e acaba a " : "A terça entra entre as mesas do pilar e acaba a ") + mm(j.offset) + (stay ? " da alma dele. Os contraventos da parede passam encostados nas costas dela, cada um preso com um parafuso igual a estes, perto do cruzamento." : " da alma dele, na mesma altura das que passam sobre a tesoura."));
    const int more = cross.node && own.id < cross.next ? static_cast<int>(cross.ties.size()) : 0;  // contados uma vez, num dos dois trechos
    if (cross.node) sheet.fact("Maior força no cruzamento dos contraventos", kn(held));
    out.bolts = n * k + more;
    out.parts.push_back({Part::Kind::Bolt, "Parafuso " + f.text, f.grade.name, double(n * k + more), (n * k + more) * boltMass(f.d, tw + t), 1});
    out.parts.push_back({Part::Kind::Plate, plateName(wide, high, t) + " (na alma do pilar)", plate.name, 1, plateMass(wide, high, t), 2});
    out.parts.push_back({Part::Kind::Weld, "Solda de filete " + mm(j.weld), j.electrode ? "E70XX" : "E60XX", 2 * high, 7850 * 2 * high * j.weld * j.weld / 2, 3});
    if (out.quick) return;

    using Ink = View::Ink;
    const double h = own.p.d, far = wide + 0.14, x0 = c.tw / 2;
    View front{"VISTA PELA ALMA DA TERÇA", {}, {}, {}, {}}, top{"VISTA DE CIMA", {}, {}, {}, {}};
    for (double x : {-x0, x0}) front.lines.push_back(stroke(Ink::Profile, {x, -h / 2 - 0.08}, {x, h / 2 + 0.06}));
    for (double x : {-c.bf / 2, c.bf / 2}) front.lines.push_back(stroke(Ink::Hidden, {x, -h / 2 - 0.08}, {x, h / 2 + 0.06}));
    front.lines.push_back(rectangle(Ink::Plate, x0, x0 + wide, -high / 2, high / 2));
    front.lines.push_back({Ink::Profile, {{x0 + far, -h / 2}, {x0 + j.offset, -h / 2}, {x0 + j.offset, h / 2}, {x0 + far, h / 2}}, false});
    for (const auto& b : bolts) front.dots.push_back({{x0 + j.offset + j.edge + b.x, b.y - (n - 1) * j.pitch / 2}, f.d, false});
    front.sizes.push_back({{x0, -h / 2 - 0.03}, {x0 + j.offset + j.edge, -h / 2 - 0.03}, millimetres(j.offset + j.edge), -1});
    front.sizes.push_back({{x0 + far + 0.02, -(n - 1) * j.pitch / 2}, {x0 + far + 0.02, (n - 1) * j.pitch / 2}, pitches(n, j.pitch), -1});
    front.sizes.push_back({{-c.bf / 2 - 0.02, -high / 2}, {-c.bf / 2 - 0.02, high / 2}, millimetres(high), 1});
    front.labels.push_back({{x0 + j.offset + j.edge, (n - 1) * j.pitch / 2}, {x0 + far + 0.05, h / 2 + 0.06}, "1: " + std::to_string(n * k) + " paraf. " + f.text});
    front.labels.push_back({{x0 + wide - 0.01, -high / 2 + 0.01}, {x0 + far + 0.05, -h / 2 - 0.05}, "2: ch. " + millimetres(t)});
    front.labels.push_back({{x0, high / 2 - 0.01}, {-c.bf / 2 - 0.06, h / 2 + 0.05}, "3: filete " + millimetres(j.weld) + ", 2 lados"});
    const double back = (own.p.zed ? -tw / 2 : -shape.centre) + stayAside(m, own.id);
    profileCut(top, c, 0, 0, false);
    top.lines.push_back(rectangle(Ink::Plate, x0, x0 + wide, back - t, back));
    top.lines.push_back({Ink::Profile, {{x0 + far, back}, {x0 + j.offset, back}, {x0 + j.offset, back + own.p.bf}, {x0 + far, back + own.p.bf}}, false});
    top.lines.push_back(stroke(Ink::Profile, {x0 + j.offset, back + tw}, {x0 + far, back + tw}));
    top.labels.push_back({{x0 + far - 0.02, back + own.p.bf / 2}, {x0 + far + 0.04, c.d / 2 + 0.03}, own.name + ": " + own.section});
    top.labels.push_back({{-c.bf / 2 + 0.01, c.d / 2}, {-c.bf / 2 - 0.05, c.d / 2 + 0.04}, column.name + ": " + column.section});
    out.views.push_back(front), out.views.push_back(top);
    const double rise = purlinLift(m, own.id) - h / 2;
    const Frame at{m.point3d(j.node), own.out, own.axes.y, own.axes.z};
    at.box(out.blocks, x0, x0 + wide, rise - high / 2, rise + high / 2, back - t, back);
    for (const auto& b : bolts) at.bolt(out.blocks, x0 + j.offset + j.edge + b.x, rise + b.y - (n - 1) * j.pitch / 2, 0, f.d, 2, back - t - 0.65 * f.d, back + tw + 0.65 * f.d);
    if (!stay) return;
    if (more)
        for (int id : cross.ties)
            if (Bar tie; barOf(m, id, cross.node, tie)) {
                // A 7 cm do cruzamento, para as duas cantoneiras não disputarem o mesmo furo.
                const Point3 to = tie.out.z < 0 ? times(tie.out, -1) : tie.out;
                const Frame near{plus(m.point3d(cross.node), times(to, 0.07 / std::max(std::abs(to.z), 0.3) * std::min(1.0, std::abs(to.z) + 0.3))), own.out, own.axes.y, own.axes.z};
                near.bolt(out.blocks, 0, 0, 0, f.d, 2, back - 0.012, back + tw + 0.65 * f.d);
            }
    // As mesmas contas, com o nome certo da peça.
    const auto rename = [](std::string& text) {
        for (const auto& [from, to] : {std::pair{"terça", "escora"}, std::pair{"Terça", "Escora"}, std::pair{"TERÇA", "ESCORA"}})
            for (std::size_t at = text.find(from); at != std::string::npos; at = text.find(from, at + 1)) text.replace(at, std::string(from).size(), to);
    };
    for (auto& check : out.checks) rename(check.name);
    for (auto& fact : out.facts) rename(fact.name);
    for (auto& view : out.views) rename(view.title);
    for (auto& failure : out.failures) rename(failure);
}
}

const char* kindName(JointKind kind) {
    static constexpr const char* names[] = {"Viga pela alma, com cantoneiras", "Viga pela alma, com chapa soldada no apoio", "Chapa de topo, com momento", "Base de pilar", "Emenda com chapas", "Nó com chapa gusset", "Suporte de terça", "Nó de treliça soldado, em banzo U", "Apoio de tesoura, com chumbadores", "Suporte de longarina em pilar de concreto", "Tesoura em pilar de aço, com chapa de topo", "Apoio de tesoura sobre pilar de aço", "Terça ou escora na alma do pilar de aço"};
    return names[static_cast<int>(kind)];
}

namespace {
End endOf(const solver::Piece& p, double s, double k, const std::string& name) { return {name, k * p.axial(s), k * p.shear(s), 0, 0, 0, k * p.moment(s)}; }
End endOf(const solver::Piece3d& p, double s, double k, const std::string& name) {
    using solver::Effort;
    return {name, k * p.at(Effort::Axial, s), k * p.at(Effort::ShearY, s), k * p.at(Effort::ShearZ, s), k * p.at(Effort::Torsion, s), k * p.at(Effort::MomentY, s), k * p.at(Effort::MomentZ, s)};
}
}

template <class R>
Ends::Ends(const StructuralModel& m, const std::vector<concrete::LoadCase<R>>& cases) {
    const auto bracing = metal::bracingOf(m);
    for (const auto& c : cases) {
        struct Tips {
            const typename decltype(R::pieces)::value_type *first = nullptr, *last = nullptr;
        };
        std::map<int, Tips> tips;
        for (const auto& p : c.results->pieces) {
            auto& t = tips[p.element];
            if (!t.first || p.s0 < t.first->s0) t.first = &p;
            if (!t.last || p.s1 > t.last->s1) t.last = &p;
        }
        for (const auto& [id, t] : tips) {
            if (!m.elements().count(id) || !metal::isSteel(m, id)) continue;
            const auto& e = m.elements().at(id);
            // No quadro de um X que só puxa, a compressão da diagonal que fica frouxa.
            const double added = metal::addedPush(bracing, id, [&](int tie) {
                const auto found = tips.find(tie);
                return found == tips.end() ? 0.0 : endOf(*found->second.first, found->second.first->s0, c.factor, c.name).n;
            });
            auto &a = ends_[{id, e.start}], &b = ends_[{id, e.end}];
            a.push_back(endOf(*t.first, t.first->s0, c.factor, c.name)), b.push_back(endOf(*t.last, t.last->s1, c.factor, c.name));
            a.back().n -= added, b.back().n -= added;
        }
    }
}
template Ends::Ends(const StructuralModel&, const std::vector<concrete::LoadCase<solver::Results>>&);
template Ends::Ends(const StructuralModel&, const std::vector<concrete::LoadCase<solver::Results3d>>&);

const std::vector<End>& Ends::at(int bar, int node) const {
    static const std::vector<End> none;
    const auto found = ends_.find({bar, node});
    return found == ends_.end() ? none : found->second;
}

Ends Ends::pick(int node, const std::vector<std::size_t>& which) const {
    Ends out;
    for (const auto& [where, all] : ends_) {
        if (where.second != node) continue;
        auto& own = out.ends_[where];
        for (std::size_t i : which)
            if (i < all.size()) own.push_back(all[i]);
    }
    return out;
}

double concreteLimit(double fck, double plate, double block) { return fck / kConcrete * std::clamp(block / plate, 1.0, 2.0); }

Bearing bearingOf(double n, double m, double length, double width, double arm, double limit) {
    Bearing out;
    const double q = limit * width;
    out.excentricity = n > 0 ? m / n : 1e9;
    out.critical = n > 0 ? length / 2 - n / (2 * q) : 0;
    if (n > 0 && out.excentricity <= out.critical + 1e-9) {
        out.length = length - 2 * out.excentricity, out.pressure = n / (width * out.length);
        out.fits = out.pressure <= limit * (1 + 1e-9);
        if (!out.fits) out.pressure = n / (width * out.length);
        return out;
    }
    if (n > 0 && n > q * length) return out.fits = false, out;
    // Tração que passa dos chumbadores para dentro: não há compressão no concreto.
    if (n <= 0 && m <= -n * arm + 1e-9) return out;
    const double reach = arm + length / 2, inside = reach * reach - 2 * (m + n * arm) / q;
    if (arm <= 0 || inside < 0) return out.fits = false, out;
    out.length = reach - std::sqrt(inside), out.pressure = limit;
    out.tension = std::max(q * out.length - n, 0.0);
    return out;
}

JointDesign designJoint(const StructuralModel& m, const Joint& j, const Ends& ends, bool quick) {
    const Silent silent(quick);
    JointDesign out;
    out.quick = quick;
    out.id = j.id, out.kind = j.kind, out.name = model::jointName(j);
    if (auto error = model::jointError(j); !error.empty()) return out.errors.push_back(std::move(error)), out;
    if (!m.nodes().count(j.node)) return out.errors.push_back("O nó da ligação não existe mais."), out;
    Sheet sheet(out);
    switch (j.kind) {
    case JointKind::Cleats:
    case JointKind::Tab: designWeb(m, j, ends, out, sheet); break;
    case JointKind::EndPlate: designEndPlate(m, j, ends, out, sheet); break;
    case JointKind::Base: designBase(m, j, ends, out, sheet); break;
    case JointKind::Splice: designSplice(m, j, ends, out, sheet); break;
    case JointKind::Gusset: designGusset(m, j, ends, out, sheet); break;
    case JointKind::Purlin:
    case JointKind::Girt: designPurlin(m, j, ends, out, sheet); break;
    case JointKind::Truss: designTruss(m, j, ends, out, sheet); break;
    case JointKind::Seat: designSeat(m, j, ends, out, sheet); break;
    case JointKind::Portal: designPortal(m, j, ends, out, sheet); break;
    case JointKind::Cap: designCap(m, j, ends, out, sheet); break;
    case JointKind::Fin: designFin(m, j, ends, out, sheet); break;
    }
    if (out.errors.empty() && out.checks.empty()) out.notes.push_back("Sem esforços nesta ligação.");
    sheet.close();
    return out;
}

std::vector<JointDesign> designJoints(const StructuralModel& m, const Ends& ends) {
    std::vector<JointDesign> out;
    for (const auto& [id, joint] : m.joints()) out.push_back(designJoint(m, joint, ends));
    return out;
}

// ------------------------------------------------------------------ sugestão
namespace {
double costOf(const JointDesign& d) { return d.mass + 1.2 * d.bolts; }  // parafuso e furo pesam como 1,2 kg de chapa
double nextLeg(double least) {
    for (double leg : {0.003, 0.004, 0.005, 0.006, 0.008, 0.010, 0.0125, 0.016})
        if (leg >= least - 1e-9) return leg;
    return 0.020;
}
double upTo(double v, double step) { return std::ceil(v / step - 1e-6) * step; }
const std::array<double, 8> kLegs{0.003, 0.004, 0.005, 0.006, 0.008, 0.010, 0.0125, 0.016};

struct Best {
    std::optional<Joint> joint, near;  // near: a que chega mais perto, se nenhuma atender
    double cost = 1e30, worst = 1e30;
    bool take(const Joint& j, const JointDesign& d) {
        if (!d.ok()) {
            const auto over = std::count_if(d.checks.begin(), d.checks.end(), [](const Check& c) { return !c.ok(); });
            // Só entre as que cabem: sem medida fora do mínimo ou do máximo.
            if (!joint && d.errors.empty() && d.failures.size() == static_cast<std::size_t>(over) && d.ratio < worst * 0.995) worst = d.ratio, near = j;
            return false;
        }
        if (const double c = costOf(d); c < cost - 1e-9) cost = c, joint = j;
        return true;
    }
};
// Chapas a partir da menor até a que atende.
template <class Apply, class Try>
bool firstPlate(double least, double most, Apply apply, Try attempt) {
    for (double t : plateSizes()) {
        if (t < least - 1e-9 || t > most + 1e-9) continue;
        apply(t);
        if (attempt()) return true;
    }
    return false;
}
std::vector<int> sizesFor(const Joint& j, bool keep, std::vector<int> usual) { return keep ? std::vector<int>{j.size} : usual; }
}

namespace {
// Só o que chega ao nó: a sugestão pergunta milhares de vezes quem está nele.
StructuralModel around(const StructuralModel& m, int node, int cross = 0) {
    StructuralModel out;
    for (const auto& [id, item] : m.materials()) out.insertMaterial(item);
    for (const auto& [id, item] : m.sections()) out.insertSection(item);
    if (m.nodes().count(node)) out.insertNode(m.nodes().at(node));
    for (int id : m.elementsOf(node)) {
        auto e = m.elements().at(id);
        out.insertNode(m.nodes().at(e.start == node ? e.end : e.start));
        e.group = 0, e.moreGroups.clear();
        out.insertElement(e);
    }
    if (cross)
        for (int id : m.elementsOf(cross)) {
            if (out.elements().count(id)) continue;
            auto e = m.elements().at(id);
            for (int tip : {e.start, e.end})
                if (!out.nodes().count(tip)) out.insertNode(m.nodes().at(tip));
            e.group = 0, e.moreGroups.clear();
            out.insertElement(e);
        }
    if (m.supports().count(node)) out.insertSupport(node, m.supports().at(node));
    if (m.hinges().count(node)) out.insertHinge(node);
    for (const auto& [id, j] : m.joints())  // o apoio da tesoura olha onde o nó soldado pôs as barras
        if (j.node == node && (j.kind == JointKind::Truss || j.kind == JointKind::Portal)) out.insertJoint(j);
    return out;
}
}

bool suggestJoint(const StructuralModel& whole, Joint& joint, const Ends& ends, bool keepBolt) {
    const auto m = around(whole, joint.node, joint.kind == JointKind::Fin && whole.elements().count(joint.bar) ? crossingOf(whole, joint.node, joint.bar).node : 0);
    Bar bar;
    if (!model::maybeBar(joint.kind) && !model::wholeNode(joint.kind) && !barOf(m, joint.bar, joint.node, bar, joint.kind == JointKind::Purlin || joint.kind == JointKind::Girt || joint.kind == JointKind::Fin)) return false;
    Best best;
    // As tentativas que não servem quase sempre falham na mesma combinação: as que já reprovaram alguma são vistas primeiro, sozinhas.
    // Quem falha nelas falha em todas; quem passa é conferido com todas. O resultado é o mesmo, sem calcular tudo de quem já caiu.
    std::vector<std::size_t> hard;
    std::optional<Ends> few;
    const auto trial = [&](const Joint& j) {
        if (few)
            if (auto d = designJoint(m, j, *few, true); !d.ok() && (best.joint || d.ratio >= best.worst * 0.995 || d.failures.size() > static_cast<std::size_t>(std::count_if(d.checks.begin(), d.checks.end(), [](const Check& c) { return !c.ok(); })))) return d;
        auto d = designJoint(m, j, ends, true);
        const std::size_t before = hard.size();
        for (const auto& check : d.checks) {
            if (check.ok() || hard.size() >= 12) continue;
            for (int id : m.elementsOf(joint.node)) {
                const auto& list = ends.at(id, joint.node);
                const auto found = std::find_if(list.begin(), list.end(), [&](const End& e) { return e.name == check.where; });
                if (found == list.end()) continue;
                if (const auto at = static_cast<std::size_t>(found - list.begin()); !std::count(hard.begin(), hard.end(), at)) hard.push_back(at);
                break;
            }
        }
        if (hard.size() > before) few = ends.pick(joint.node, hard);
        return d;
    };
    const auto fit = [&](Joint& j, double d) { j.pitch = upTo(3 * d, 0.005), j.edge = upTo(std::max(minimumEdge(d), 1.5 * d), 0.005); };
    if (joint.kind == JointKind::Cleats || joint.kind == JointKind::Tab) {
        const bool cleats = joint.kind == JointKind::Cleats;
        const auto support = supportOf(m, bar, joint.node);
        for (int size : sizesFor(joint, keepBolt, bar.p.d < 0.2 ? std::vector<int>{0, 1, 2} : std::vector<int>{1, 2, 3}))
            for (int columns : {1, 2})
                for (int rows = 2; rows <= 12; ++rows) {
                    Joint j = joint;
                    j.size = size, j.columns = columns, j.rows = rows;
                    const double d = boltSizes()[static_cast<std::size_t>(size)].diameter;
                    fit(j, d);
                    if ((rows - 1) * j.pitch + 2 * j.edge > bar.p.d) break;
                    const auto attempt = [&] {
                        if (!cleats) j.weld = nextLeg(std::max(minimumLeg(std::min(j.plate, support.thickness)), 0.625 * j.plate));
                        return best.take(j, trial(j));
                    };
                    bool found = false;
                    if (cleats) {
                        for (double leg : {0.0635, 0.0762, 0.0889, 0.1016, 0.127, 0.1524})
                            if (!found) j.leg = leg, found = firstPlate(0.0048, 0.016, [&](double t) { j.plate = t; }, attempt);
                    } else found = firstPlate(0.0063, d / 2 + 0.0016, [&](double t) { j.plate = t; }, attempt);
                    if (found) break;  // mais fileiras só pesam mais
                }
    } else if (joint.kind == JointKind::EndPlate) {
        const auto support = supportOf(m, bar, joint.node);
        const double wall = support.bar.p.tw;
        for (int size : sizesFor(joint, keepBolt, {1, 2, 3, 4, 5, 6})) {
            Joint j = joint;
            j.size = size;
            const double d = boltSizes()[static_cast<std::size_t>(size)].diameter;
            fit(j, d);
            j.offset = upTo(d + 0.012, 0.005);
            const double needed = std::max({bar.p.tw + 2 * (d + 0.012), 2.7 * d, wall + 2 * std::max(support.bar.k - support.bar.p.tf, 0.0) + 1.5 * d});
            const double usual = upTo(std::max(needed, std::min(bar.p.bf * 0.6, 0.14)), 0.005), tight = upTo(needed, 0.005);
            j.width = 0, j.webWeld = nextLeg(0.003);
            // Do mais simples ao mais reforçado.
            struct Extra {
                double stiffener, doubler;
            };
            std::vector<Extra> extras{{0, 0}};
            const double plateOf = *std::find_if(plateSizes().begin(), plateSizes().end(), [&](double t) { return t >= std::max(bar.p.tf / 2, 0.0063) - 1e-9; });
            if (support.face != Support::Face::None) {
                extras.push_back({plateOf, 0});
                for (double t : plateSizes())
                    if (t > plateOf && t <= 0.025) extras.push_back({t, 0});
                for (double t : {0.0063, 0.008, 0.0095, 0.0125, 0.016}) extras.push_back({plateOf, t}), extras.push_back({std::max(plateOf, 0.0125), t});
            }
            const auto attempt = [&] {
                // As pernas saem do esforço; as mesas grossas demais para filete vão com penetração total.
                j.groove = false;
                const double thin = std::min(bar.p.tf, j.plate);
                auto d1 = designJoint(m, j, ends, true);
                for (double leg : kLegs) {
                    if (leg < minimumLeg(thin) - 1e-9) continue;
                    j.weld = leg, d1 = designJoint(m, j, ends, true);
                    if (std::none_of(d1.checks.begin(), d1.checks.end(), [](const Check& c) { return c.name.starts_with("Solda das mesas") && !c.ok(); })) break;
                }
                if (j.weld > 0.0125 + 1e-9 || std::any_of(d1.checks.begin(), d1.checks.end(), [](const Check& c) { return c.name.starts_with("Solda das mesas") && !c.ok(); })) j.groove = true, j.weld = 0.008;
                for (double leg : kLegs) {
                    if (leg < minimumLeg(std::min(bar.p.tw, j.plate)) - 1e-9) continue;
                    j.webWeld = leg, d1 = designJoint(m, j, ends, true);
                    if (std::none_of(d1.checks.begin(), d1.checks.end(), [](const Check& c) { return c.name.starts_with("Solda da alma") && !c.ok(); })) break;
                }
                for (const auto& extra : extras) {
                    j.stiffener = extra.stiffener, j.doubler = extra.doubler;
                    const auto done = designJoint(m, j, ends, true);
                    if (best.take(j, done)) return true;
                    // Se quem falha é a chapa ou o parafuso, reforçar o pilar não adianta.
                    if (std::any_of(done.checks.begin(), done.checks.end(), [](const Check& c) { return !c.ok() && (c.name.starts_with("Chapa de topo") || c.name.starts_with("Parafusos")); })) return false;
                }
                return false;
            };
            // Mais perto da alma, as chapas aguentam mais: só se a distância usual não der.
            for (double gauge : {usual, tight}) {
                j.gauge = gauge;
                if (firstPlate(0.0095, 0.050, [&](double t) { j.plate = t; }, attempt) || tight > usual - 1e-6) break;
            }
        }
    } else if (joint.kind == JointKind::Base) {
        // Se a borda do bloco não segura nem a melhor barra de cisalhamento, nenhum chumbador resolve: direto para os estribos.
        bool edge = joint.blockSteel || joint.anchorShear;
        for (double lug : joint.lug > 0 ? std::vector<double>{joint.lug} : std::vector<double>{0, 0.05, 0.075, 0.10, 0.15, 0.20}) {
            if (edge) break;
            Joint j = joint;
            j.anchors = joint.outside ? 4 : 2, j.anchorSize = 9, j.width = j.height = 0, j.plate = 0.0125, j.embedment = 1.0, j.lug = lug;
            const auto d = designJoint(m, j, ends, true);
            edge = d.errors.size() || std::none_of(d.checks.begin(), d.checks.end(), [&](const Check& c) { return !c.ok() && (lug > 0 ? c.name.ends_with("ruptura da borda pela barra") : c.name.starts_with("Atrito")); });
        }
        // Placa grossa demais pede chumbadores ou placa maiores: tenta as combinações, da menor à maior.
        for (int anchors : {2, 4, 6, 8}) {
            if ((joint.outside && anchors == 2) || !edge) continue;
            for (int size : {2, 3, 4, 5, 6, 7, 8, 9}) {
                Joint j = joint;
                j.anchors = anchors, j.anchorSize = size;
                const double d = anchorSizes()[static_cast<std::size_t>(size)].diameter;
                j.edge = upTo(std::max(1.75 * d, 0.035), 0.005), j.offset = upTo(std::max(d + 0.015, 1.75 * d), 0.005);
                const int each = anchors == 2 ? 2 : anchors / 2;
                j.gauge = upTo(std::max({4 * d, bar.p.tw + 2 * (d + 0.012), each == 2 ? bar.p.bf * 0.6 : 0.0}), 0.005);
                j.width = 0, j.height = 0;
                bool found = false;
                for (double extra : {0.0, 0.05, 0.10, 0.15, 0.20, 0.30, 0.40, 0.60}) {
                    if (found) break;
                    const double length = (j.outside ? bar.p.d + 2 * (j.offset + j.edge) : bar.p.d + 0.040) + extra, width = std::max(bar.p.bf + 0.040, (each - 1) * j.gauge + 2 * j.edge) + extra;
                    j.height = upTo(length, 0.01), j.width = upTo(width, 0.01);
                    // A solda não depende de quanto o chumbador entra no concreto.
                    for (double leg : kLegs) {
                        if (leg < minimumLeg(std::min(bar.p.tf, 0.019)) - 1e-9) continue;
                        j.weld = leg, j.webWeld = nextLeg(minimumLeg(std::min(bar.p.tw, 0.019)));
                        const auto weak = [](const JointDesign& d) { return std::any_of(d.checks.begin(), d.checks.end(), [](const Check& c) { return c.name.starts_with("Solda") && !c.ok(); }); };
                        if (few && weak(designJoint(m, j, *few, true))) continue;
                        if (!weak(designJoint(m, j, ends, true))) break;
                    }
                    double tried = 0;
                    for (double depth : {0.30, 0.40, 0.50, 0.60, 0.80, 1.00}) {
                        if (found) break;
                        j.embedment = std::max(depth, upTo((j.anchorSteel ? 17 : 12) * d, 0.05));
                        if (j.embedment == tried) continue;  // o mínimo do chumbador passa desta profundidade
                        tried = j.embedment;
                        found = firstPlate(0.0125, 0.075, [&](double t) { j.plate = t; }, [&] {
                            const auto d1 = trial(j);
                            if (best.take(j, d1)) return true;
                            // O atrito não basta: barra de cisalhamento.
                            if (!(joint.lug > 0) && !joint.anchorShear)
                                for (double lug : {0.05, 0.075, 0.10, 0.15, 0.20}) {
                                    Joint k = j;
                                    k.lug = lug;
                                    if (best.take(k, trial(k))) return true;
                                }
                            return false;
                        });
                    }
                }
                if (found) break;  // chumbador maior só pesa mais
            }
        }
    } else if (joint.kind == JointKind::Splice) {
        for (int size : sizesFor(joint, keepBolt, {1, 2, 3, 4})) {
            const double d = boltSizes()[static_cast<std::size_t>(size)].diameter;
            bool found = false;
            for (int rows = 1; rows <= 12 && !found; ++rows)
                for (int web = 2; web <= 12 && !found; ++web) {
                    Joint j = joint;
                    j.size = size, j.rows = rows, j.webRows = web;
                    fit(j, d);
                    if ((web - 1) * j.pitch + 2 * j.edge > bar.p.d - 2 * bar.k) break;
                    j.gauge = upTo(std::max(bar.p.tw + 2 * std::max(bar.k - bar.p.tf, 0.0) + 1.6 * d, std::min(0.55 * bar.p.bf, 0.14)), 0.005), j.width = 0;
                    for (double thin : {0.0048, 0.0063, 0.008, 0.0095, 0.0125}) {
                        if (found) break;
                        j.webPlate = thin;
                        found = firstPlate(0.0063, 0.0375, [&](double t) { j.plate = t; }, [&] { return best.take(j, trial(j)); });
                    }
                }
        }
    } else if (joint.kind == JointKind::Truss) {
        const auto node = trussNode(m, joint.node);
        if (!node.error.empty()) return false;
        Joint j = joint;
        j.weld = std::max(std::floor(node.chord.p.tf * 2000 + 1e-6) / 2000, 0.0015);  // a perna cheia da chapa: a solda é pouca de qualquer jeito
        bool found = false;
        for (double side : {0.0, 0.015, 0.020, 0.025, 0.030, 0.040, 0.050, 0.060})
            for (double gap : {0.010, 0.020, 0.030, 0.040, 0.060, 0.080, 0.100}) {
                if (found) break;
                j.width = side, j.offset = gap;
                found = best.take(j, trial(j));
            }
    } else if (joint.kind == JointKind::Seat) {
        const auto node = trussNode(m, joint.node);
        if (!node.error.empty()) return false;
        // Primeiro como o usuário deixou; depois, o que caber no pilar.
        struct Layout {
            bool outside;
            int anchors;
        };
        for (const bool steel : {joint.blockSteel, true})
            for (const Layout& way : {Layout{true, 2}, Layout{true, 4}, Layout{false, 2}})
                for (int size : {0, 1, 2, 3, 4, 5}) {
                    if (best.joint && steel && !joint.blockSteel) break;  // só se o concreto não segura sozinho
                    Joint j = joint;
                    j.blockSteel = steel, j.outside = way.outside, j.anchors = way.anchors, j.anchorSize = size, j.width = j.height = 0;
                    const double d = anchorSizes()[static_cast<std::size_t>(size)].diameter;
                    j.edge = upTo(std::max(1.5 * d, 0.025), 0.005), j.offset = upTo(d + 0.012, 0.005);
                    j.weld = std::max(std::floor(node.chord.p.tw * 2000 + 1e-6) / 2000, 0.003);
                    bool found = false;
                    for (double gauge : {0.100, 0.120, 0.140, 0.160, 0.200, 0.240, 0.280, 0.320, 0.360, 0.420}) {
                        if (found || (way.outside && way.anchors == 2 && gauge > 0.1001)) break;
                        j.gauge = std::max(gauge, upTo(4 * d, 0.005));
                        for (double depth : {0.20, 0.30, 0.40, 0.50, 0.60}) {
                            if (found) break;
                            j.embedment = std::max(depth, upTo((j.anchorSteel ? 17 : 12) * d, 0.05));
                            for (double longer : {0.0, 0.200, 0.300, 0.400}) {
                                if (found) break;
                                j.height = longer;
                                // Com a chapa mais grossa se vê se o resto serve; só então vale procurar a mais fina.
                                j.plate = plateSizes().back(), j.anchorShear = joint.anchorShear;
                                auto thick = trial(j);
                                if (!thick.ok() && !joint.anchorShear) j.anchorShear = true, thick = trial(j);
                                if (!best.take(j, thick)) continue;
                                found = firstPlate(0.0063, 0.0375, [&](double t) { j.plate = t; }, [&] { return best.take(j, trial(j)); });
                            }
                        }
                    }
                }
    } else if (joint.kind == JointKind::Girt) {
        const auto seat = girtSeat(m, joint);
        if (!seat.error.empty()) return false;
        // Os chumbadores primeiro, com um suporte folgado; depois, o suporte mais leve com eles.
        // Primeiro com uma coluna de parafusos, que faz a chapa mais estreita.
        for (int wide : {1, 2}) {
            if (best.joint) break;
            std::vector<Joint> bases;
            const double deepest = std::floor((seat.deep - 0.040) * 100 + 1e-6) / 100;
            for (const bool steel : {joint.blockSteel, true}) {  // a armadura do pilar, só se o concreto não segura sozinho
                if (!bases.empty()) break;
                for (int anchors : {2, 4})
                    for (double depth : {0.150, 0.200, 0.250, 0.300, 0.400})
                        for (int size : {0, 1, 2, 3})
                            for (double gauge : {0.080, 0.100, 0.120, 0.160, 0.200, 0.250, 0.300}) {
                                if (bases.size() > 1 || (!bases.empty() && anchors == 2)) break;
                                Joint j = joint;
                                const double d = anchorSizes()[static_cast<std::size_t>(size)].diameter;
                                j.blockSteel = steel, j.anchors = anchors, j.anchorSize = size, j.leg = std::max(0.080, upTo(4 * d, 0.005));
                                j.gauge = std::max(gauge, upTo(std::max(4 * d, 0.0125 + 2 * (d + 0.012)), 0.005));
                                j.embedment = std::min(std::max(depth, upTo((j.anchorSteel ? 17 : 12) * d, 0.010)), deepest);
                                if (depth > 0.151 && depth > deepest + 0.049) break;
                                j.offset = std::max(joint.offset, upTo(1.5 * d + 0.001, 0.005));
                                j.rows = 2, j.columns = wide, j.width = 0, j.plate = 0.0125, j.weld = 0.008;
                                const double bolt = boltSizes()[static_cast<std::size_t>(j.size)].diameter;
                                j.edge = upTo(std::max(minimumEdge(bolt), hole(bolt) / 2 + bolt), 0.005), j.pitch = upTo(hole(bolt) + 2 * bolt, 0.005);
                                const bool found = firstPlate(0.0063, 0.019, [&](double t) { j.webPlate = t; }, [&] {
                                    const auto d2 = designJoint(m, j, ends, true);
                                    if (!d2.errors.empty()) return false;
                                    const auto of = [](const std::string& text) { return text.find("humbador") != std::string::npos || text.find("do pilar") != std::string::npos || text.find("Concreto") != std::string::npos; };
                                    if (std::none_of(d2.failures.begin(), d2.failures.end(), of)) return true;
                                    best.take(j, d2);
                                    return false;
                                });
                                if (found) bases.push_back(j);
                            }
            }
            for (const auto& base : bases)
                for (int size : sizesFor(joint, keepBolt, {0, 1, 2}))
                    for (int columns : {1, 2})
                        for (int rows = 2; rows <= 4; ++rows) {
                            Joint j = base;
                            j.size = size, j.rows = rows, j.columns = columns;
                            const double d = boltSizes()[static_cast<std::size_t>(size)].diameter;
                            j.edge = upTo(std::max(minimumEdge(d), hole(d) / 2 + d), 0.005);
                            const double least = upTo(hole(d) + 2 * d, 0.005), room = std::floor((bar.p.flat - 2 * d) / (rows - 1) / 0.005 + 1e-6) * 0.005;
                            if (room < least - 1e-9) break;
                            j.pitch = std::max(least, std::min(room, 0.100));
                            const bool found = firstPlate(0.0048, 0.0125, [&](double t) { j.plate = t; }, [&] {
                                for (double leg : kLegs) {
                                    if (leg < minimumLeg(j.plate) - 1e-9 || leg > maximumLeg(j.plate) + 1e-9) continue;
                                    j.weld = leg;
                                    if (best.take(j, trial(j))) return true;
                                }
                                return false;
                            });
                            if (found) break;
                        }
        }
    } else if (joint.kind == JointKind::Portal) {
        const auto node = portalNode(m, joint.node, joint.bar);
        if (!node.error.empty()) return false;
        const Bar& column = node.post.bar;
        double thin = 1;
        for (const auto& b : node.bars) thin = std::min(thin, b.p.tf);
        for (int size : sizesFor(joint, keepBolt, {0, 1, 2, 3, 4})) {
            Joint j = joint;
            j.size = size, j.width = 0;
            const double d = boltSizes()[static_cast<std::size_t>(size)].diameter;
            j.edge = upTo(std::max(minimumEdge(d), 1.25 * d), 0.005), j.offset = upTo(d + 0.012, 0.005);
            const double tight = upTo(std::max({column.p.tw + 2 * std::max(column.k - column.p.tf, 0.0) + 1.5 * d, 2.7 * d, 0.060}), 0.005);
            bool found = false;
            for (double gauge : {tight, std::max(tight, 0.080), std::max(tight, 0.100)}) {
                if (found) break;
                j.gauge = gauge;
                found = firstPlate(0.0063, 0.0315, [&](double t) { j.plate = t; }, [&] {
                    for (double leg : {std::max(std::ceil(std::min(thin, 0.003) * 2000 - 1e-6) / 2000, 0.0015), 0.003, 0.004, 0.005, 0.006}) {
                        j.weld = leg;
                        if (best.take(j, trial(j))) return true;
                    }
                    return false;
                });
            }
        }
    } else if (joint.kind == JointKind::Cap) {
        const auto node = trussNode(m, joint.node);
        const auto post = steelPost(m, joint.node);
        if (!node.error.empty() || !post) return false;
        for (int size : sizesFor(joint, keepBolt, {0, 1, 2, 3})) {
            Joint j = joint;
            j.size = size, j.width = j.height = 0;
            const double d = boltSizes()[static_cast<std::size_t>(size)].diameter;
            j.edge = upTo(std::max(minimumEdge(d), 1.25 * d), 0.005), j.offset = upTo(d + 0.012, 0.005);
            j.weld = std::max(std::floor(node.chord.p.tw * 2000 + 1e-6) / 2000, 0.003);
            for (double length : {0.0, 0.150, 0.200, 0.250}) {
                j.height = length;
                if (firstPlate(0.0063, 0.025, [&](double t) { j.plate = t, j.webWeld = nextLeg(minimumLeg(std::min(post->bar.p.tw, t))); }, [&] { return best.take(j, trial(j)); })) break;
            }
        }
    } else if (joint.kind == JointKind::Purlin || joint.kind == JointKind::Fin) {
        for (int size : sizesFor(joint, keepBolt, {0, 1, 2}))
            for (int columns : {1, 2})
                for (int rows = 2; rows <= 5; ++rows) {
                    Joint j = joint;
                    j.size = size, j.rows = rows, j.columns = columns, j.width = 0;
                    const double d = boltSizes()[static_cast<std::size_t>(size)].diameter;
                    j.edge = upTo(std::max(minimumEdge(d), hole(d) / 2 + d), 0.005);
                    // Espalhados na altura da alma, os parafusos seguram melhor a terça.
                    const double least = upTo(hole(d) + 2 * d, 0.005), room = std::floor((bar.p.flat - 2 * d) / (rows - 1) / 0.005 + 1e-6) * 0.005;
                    if (room < least - 1e-9) break;
                    bool found = false;
                    for (double pitch : {std::max(least, std::min(room, 0.100)), least}) {
                        if (found) break;
                        j.pitch = pitch;
                        found = firstPlate(0.0048, 0.0125, [&](double t) { j.plate = t; }, [&] {
                            for (double leg : kLegs) {
                                if (leg < minimumLeg(j.plate) - 1e-9 || leg > maximumLeg(j.plate) + 1e-9) continue;
                                j.weld = leg;
                                if (best.take(j, trial(j))) return true;
                            }
                            return false;
                        });
                    }
                    if (found) break;
                }
    } else {
        for (int size : sizesFor(joint, keepBolt, {0, 1, 2, 3})) {
            Joint j = joint;
            j.size = size, j.rows = 2;
            fit(j, boltSizes()[static_cast<std::size_t>(size)].diameter);
            for (double length : {0.0, 0.15, 0.20, 0.25, 0.30, 0.40, 0.50}) j.width = length, firstPlate(0.0063, 0.025, [&](double t) { j.plate = t; }, [&] {
                for (double leg : kLegs) {
                    if (leg < minimumLeg(j.plate) - 1e-9) continue;
                    j.weld = leg;
                    if (best.take(j, trial(j))) return true;
                }
                return false;
            });
        }
    }
    if (!best.joint && joint.kind == JointKind::Base && !joint.blockSteel) {
        // Só o concreto não segura o arrancamento: com a armadura do bloco.
        Joint tied = joint;
        tied.blockSteel = true;
        if (suggestJoint(whole, tied, ends, keepBolt)) return joint = tied, true;
        if (!best.near) best.near = tied;
    }
    // Barra de cisalhamento funda só para a borda do concreto aguentar: três estribos no topo custam bem menos do que ela.
    if (best.joint && joint.kind == JointKind::Base && !joint.blockSteel && !(joint.lug > 0) && best.joint->lug > 0.05 + 1e-9) {
        Joint tied = joint;
        tied.blockSteel = true;
        if (suggestJoint(whole, tied, ends, keepBolt) && costOf(designJoint(m, tied, ends, true)) < 0.8 * best.cost) return joint = tied, true;
    }
    const int id = joint.id;
    if (best.joint || best.near) joint = best.joint ? *best.joint : *best.near, joint.id = id;
    return best.joint.has_value();
}

namespace {
// Apoio de tesoura para este nó, com o topo do pilar que está embaixo; vazio se não é a ponta de um banzo de baixo.
std::optional<Joint> seatFor(const StructuralModel& m, int node) {
    const int column = columnUnder(m, node);
    if (!column && !m.supports().count(node)) return std::nullopt;
    const auto truss = trussNode(m, node);
    if (!truss.error.empty() || truss.chord.axes.z.z < 0.7) return std::nullopt;
    Joint j;
    j.kind = JointKind::Seat, j.node = node, j.outside = true, j.anchors = 2, j.anchorSize = 0, j.plate = 0.0095, j.offset = 0.025, j.edge = 0.025, j.gauge = 0.100, j.weld = 0.003, j.embedment = 0.20, j.blockX = std::max(0.20, std::ceil((truss.chord.p.d + 0.05) * 20 - 1e-6) / 20), j.blockY = 0.40;  // sem pilar no modelo, um em que a chapa cabe
    if (column) {
        const auto& section = m.sections().at(m.elements().at(column).section);
        const auto& d = section.dimensions;
        double wide = 0, tall = 0;
        if (section.shape == "rectangle" && d.size() > 1) wide = d[0], tall = d[1];
        else if ((section.shape == "square" || section.shape == "circle") && !d.empty()) wide = tall = d[0];
        if (wide > 0) {
            const bool straight = std::abs(dot(solver::localAxes(m, column).y, truss.chord.axes.x)) > 0.7;
            j.blockX = straight ? wide : tall, j.blockY = straight ? tall : wide;
        }
        if (const double fck = m.materials().at(m.elements().at(column).material).strengthCompression; fck >= 15e6 && fck <= 90e6) j.fck = fck;
    }
    return j;
}
}

namespace {
// O topo do pedestal e o concreto dele, para a base que assenta ali.
void onPedestal(const StructuralModel& m, int pedestal, const Bar& bar, Joint& j) {
    const auto& section = m.sections().at(m.elements().at(pedestal).section);
    const auto& d = section.dimensions;
    if (d.empty()) return;
    const double wide = d[0], tall = section.shape == "rectangle" && d.size() > 1 ? d[1] : wide;
    const bool straight = std::abs(dot(solver::localAxes(m, pedestal).y, bar.axes.y)) > 0.7;
    j.blockX = straight ? wide : tall, j.blockY = straight ? tall : wide;
    if (const double fck = m.materials().at(m.elements().at(pedestal).material).strengthCompression; fck >= 15e6 && fck <= 90e6) j.fck = fck;
}
}

std::vector<Joint> proposeJoints(const StructuralModel& m) {
    std::vector<Joint> out;
    std::set<std::pair<int, int>> taken;  // (nó, barra)
    std::set<int> gussets, pairs, trusses, seats;
    for (const auto& [id, j] : m.joints()) {
        taken.insert({j.node, j.bar});
        if (j.kind == JointKind::Gusset && !j.bar) gussets.insert(j.node);
        if (j.kind == JointKind::Gusset && j.bar)
            for (int bar : designJoint(m, j, Ends(m, std::vector<concrete::LoadCase<solver::Results>>{})).bars) taken.insert({j.node, bar});
        if (j.kind == JointKind::EndPlate || j.kind == JointKind::Splice) pairs.insert(j.node);
        if (j.kind == JointKind::Seat) seats.insert(j.node);
        if (j.kind == JointKind::Truss) {
            const auto truss = trussNode(m, j.node);
            trusses.insert(j.node);
            for (const auto* list : {&truss.braces, &truss.peers})
                for (const auto& b : *list) taken.insert({j.node, b.id});
            taken.insert({j.node, truss.chord.id}), taken.insert({j.node, truss.beyond});
        }
        if ((j.kind == JointKind::Purlin || j.kind == JointKind::Girt) && m.elements().count(j.bar))
            for (const auto& b : seatOf(m, j).ends) taken.insert({j.node, b.id});
        if (j.kind == JointKind::Portal) {
            for (const auto& b : portalNode(m, j.node, j.bar).bars) taken.insert({j.node, b.id});
        }
        if (j.kind == JointKind::Cap) seats.insert(j.node);
    }
    std::set<std::pair<int, int>> inside;  // nós no meio de uma barra contínua
    for (const auto& member : metal::steelMembers(m))
        for (std::size_t i = 0; i + 1 < member.size(); ++i) {
            const auto &a = m.elements().at(member[i]), &b = m.elements().at(member[i + 1]);
            const int node = a.start == b.start || a.start == b.end ? a.start : a.end;
            inside.insert({node, member[i]}), inside.insert({node, member[i + 1]});
        }
    for (const auto& [id, e] : m.elements()) {
        if (!metal::isSteel(m, id)) continue;
        if (e.steel.tie && hungBy(m, id)) continue;  // corrente: um parafuso ou uma ponta rosqueada na alma da longarina
        for (int node : {e.start, e.end}) {
            Bar bar;
            if (taken.count({node, id})) continue;
            // Tesoura de frente à mesa de um pilar de aço: uma chapa de topo para todas as barras.
            if (foldedBar(m, id) && steelPost(m, node))
                if (const auto portal = portalNode(m, node, id); portal.error.empty()) {
                    Joint j;
                    j.kind = JointKind::Portal, j.node = node, j.size = 1, j.plate = 0.0125, j.gauge = 0.080, j.offset = 0.030, j.edge = 0.025, j.weld = 0.002, j.minimum = false;
                    if (!portalNode(m, node).error.empty()) j.bar = portal.bars[portal.chord].id;  // há outra do outro lado
                    for (const auto& b : portal.bars) taken.insert({node, b.id});
                    trusses.insert(node), out.push_back(j);
                    if (taken.count({node, id})) continue;
                }
            // Barra de treliça que entra num banzo em U: uma ligação só para o nó.
            if (!trusses.count(node)) {
                trusses.insert(node);
                if (const auto truss = trussNode(m, node); truss.error.empty() && std::none_of(truss.braces.begin(), truss.braces.end(), [&](const Bar& b) { return taken.count({node, b.id}) || playOf(truss.chord, b) < -0.0011 || playOf(truss.chord, b) > kPlay + 1e-6; })) {
                    Joint j;
                    j.kind = JointKind::Truss, j.node = node, j.weld = 0.002, j.offset = 0.010, j.width = 0;
                    if (designJoint(m, j, Ends(m, std::vector<concrete::LoadCase<solver::Results>>{})).errors.empty()) {
                        for (const auto& b : truss.braces) taken.insert({node, b.id});
                        for (const auto& b : truss.peers) taken.insert({node, b.id});
                        taken.insert({node, truss.chord.id}), taken.insert({node, truss.beyond});
                        out.push_back(j);
                        if (taken.count({node, id})) continue;
                    }
                }
            }
            if (foldedBar(m, id)) {
                if (Joint j; barOf(m, id, node, bar, true) && lyingGirt(bar) && concreteColumn(m, node)) {
                    j.kind = JointKind::Girt, j.node = node, j.bar = id, j.grade = 1, j.size = 0, j.rows = 2, j.columns = 1, j.offset = kGirtGap, j.plate = 0.0063, j.pitch = 0.060, j.edge = 0.025, j.weld = 0.004, j.minimum = false;
                    j.webPlate = 0.0080, j.anchors = 2, j.anchorSize = 0, j.gauge = 0.100, j.leg = 0.080, j.embedment = 0.150;
                    if (const auto seat = girtSeat(m, j); seat.error.empty()) {
                        for (const auto& b : seat.ends) taken.insert({node, b.id});
                        if (const double fck = m.materials().at(m.elements().at(seat.column).material).strengthCompression; fck >= 15e6 && fck <= 90e6) j.fck = fck;
                        out.push_back(j);
                        continue;
                    }
                }
                if (steelPost(m, node) && finSeat(m, node, id).error.empty()) {
                    Joint j;
                    j.kind = JointKind::Fin, j.node = node, j.bar = id, j.grade = 1, j.size = 0, j.rows = 2, j.columns = 1, j.offset = 0.010, j.plate = 0.0063, j.pitch = 0.060, j.edge = 0.025, j.weld = 0.004, j.minimum = false;
                    out.push_back(j);
                    continue;
                }
                const auto seat = purlinSeat(m, node, id);
                if (!seat.error.empty()) {
                    if (gussets.count(node) || inside.count({node, id}) || !barOf(m, id, node, bar, true) || !openU(bar.p)) continue;
                    Joint j;
                    j.kind = JointKind::Gusset, j.node = node, j.plate = 0.0063;
                    if (designJoint(m, j, Ends(m, std::vector<concrete::LoadCase<solver::Results>>{})).errors.empty()) gussets.insert(node), out.push_back(j);
                    continue;
                }
                for (const auto& b : seat.ends) taken.insert({node, b.id});
                Joint j;
                j.kind = JointKind::Purlin, j.node = node, j.bar = id, j.grade = 1, j.size = 0, j.rows = 2, j.columns = 1, j.offset = 0.010, j.plate = 0.0063, j.pitch = 0.060, j.edge = 0.025, j.weld = 0.004, j.minimum = false;
                out.push_back(j);
                continue;
            }
            if (!barOf(m, id, node, bar)) continue;
            Joint j;
            j.node = node, j.bar = id;
            if (bar.p.family == Family::Angle) {
                if (gussets.count(node) || inside.count({node, id})) continue;
                j.kind = JointKind::Gusset, j.bar = 0, j.plate = 0.0063;
                const Ends none(m, std::vector<concrete::LoadCase<solver::Results>>{});
                if (const auto all = designJoint(m, j, none); all.errors.empty()) gussets.insert(node), out.push_back(j);
                else {
                    j.bar = id;
                    const auto own = designJoint(m, j, none);
                    if (!own.errors.empty()) continue;
                    for (int bar : own.bars)
                        if (Bar b; barOf(m, bar, node, b) && b.p.family == Family::Angle) taken.insert({node, bar});
                    out.push_back(j);
                }
                continue;
            }
            const auto support = m.supports().find(node);
            const bool released = m.hinges().count(node) || ((e.start == node ? e.releaseStart : e.releaseEnd) & model::kReleaseMoment);
            if (const int pedestal = support == m.supports().end() && std::abs(bar.axes.x.z) > 0.7 && bar.out.z > 0 ? columnUnder(m, node) : 0; pedestal || (support != m.supports().end() && std::abs(bar.axes.x.z) > 0.7)) {
                j.kind = JointKind::Base, j.outside = (pedestal || support->second.rz || support->second.rx) && !released, j.anchors = 4;
                if (pedestal) onPedestal(m, pedestal, bar, j);
                out.push_back(j);
                continue;
            }
            const auto s = supportOf(m, bar, node);
            if (s.face == Support::Face::None) {
                // Cumeeira.
                if (released || pairs.count(node) || inside.count({node, id}) || bar.p.family != Family::I) continue;
                for (int other : steelAt(m, node))
                    if (Bar b; other != id && barOf(m, other, node, b) && b.p.family == Family::I && dot(b.out, bar.out) < -0.7 && dot(b.out, bar.out) > -0.9999) {
                        j.kind = JointKind::EndPlate, pairs.insert(node), out.push_back(j);
                        break;
                    }
                continue;
            }
            if (std::abs(bar.axes.x.z) > 0.7) continue;  // o pilar que chega na viga
            if (bar.p.family != Family::I && bar.p.family != Family::Channel) continue;
            j.minimum = bar.p.d > 0.16 && std::abs(s.bar.axes.x.z) < 1e-3 + (s.column ? 2 : 0);  // terças ficam fora do mínimo da norma
            if (released) j.kind = JointKind::Tab;
            else if (s.column && s.face == Support::Face::Flange && s.bar.p.family == Family::I && bar.p.family == Family::I) j.kind = JointKind::EndPlate;
            else if (inside.count({node, id})) continue;  // passa por cima ou por dentro
            else j.kind = JointKind::Tab;
            out.push_back(j);
        }
    }
    // Pilares de profundidades diferentes na mesma parede: as longarinas ficam alinhadas por fora, com a folga maior nos mais rasos.
    std::map<std::array<long, 3>, double> faces;
    const auto wallOf = [&](const Joint& j, const PurlinSeat& seat) {
        const Point3 n = seat.beam.axes.y, at = m.point3d(j.node);
        return std::array{std::lround(n.x * 10), std::lround(n.y * 10), std::lround(dot(n, at) * 100)};
    };
    const auto outside = [&](const Joint& j, const PurlinSeat& seat) {
        const Point3 n = seat.ends.front().axes.y, at = m.point3d(j.node);
        return std::array{std::lround(n.x * 10), std::lround(n.y * 10), std::lround(dot(n, at) * 100)};
    };
    for (const auto& j : out)
        if (j.kind == JointKind::Girt) {
            const auto seat = girtSeat(m, j);
            auto& most = faces[wallOf(j, seat)];
            most = std::max(most, seat.deep / 2);
        } else if (const auto seat = j.kind == JointKind::Purlin ? purlinSeat(m, j.node, j.bar) : PurlinSeat{}; seat.girt) {
            auto& most = faces[outside(j, seat)];
            most = std::max(most, seat.top);
        }
    for (auto& j : out)
        if (j.kind == JointKind::Girt) {
            const auto seat = girtSeat(m, j);
            j.offset = kGirtGap + faces.at(wallOf(j, seat)) - seat.deep / 2;
        } else if (const auto seat = j.kind == JointKind::Purlin ? purlinSeat(m, j.node, j.bar) : PurlinSeat{}; seat.girt) j.offset = kPurlinGap + faces.at(outside(j, seat)) - seat.top;
    // Ponta do banzo de baixo sobre um pilar de concreto ou um apoio: a chapa com chumbadores.
    for (int node : trusses)
        if (!seats.count(node))
            if (const auto seat = seatFor(m, node)) out.push_back(*seat);
            else if (const auto post = steelPost(m, node); post && post->below && !post->above)
                if (const auto truss = trussNode(m, node); truss.error.empty() && truss.chord.axes.z.z > 0.7) {
                    Joint j;
                    j.kind = JointKind::Cap, j.node = node, j.size = 0, j.plate = 0.0095, j.offset = 0.025, j.edge = 0.020, j.weld = 0.003, j.webWeld = 0.003, j.minimum = false;
                    out.push_back(j);
                }
    return out;
}

int trussRole(const StructuralModel& m, const std::vector<int>& bars) {
    for (int id : bars)
        for (int node : {m.elements().at(id).start, m.elements().at(id).end}) {
            const auto truss = trussNode(m, node);
            if (!truss.error.empty()) continue;
            if (std::any_of(truss.braces.begin(), truss.braces.end(), [&](const Bar& b) { return b.id == id; })) return 2;
            if (id == truss.chord.id || id == truss.beyond || std::any_of(truss.peers.begin(), truss.peers.end(), [&](const Bar& b) { return b.id == id; })) return 1;
        }
    return 0;
}

std::vector<model::Section> trussSections(const StructuralModel& m, const std::vector<int>& bars) {
    std::vector<model::Section> out;
    if (bars.empty() || !m.elements().count(bars.front())) return out;
    const auto& now = m.sections().at(m.elements().at(bars.front()).section);
    double room = 0;
    bool chord = false;
    for (int id : bars)
        for (int node : {m.elements().at(id).start, m.elements().at(id).end}) {
            const auto truss = trussNode(m, node);
            if (!truss.error.empty()) continue;
            if (id == truss.chord.id || id == truss.beyond || std::any_of(truss.peers.begin(), truss.peers.end(), [&](const Bar& b) { return b.id == id; })) chord = true;
            if (std::any_of(truss.braces.begin(), truss.braces.end(), [&](const Bar& b) { return b.id == id; })) room = room > 0 ? std::min(room, truss.chord.p.d - 2 * truss.chord.p.tf) : truss.chord.p.d - 2 * truss.chord.p.tf;
        }
    if (chord) {
        // O banzo guarda a altura: as diagonais foram dobradas para entrar nele.
        for (const auto& s : metal::catalog())
            if (s.shape == now.shape && std::abs(s.dimensions[0] - now.dimensions[0]) < 5e-4) out.push_back(s);
        return out;
    }
    if (!(room > 0) || now.shape != "ud") return out;
    const double h = std::floor(room * 1000 - 0.5) / 1000;
    for (double b : {0.025, 0.030, 0.040, 0.050, 0.060, 0.075})
        for (double t : {0.0015, 0.0020, 0.00225, 0.00265, 0.0030, 0.00375, 0.00475}) {
            const std::vector<double> d{h, b, t};
            if (!sections::compute("ud", d) || (b - 2 * t) / t > 60) continue;
            char plate[16];
            std::snprintf(plate, sizeof plate, "%d,%02d", static_cast<int>(t * 1e5 + 0.5) / 100, static_cast<int>(t * 1e5 + 0.5) % 100);
            out.push_back({0, "U dobrado " + millimetres(h) + " x " + millimetres(b) + " x " + plate, 0, 0, "cm2", "cm4", "ud", d, "mm"});
        }
    return out;
}

double flangeFor(const StructuralModel& m, const std::vector<int>& bars) {
    double out = 0;
    for (int id : bars) {
        if (!m.elements().count(id) || !m.vertical(id)) continue;
        const auto& e = m.elements().at(id);
        for (int node : {e.start, e.end})
            if (steelPost(m, node))
                for (int other : steelAt(m, node))
                    if (foldedBar(m, other))
                        if (const auto portal = portalNode(m, node, other); portal.error.empty()) out = std::max(out, portal.bars[portal.chord].p.d);
    }
    return out;
}

namespace {
// A linha toda: os trechos da mesma terça andam juntos, mesmo os que não tocam em nenhum suporte.
std::set<int> wholeLine(const StructuralModel& m, int bar, std::set<int>& nodes) {
    std::set<int> line{bar};
    std::vector<int> open{bar};
    const int section = m.elements().at(bar).section;
    while (!open.empty()) {
        const int at = open.back();
        open.pop_back();
        const auto& e = m.elements().at(at);
        const Point3 axis = solver::localAxes(m, at).x;
        for (int node : {e.start, e.end})
            if (nodes.insert(node).second)
                for (int next : m.elementsOf(node))
                    if (m.elements().at(next).section == section && std::abs(dot(solver::localAxes(m, next).x, axis)) > 0.999 && line.insert(next).second) open.push_back(next);
    }
    return line;
}
}

double stayAside(const StructuralModel& m, int bar) {
    if (!foldedBar(m, bar) || m.elements().at(bar).steel.sheeted || !m.level(bar)) return 0;
    Bar own;
    if (!barOf(m, bar, m.elements().at(bar).start, own, true) || own.p.zed) return 0;
    std::set<int> nodes;
    const auto line = wholeLine(m, bar, nodes);
    double room = -1;
    for (const auto& [id, j] : m.joints())
        if (j.kind == JointKind::Fin && line.count(j.bar) && !purlinSeat(m, j.node, j.bar).error.empty())
            if (const auto post = steelPost(m, j.node)) {
                const double here = post->bar.p.d / 2 - post->bar.p.tf - 0.005;
                room = room < 0 ? here : std::min(room, here);
            }
    if (room < 0) return 0;
    const double centre = sections::propertiesOf(metal::cold::foldedOf(own.p)).centre;
    return std::max(0.0, std::min(centre + 0.022, room - (own.p.bf - centre)));
}

double purlinLift(const StructuralModel& m, int bar) {
    if (!m.elements().count(bar)) return 0;
    std::set<int> nodes;
    const auto line = wholeLine(m, bar, nodes);
    double out = 0;
    for (const auto& [id, j] : m.joints()) {
        if (j.kind == JointKind::Fin && line.count(j.bar)) {
            // Na alma do pilar: na altura das que passam sobre o banzo que chega ali.
            if (const auto over = purlinSeat(m, j.node, j.bar); over.error.empty()) out = std::max(out, over.top + kPurlinGap + over.ends.front().p.d);
            else if (Bar own; barOf(m, j.bar, j.node, own, true)) out = std::max(out, own.p.d / 2);  // escora: no eixo do nó
            continue;
        }
        if ((j.kind != JointKind::Purlin && j.kind != JointKind::Girt) || !nodes.count(j.node)) continue;
        const auto seat = seatOf(m, j);
        if (!seat.error.empty() || std::none_of(seat.ends.begin(), seat.ends.end(), [&](const Bar& b) { return line.count(b.id) > 0; })) continue;
        out = std::max(out, seat.top + (j.seat && !seat.column ? 0 : j.offset) + seat.ends.front().p.d);
    }
    return out;
}
double seatDrop(const StructuralModel& m, int node) {
    double rise = 0;
    for (const auto& [id, j] : m.joints())
        if (j.kind == JointKind::Base && j.node == node && columnUnder(m, node)) return j.plate + kGrout;  // pedestal
        else if (j.kind == JointKind::Cap && j.node == node) {
            if (const auto truss = trussNode(m, node); truss.error.empty()) return chordCentre(truss.chord.p) + 2 * j.plate;
        } else if (j.kind == JointKind::Portal && j.node == node) {
            // O pilar que acaba na tesoura sobe até o alto da chapa de topo.
            const auto portal = portalNode(m, node, j.bar);
            if (portal.error.empty() && !portal.post.above) rise = std::max(rise, onPlate(portal, portal.post.bar.p.d / 2 + j.plate).back().high + j.offset + j.edge);
        } else if (j.kind == JointKind::Seat && j.node == node)
            if (const auto truss = trussNode(m, node); truss.error.empty()) return chordCentre(truss.chord.p) + j.plate + kGrout;
    return -rise;
}
int hungBy(const StructuralModel& m, int bar) {
    const auto found = m.elements().find(bar);
    if (found == m.elements().end() || !found->second.steel.tie || !m.vertical(bar)) return 0;
    for (int node : {found->second.start, found->second.end})
        for (int id : m.elementsOf(node))
            if (id != bar && isGirt(m, id)) return id;
    return 0;
}
Point3 landing(const StructuralModel& m, int bar, int node) {
    const auto around = m.elementsOf(node);
    if (const int girt = hungBy(m, bar); girt && std::none_of(around.begin(), around.end(), [&](int id) { return isGirt(m, id); })) {
        // A ponta de cima vai à terça ou à tesoura, para dentro.
        if (const auto it = std::find_if(around.begin(), around.end(), [&](int id) { return isPurlin(m, id) || (foldedBar(m, id) && m.elements().at(id).steel.sheeted); }); it != around.end()) return {0, 0, purlinLift(m, *it) / 2};
        return {};
    } else if (girt) {  // a corrente acompanha a longarina, por fora dos pilares
        const double lift = purlinLift(m, girt);
        Bar own;
        return lift > 0 && barOf(m, girt, m.elements().at(girt).start, own, true) ? times(own.axes.y, lift - own.p.d / 2) : Point3{};
    }
    // De frente à mesa do pilar de aço: cortada rente à chapa de topo.
    if (foldedBar(m, bar))
        if (const auto portal = steelPost(m, node) ? portalNode(m, node, bar) : PortalNode{}; !portal.bars.empty() && portal.error.empty())
            for (const auto& q : onPlate(portal, portal.post.bar.p.d / 2 + plateAt(m, portal, node)))
                if (q.bar->id == bar) return plus(times(q.bar->out, (portal.post.bar.p.d / 2 + plateAt(m, portal, node)) / q.c), {0, 0, q.moved});
    if (m.elements().at(bar).steel.tie) {
        std::vector<Bar> all;
        Bar own;
        for (int id : steelAt(m, node))
            if (Bar b; anyBar(m, id, node, b)) all.push_back(b), own = id == bar ? b : own;
        const bool heavy = std::any_of(all.begin(), all.end(), [&](const Bar& b) { return b.p.family != Family::Angle && b.p.family != Family::Folded && std::min(std::abs(dot(own.out, b.axes.y)), std::abs(dot(own.out, b.axes.z))) <= 0.1 && std::abs(dot(own.out, b.out)) < 0.98; });
        if (const int post = own.id && !heavy ? levelOn(all, own) : -1; post >= 0) return plus(Point3{0, 0, kLevel}, times(own.out, levelStart(all[static_cast<std::size_t>(post)], own)));
        if (const int edge = own.id && !heavy ? edgeOf(all, own) : -1; edge >= 0) return webOf(all[static_cast<std::size_t>(edge)]);
        if (heavy) return {};  // na alma do pilar
    }
    // Dentro do banzo em U: afastada das vizinhas como na ligação e cortada antes da alma dele.
    if (foldedBar(m, bar)) {
        const auto truss = trussNode(m, node);
        std::vector<InChord> placed;
        for (const auto& b : truss.braces)  // vazia se o nó não é de treliça; placed aponta para dentro dela
            if (dot(b.out, truss.chord.axes.z) >= 0.17) placed.push_back(inChord(truss.chord, b));
        if (std::any_of(placed.begin(), placed.end(), [&](const InChord& q) { return q.bar->id == bar; })) {
            double gap = 0;
            for (const auto& [id, j] : m.joints())
                if (j.kind == JointKind::Truss && j.node == node) gap = j.offset;
            spread(placed, gap);
            const auto& q = *std::find_if(placed.begin(), placed.end(), [&](const InChord& one) { return one.bar->id == bar; });
            const double floor = chordCentre(truss.chord.p) - truss.chord.p.tw - 0.004;
            Point3 tip = plus(times(truss.chord.axes.x, q.at - q.natural), times(q.bar->out, std::max(q.toe() - floor, 0.0) / q.s));
            // Na quebra do banzo (cumeeira), a ponta que cai do outro lado respeita a alma do outro banzo.
            const double back = chordCentre(q.bar->p), front = q.bar->p.bf - back;
            for (const auto& peer : truss.peers) {
                if (!openU(peer.p)) continue;
                const double steep = dot(q.bar->out, peer.axes.z);
                double lack = 0;
                for (const double side : {-back, front}) {
                    const Point3 corner = plus(tip, times(q.bar->axes.z, side));
                    if (dot(corner, peer.out) > 0) lack = std::max(lack, -(chordCentre(peer.p) - peer.p.tw - 0.004) - dot(corner, peer.axes.z));
                }
                if (lack > 0 && steep > 0.17) tip = plus(tip, times(q.bar->out, lack / steep));
            }
            return tip;
        }
    }
    if (std::none_of(m.joints().begin(), m.joints().end(), [](const auto& j) { return j.second.kind == JointKind::Purlin; })) return {};
    int raised = 0, others = 0;
    for (int id : m.elementsOf(node)) {
        if (id == bar) continue;
        if (Bar b; barOf(m, id, node, b, true) && std::abs(b.axes.x.z) < 0.7 && !purlinSeat(m, node, id).error.empty()) raised = id;
        else ++others;
    }
    const double lift = raised ? purlinLift(m, raised) : 0;
    if (lift <= 0) return {};
    Bar on, own;
    barOf(m, raised, node, on, true);
    if (!anyBar(m, bar, node, own)) return {};
    // Uma barra só: ela segue reta até a terça. Várias: o ponto sobe a prumo.
    const double rise = lift - on.p.d / 2;
    if (others == 0 && own.out.z < -0.3) return times(own.out, rise / own.out.z);
    return {0, 0, rise};
}
bool isGirt(const StructuralModel& m, int bar) {
    if (Bar b; m.elements().count(bar) && foldedBar(m, bar) && barOf(m, bar, m.elements().at(bar).start, b, true)) return lyingGirt(b) && m.elements().at(bar).steel.sheeted;
    return false;
}
double plateCut(const StructuralModel& m, int node, int bar, Point3* normal) {
    Bar own;
    if (!foldedBar(m, bar) || !barOf(m, bar, node, own, true)) return 0;
    const double reach = portalReach(m, node, own);
    if (reach > 0 && normal) *normal = times(portalNode(m, node, bar).inward, -1);
    return reach;
}
double purlinCut(const StructuralModel& m, int node, int bar) {
    if (const auto post = steelPost(m, node); post && !isGirt(m, bar))
        if (const auto seat = finSeat(m, node, bar); seat.error.empty()) {
            for (const auto& [id, j] : m.joints())
                if (j.kind == JointKind::Fin && j.node == node && j.bar == bar) return post->bar.p.tw / 2 + j.offset;
            return post->bar.p.tw / 2 + 0.010;
        }
    return purlinEnds(m, node, bar) ? kPurlinGap / 2 : 0;
}
bool purlinEnds(const StructuralModel& m, int node, int bar) {
    if (Joint j; isGirt(m, bar) && concreteColumn(m, node)) {
        j.kind = JointKind::Girt, j.node = node, j.bar = bar;
        const auto seat = girtSeat(m, j);
        return seat.error.empty() && !seat.through;
    }
    const auto seat = purlinSeat(m, node, bar);
    return seat.error.empty() && !seat.through;
}
bool isPurlin(const StructuralModel& m, int bar) {
    if (!m.elements().count(bar) || !foldedBar(m, bar)) return false;
    const auto& e = m.elements().at(bar);
    return purlinSeat(m, e.start, bar).error.empty() || purlinSeat(m, e.end, bar).error.empty();
}
bool inTruss(const StructuralModel& m, int bar) {
    if (Bar b; !m.elements().count(bar) || !foldedBar(m, bar) || !barOf(m, bar, m.elements().at(bar).start, b, true) || !openU(b.p)) return false;
    const auto& e = m.elements().at(bar);
    const int tips[] = {e.start, e.end};
    return std::any_of(std::begin(tips), std::end(tips), [&](int node) {
        const auto found = trussNode(m, node);
        return found.error.empty() && (found.chord.id == bar || found.beyond == bar || std::any_of(found.braces.begin(), found.braces.end(), [&](const Bar& q) { return q.id == bar; }));
    });
}
}
