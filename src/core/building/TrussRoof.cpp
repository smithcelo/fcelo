#include "core/building/TrussRoof.h"

#include "core/materials/Presets.h"
#include "core/solver/Spatial.h"
#include "core/steel/Member.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <map>
#include <numbers>
#include <optional>

namespace viga::building {
namespace {
using model::Point3;
using model::StructuralModel;
using Shape = TrussRoofPlan::Shape;
using Web = TrussRoofPlan::Web;
using Under = TrussRoofPlan::Under;

constexpr double kKneeSpacing = 3.0;    // do banzo de baixo travado de lado
constexpr double kBracedBays = 20.0;    // entre vãos com contravento
constexpr double kHung = 4.0;           // longarina maior que isso leva uma corrente no meio

double lowerAt(const TrussRoofPlan& p, double x) { return p.shape == Shape::Parallel ? p.slope * std::min(x, p.span - x) : 0; }
// Vale também no beiral, fora do vão.
double upperAt(const TrussRoofPlan& p, double x) { return p.end + (p.shape == Shape::Flat ? 0 : p.slope * (p.shape == Shape::Single ? x : std::min(x, p.span - x))); }

// Nós do banzo de baixo com mão-francesa, contados a partir do meio.
std::vector<int> kneed(const TrussRoofPlan& p) {
    std::vector<int> out;
    if (!p.knees) return out;
    const int step = std::max(1, static_cast<int>(kKneeSpacing / p.panel() + 1e-6)), mid = p.panels / 2;
    for (int i = 1; i < p.panels; ++i)
        if ((i - mid) % step == 0) out.push_back(i);
    return out;
}
double reachAt(const TrussRoofPlan& p, int i) {
    const double x = p.span * i / p.panels;
    return std::clamp(std::round((upperAt(p, x) - lowerAt(p, x)) * 10) / 10, 0.5, p.bay / 3);
}
std::vector<int> bracedBays(const TrussRoofPlan& p) {
    std::vector<int> out{0};
    if (p.bays >= 3) {
        const int gaps = std::max(1, static_cast<int>(std::ceil((p.bays - 1) * p.bay / kBracedBays - 1e-9)));
        for (int k = 1; k <= gaps; ++k) out.push_back(static_cast<int>(std::lround(double(k) * (p.bays - 1) / gaps)));
    }
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}
// Cada X do telhado, do nó de uma terça ao de outra. Cobre um ou dois painéis: com dois, o cruzamento cai na terça do meio
// e a prende também. Terça que não toca em X nenhum só liga uma tesoura na outra, e quem as segura de lado é o banzo.
std::vector<std::array<int, 2>> crosses(const TrussRoofPlan& p) {
    std::vector<std::array<int, 2>> out;
    const int half = p.panels / 2;
    for (int i = 0; i < half;) {
        const int size = i + 2 <= half && 2 * p.panel() <= 1.2 * p.bay ? 2 : 1;
        out.push_back({i, i + size}), out.push_back({p.panels - i - size, p.panels - i});
        i += size;
    }
    std::sort(out.begin(), out.end());
    return out;
}
bool falls(const TrussRoofPlan& p, int i) { return (i < p.panels / 2) == (p.web == Web::Pratt); }  // o painel i tem a diagonal de cima à esquerda para baixo à direita
}

int usualGablePosts(double span) { return std::max(0, static_cast<int>(std::ceil(span / 6 - 1e-9)) - 1); }
std::array<int, 2> TrussRoofPlan::gateNodes() const {
    const int mid = panels / 2;
    int half = 1;
    while (half < mid && 2 * half * panel() - (under == Under::Steel ? 0.25 : columnB) < gateWidth - 1e-9) ++half;
    return {mid - half, mid + half};
}
double TrussRoofPlan::stayAt(int side) const { return (pedestalUp + level + upperAt(*this, side ? span : 0)) / 2; }
std::vector<double> TrussRoofPlan::girtRows() const {
    std::vector<double> out;
    if (!cladding || !stands()) return out;
    const double top = level - 0.15;  // logo abaixo da chapa do apoio da tesoura
    // A de baixo a meia distância do chão: assim todas levam faixas iguais de parede.
    const int n = std::max(1, static_cast<int>(std::ceil(top / girtGap + 0.5 - 1e-9)));
    for (int i = 1; i <= n; ++i) out.push_back(std::round(top * (i - 0.5) / (n - 0.5) * 100) / 100);
    // Longe da escora dos pilares: as duas têm nó próprio.
    if (stays && under == Under::Steel)
        for (double& z : out)
            for (int side : {0, 1})
                if (std::abs(z - stayAt(side)) < 0.05) z = std::round((stayAt(side) + (z < top - 0.01 ? 0.06 : -0.06)) * 100) / 100;
    return out;
}
std::vector<int> TrussRoofPlan::gableNodes(int end) const {
    std::vector<int> out;
    if (gated(end)) {
        // De cada lado do portão, faixas como as do oitão sem ele.
        const auto [a, b] = gateNodes();
        const double strip = span / (gablePosts + 1);
        const int more = std::max(0, static_cast<int>(std::ceil(a * panel() / strip - 1e-9)) - 1);
        for (int k = 1; k <= more; ++k) out.push_back(static_cast<int>(std::lround(double(a) * k / (more + 1))));
        for (std::size_t i = out.size(); i-- > 0;) out.push_back(panels - out[i]);
        out.insert(out.begin() + more, {a, b});
        out.erase(std::unique(out.begin(), out.end()), out.end());
        return out;
    }
    if (stands())
        for (int k = 1; k <= gablePosts; ++k) out.push_back(static_cast<int>(std::lround(double(panels) * k / (gablePosts + 1))));
    return out;
}
int usualPanels(double span) { return std::max(4, 2 * static_cast<int>(std::lround(span / 3))); }

std::vector<std::string> trussRoofProblems(const TrussRoofPlan& p) {
    std::vector<std::string> out;
    if (!(p.span >= 4 && p.span <= 40)) out.push_back("O vão da tesoura precisa ficar entre 4 e 40 m.");
    if (!(p.bay >= 2 && p.bay <= 12)) out.push_back("A distância entre tesouras precisa ficar entre 2 e 12 m.");
    if (p.bays < 1 || p.bays > 40) out.push_back("Use de 1 a 40 vãos entre tesouras.");
    if (p.panels < 4 || p.panels > 40 || p.panels % 2) out.push_back("O número de divisões precisa ser par, de 4 a 40, para ter um nó no meio do vão.");
    if (p.shape != Shape::Flat && !(p.slope >= 0.03 && p.slope <= 0.60)) out.push_back("A inclinação precisa ficar entre 3% e 60%. Para menos, escolha a tesoura plana.");
    if (!(p.end >= 0.30 && p.end <= 4)) out.push_back("A altura da tesoura no apoio precisa ficar entre 0,30 e 4 m: os dois banzos não podem se encontrar no apoio.");
    if (!(p.level >= 1 && p.level <= 25)) out.push_back("A altura do apoio precisa ficar entre 1 e 25 m do chão.");
    if (!(p.dead >= 0 && p.dead <= 3000 && p.live >= 0 && p.live <= 5000)) out.push_back("Confira as cargas: a permanente até 3 kN/m² e a sobrecarga até 5 kN/m².");
    if (p.under == Under::Concrete && !(p.columnB >= 0.14 && p.columnH >= 0.19 && p.columnB <= 1.5 && p.columnH <= 1.5)) out.push_back("Pilar de concreto: lado de pelo menos 14 cm (o outro, 19 cm) e até 1,5 m.");
    if (p.eave != 0 && !(p.eave >= 0.20 && p.eave <= 2)) out.push_back("O beiral além dos pilares precisa ficar entre 0,20 e 2 m, ou ser zero.");
    if (p.verge != 0 && !(p.verge >= 0.20 && p.verge <= std::min(1.5, 0.3 * p.bay) + 1e-9)) out.push_back("O beiral além das tesouras das pontas é o balanço das terças: até 1,5 m e até 30% da distância entre tesouras, ou zero.");
    if (p.stands() && !(p.gablePosts >= 0 && p.gablePosts <= p.panels / 2 - 1)) out.push_back("Pilares de oitão demais: cada um fica sob um nó da tesoura, com pelo menos um nó livre entre eles.");
    if (p.stands() && p.cladding) {
        if (!(p.girtGap >= 0.6 && p.girtGap <= 3)) out.push_back("A distância entre longarinas precisa ficar entre 0,60 e 3 m.");
        if (!(p.wall >= 0 && p.wall <= 1000)) out.push_back("Confira o peso do fechamento: até 1 kN/m².");
        if (p.level < 1.5) out.push_back("Parede baixa demais para longarinas: o apoio precisa estar a pelo menos 1,50 m do chão.");
    }
    if (p.stands() && p.gates != TrussRoofPlan::Gates::None) {
        if (!(p.gateWidth >= 0.8 && p.gateHeight >= 1.8)) out.push_back("O portão precisa ter pelo menos 0,80 m de largura e 1,80 m de altura.");
        else if (p.gateHeight > p.level - 0.30 + 1e-9) out.push_back("O portão precisa acabar pelo menos 30 cm abaixo do apoio da tesoura.");
        else if (p.panels > 0 && p.gateNodes()[0] < 1) out.push_back("O portão é largo demais para este oitão: os pilares dele ficam sob os nós da tesoura, sem encostar nos dos cantos.");
    }
    if (p.under == Under::Steel) {
        if (!(p.pedestalB >= 0.25 && p.pedestalH >= 0.25 && p.pedestalB <= 1.5 && p.pedestalH <= 1.5)) out.push_back("Pedestal de concreto: lados de 25 cm a 1,5 m.");
        if (!(p.pedestalUp >= 0.10 && p.pedestalUp <= 1)) out.push_back("O pedestal precisa subir de 10 cm a 1 m acima do chão.");
        if (!(p.buried >= 0 && p.pedestalUp + p.buried <= metal::kPedestal)) out.push_back("Sapata funda demais para pilar de aço sobre pedestal: o pedestal inteiro passaria de 3 m.");
        if (p.level < p.pedestalUp + 2) out.push_back("Pilar de aço baixo demais: o apoio da tesoura precisa estar a pelo menos 2 m do pedestal.");
    }
    if (!out.empty()) return out;
    if (p.eave > 0) {
        for (double side : {-1.0, 1.0}) {
            const double foot = side < 0 ? 0 : p.span, tip = side < 0 ? -p.eave : p.span + p.eave;
            const double degrees = std::atan2(upperAt(p, tip) - lowerAt(p, foot), p.eave) * 180 / std::numbers::pi;
            if (degrees < 15) return {"A escora do beiral ficaria deitada demais. Aumente a altura no apoio ou diminua o beiral."};
        }
    }
    // Diagonal deitada ou em pé demais não solda no banzo.
    const double w = p.panel();
    for (int i = 0; i < p.panels; ++i) {
        const double x0 = i * w, x1 = x0 + w;
        const double rise = falls(p, i) ? upperAt(p, x0) - lowerAt(p, x1) : upperAt(p, x1) - lowerAt(p, x0);
        const double degrees = std::atan2(rise, w) * 180 / std::numbers::pi;
        if (degrees < 15) return {"As diagonais ficariam deitadas demais (" + std::to_string(static_cast<int>(degrees)) + "°). Aumente a altura no apoio ou o número de divisões."};
        if (degrees > 70) return {"As diagonais ficariam em pé demais (" + std::to_string(static_cast<int>(degrees)) + "°). Diminua o número de divisões."};
    }
    return out;
}

namespace {
std::string centimetres(double v) {
    char t[16];
    std::snprintf(t, sizeof t, std::abs(v * 100 - std::round(v * 100)) < 1e-6 ? "%.0f" : "%.1f", v * 100);
    std::string s = t;
    std::replace(s.begin(), s.end(), '.', ',');
    return s;
}
model::Section blockOf(double b, double h) { return {0, "Retangular " + centimetres(b) + "x" + centimetres(h) + " cm", 0, 0, "cm2", "cm4", "rectangle", {b, h}, "cm"}; }
}

bool resizePedestals(StructuralModel& m, const TrussRoofBars& bars, const TrussRoofPlan& p) {
    if (bars.pedestals.empty() || p.pedestalB > 1.5 || p.pedestalH > 1.5) return false;
    const auto wanted = blockOf(p.pedestalB, p.pedestalH);
    int own = 0;
    for (const auto& [id, s] : m.sections())
        if (s.name == wanted.name && s.shape == wanted.shape) own = id;
    if (!own && m.putSection(wanted, &own)) return false;
    return !m.assign(bars.pedestals, std::nullopt, own);
}

std::string buildTrussRoof(StructuralModel& target, const TrussRoofPlan& p, TrussRoofBars* bars) {
    if (const auto wrong = trussRoofProblems(p); !wrong.empty()) return wrong.front();
    StructuralModel m = target;
    TrussRoofBars out;
    std::string error;
    const auto note = [&](const std::optional<std::string>& e) {
        if (e && error.empty()) error = *e;
    };
    const auto material = [&](const std::string& part) {
        for (const auto& [id, s] : m.materials())
            if (s.name.find(part) != std::string::npos) return id;
        int id = 0;
        for (const auto& s : model::presetMaterials())
            if (!id && s.name.find(part) != std::string::npos) note(m.putMaterial(s, &id));
        return id;
    };
    const auto put = [&](const model::Section& s) {
        for (const auto& [id, own] : m.sections())
            if (own.name == s.name && own.shape == s.shape && own.dimensions == s.dimensions) return id;
        int id = 0;
        note(m.putSection(s, &id));
        return id;
    };
    const auto section = [&](const std::string& name) {
        for (const auto& s : model::presetSections())
            if (s.name == name) return put(s);
        note("Perfil \"" + name + "\" não está no catálogo.");
        return 0;
    };
    const auto rows = p.girtRows();
    const int girts = rows.empty() ? 0 : section(p.girt);
    const int girder = p.under == Under::Steel ? material("A572") : 0;
    const int steel = material("A36");
    const int chords = section(p.chord), purlins = section(p.purlin), knees = section(p.knee), ties = section(p.tie);
    const int rods = rows.empty() ? ties : section("L 38,1 x 4,8");  // a escolha dos perfis trata as correntes à parte
    const int edging = rows.empty() ? purlins : section(p.edge);
    if (!error.empty()) return error;
    const auto& chordSize = m.sections().at(chords).dimensions;
    if (m.sections().at(chords).shape != "ud") return "O banzo precisa ser um U simples de chapa dobrada: as diagonais entram nele.";
    // Diagonais na altura de dentro do banzo; a chapa certa sai da sugestão de perfis.
    const double inside = std::floor((chordSize[0] - 2 * chordSize[2]) * 1000 - 0.5) / 1000, sheet = 0.00200;
    // Mesa de saída conforme o comprimento: barra comprida demais para a mesa flamba antes de a escolha dos perfis começar.
    double longest = 0;
    for (int i = 0; i <= p.panels; ++i) longest = std::max(longest, std::hypot(p.panel(), upperAt(p, i * p.panel()) - lowerAt(p, i * p.panel())));
    double flange = 0.040;
    for (double wide : {0.050, 0.060, 0.075})
        if (flange < longest / 55) flange = wide;
    const auto folded = [&](double wide) {
        char name[64];
        std::snprintf(name, sizeof name, "U dobrado %d x %d x 2,00", static_cast<int>(inside * 1000 + 0.5), static_cast<int>(wide * 1000 + 0.5));
        return put({0, name, 0, 0, "cm2", "cm4", "ud", {inside, wide, sheet}, "mm"});
    };
    // Os montantes das pontas recebem o vento da parede: perfil próprio, para não engrossar as outras barras.
    const int inner = folded(flange), outer = folded(flange > 0.055 ? 0.065 : flange + 0.010);

    const auto node = [&](double x, double y, double z) {
        int id = 0;
        note(m.addNode3d({p.x + x, p.y + y, z}, false, &id));
        return id;
    };
    const auto bar = [&](int a, int b, int mat, int s, unsigned ra, unsigned rb, double degrees = 0) {
        int id = 0;
        note(m.addElement(a, b, &id));
        if (!id) return 0;
        note(m.assign({id}, mat, s));
        // O programa pode guardar a barra no outro sentido.
        if (m.elements().at(id).start != a) std::swap(ra, rb);
        if (ra || rb) note(m.setReleases(id, ra, rb));
        if (degrees != 0) note(m.setRoll(id, degrees * std::numbers::pi / 180));
        return id;
    };
    constexpr unsigned kPin = model::kReleaseMoment;
    // Giro que põe a alma do U de costas para as outras barras: a abertura (eixo z local) aponta para open.
    const auto facing = [&](int id, const Point3& open) {
        if (!id) return;
        // Com giro de 90°, o z local fica no plano da tesoura, para cima ou para baixo conforme o sentido da barra.
        for (double degrees : {90.0, -90.0}) {
            note(m.setRoll(id, degrees * std::numbers::pi / 180));
            const auto z = solver::localAxes(m, id).z;
            if (z.x * open.x + z.y * open.y + z.z * open.z > 0) return;
        }
    };

    const double w = p.panel();
    const int mid = p.panels / 2;
    std::vector<std::vector<int>> up, down;
    std::vector<std::array<int, 2>> edges;  // pontas do beiral, por tesoura
    // Cotas em que há longarina num pilar do oitão que tem portão, além das comuns: a verga.
    const auto lintel = [&](int end) { return p.gated(end) && !rows.empty() ? p.gateHeight : 0.0; };
    std::map<std::array<long, 3>, int> stations;  // nós dos pilares, em mm
    std::map<std::array<long, 2>, int> feet;      // pés dos pilares de aço, em cima do pedestal
    const auto stationAt = [&](double x, double y, double z) { return stations[{std::lround(x * 1000), std::lround(y * 1000), std::lround(z * 1000)}]; };
    // Pilar de concreto do chão ao nó de cima, com um nó em cada altura de longarina.
    // No aço, o de concreto é só o pedestal, e through são os nós da tesoura por onde o pilar passa.
    const bool metallic = p.under == Under::Steel;
    const auto block = [&](double b, double h) { return put(blockOf(b, h)); };
    const auto pillar = [&](double x, double y, int head, int concrete, int size, const std::vector<double>& heights, unsigned top, double roll, std::vector<model::ElementId>& to, int through = 0) {
        // O apoio é o topo da sapata: o trecho enterrado faz parte do pilar e leva à sapata o momento da força horizontal.
        int below = node(x, y, -p.buried);
        if (!error.empty()) return;
        note(m.setSupport(below, model::kFixed3d));
        unsigned foot = 0;
        if (metallic) {
            const int seat = node(x, y, p.pedestalUp);
            out.pedestals.push_back(bar(below, seat, material("C25"), block(p.pedestalB, p.pedestalH), 0, 0, roll));
            feet[{std::lround(x * 1000), std::lround(y * 1000)}] = below = seat;
            foot = p.feet == TrussRoofPlan::Feet::Hinged ? kPin : 0u;
        }
        for (double z : heights) {
            const int here = node(x, y, z);
            stations[{std::lround(x * 1000), std::lround(y * 1000), std::lround(z * 1000)}] = here;
            to.push_back(bar(below, here, concrete, size, foot, 0, roll)), below = here, foot = 0;
        }
        if (through) to.push_back(bar(below, through, concrete, size, foot, 0, roll)), below = through, foot = 0;
        to.push_back(bar(below, head, concrete, size, foot, top, roll));
    };
    for (int k = 0; k <= p.bays; ++k) {
        const double y = k * p.bay;
        up.emplace_back(), down.emplace_back();
        for (int i = 0; i <= p.panels; ++i) {
            const double x = i * w;
            down.back().push_back(node(x, y, p.level + lowerAt(p, x))), up.back().push_back(node(x, y, p.level + upperAt(p, x)));
        }
        if (!error.empty()) return error;
        const auto &u = up.back(), &d = down.back();
        const bool columns = p.stands();
        for (int i = 0; i < p.panels; ++i) {
            out.top.push_back(bar(u[i], u[i + 1], steel, chords, metallic && i == 0 ? kPin : 0u, metallic && i + 1 == p.panels ? kPin : 0u)), facing(out.top.back(), {0, 0, -1});
            // No pilar, a tesoura só pousa: não leva momento para ele.
            out.bottom.push_back(bar(d[i], d[i + 1], steel, chords, columns && i == 0 ? kPin : 0u, columns && i + 1 == p.panels ? kPin : 0u)), facing(out.bottom.back(), {0, 0, 1});
        }
        // No pilar de aço, é ele que faz o montante da ponta.
        for (int i = metallic ? 1 : 0; i <= (metallic ? p.panels - 1 : p.panels); ++i) out.posts.push_back(bar(d[i], u[i], steel, i == 0 || i == p.panels ? outer : inner, kPin, kPin)), facing(out.posts.back(), {i <= mid ? 1.0 : -1.0, 0, 0});
        // Diagonais com a abertura para cima: no nó, as mesas delas ficam mais longe das do montante.
        for (int i = 0; i < p.panels; ++i) out.braces.push_back(falls(p, i) ? bar(u[i], d[i + 1], steel, inner, kPin, kPin) : bar(d[i], u[i + 1], steel, inner, kPin, kPin)), facing(out.braces.back(), {0, 0, 1});
        if (p.eave > 0) {
            // O banzo de cima segue até a ponta, e a escora desce dela ao pé da tesoura, por dentro dos dois banzos.
            const int left = node(-p.eave, y, p.level + upperAt(p, -p.eave)), right = node(p.span + p.eave, y, p.level + upperAt(p, p.span + p.eave));
            edges.push_back({left, right});
            if (!error.empty()) return error;
            // No pilar de aço, o beiral é uma peça à parte, presa por fora: engastada nele de lado, para a ponta não balançar ao longo do galpão.
            out.top.push_back(bar(left, u.front(), steel, chords, 0, 0)), facing(out.top.back(), {0, 0, -1});
            out.top.push_back(bar(u.back(), right, steel, chords, 0, 0)), facing(out.top.back(), {0, 0, -1});
            for (int side : {0, 1}) out.struts.push_back(bar(side ? d.back() : d.front(), edges.back()[static_cast<std::size_t>(side)], steel, inner, kPin, kPin)), facing(out.struts.back(), {0, 0, 1});
        }
        std::vector<std::pair<int, double>> standing;  // pilares: nó de cima e x
        if (columns)
            for (int i : k == 0 || k == p.bays ? p.gableNodes(k ? 1 : 0) : std::vector<int>{})
                standing.push_back({d[static_cast<std::size_t>(i)], i * w});
        for (int side : {0, 1}) {
            const int seat = side ? d.back() : d.front();
            if (!columns) {
                auto s = model::kPinned3d;
                if (side) s.ux = false;
                s.rx = true;  // sentada na chapa do apoio, não gira em torno do próprio eixo
                note(m.setSupport(seat, s));
                continue;
            }
            const int concrete = metallic ? girder : material("C25");
            const int size = metallic ? section(p.post) : block(p.columnB, p.columnH), slim = metallic ? section(p.gablePost) : size;
            auto places = rows;
            if (metallic && p.stays) places.push_back(p.stayAt(side)), std::sort(places.begin(), places.end());
            pillar(side ? p.span : 0, y, metallic ? (side ? u.back() : u.front()) : seat, concrete, size, places, 0, 0, out.columns, metallic ? seat : 0);
            // De oitão: a altura da seção na direção do vento que ele recebe, atravessada à tesoura.
            for (; side == 1 && !standing.empty(); standing.pop_back()) {
                auto heights = rows;
                const double x = standing.back().second, over = lintel(k ? 1 : 0), jambs[2] = {p.gateNodes()[0] * w, p.gateNodes()[1] * w};
                if (over > 0 && (std::abs(x - jambs[0]) < 1e-6 || std::abs(x - jambs[1]) < 1e-6)) {
                    if (std::none_of(heights.begin(), heights.end(), [&](double z) { return std::abs(z - over) < 0.005; })) heights.push_back(over);
                    std::sort(heights.begin(), heights.end());
                }
                pillar(x, y, standing.back().first, concrete, slim, heights, kPin, 90, out.gables);
            }
        }
        if (!error.empty()) return error;
    }

    // Terças, cortadas onde chega mão-francesa.
    const auto arms = kneed(p);
    std::map<std::pair<int, int>, int> tips;  // ponta da mão-francesa na terça, por tesoura
    const auto braced = bracedBays(p);
    const auto exes = crosses(p);
    std::map<std::pair<int, int>, int> middles;  // cruzamento do X no meio da terça, por vão
    // Onde desce a corrente das longarinas, no vão k dos lados: no meio ou, com a escora passando pelo cruzamento do X, 10 cm ao lado.
    const auto hangAt = [&](int k) { return 0.5 + (metallic && p.stays && std::find(braced.begin(), braced.end(), k) != braced.end() ? 0.10 / p.bay : 0); };
    // Linhas de terça: os nós de cima e, com beiral, as pontas dele (i = −1 e i = divisões + 1).
    const int first = p.eave > 0 ? -1 : 0, last = p.eave > 0 ? p.panels + 1 : p.panels;
    const auto placeOf = [&](int i) { return i < 0 ? -p.eave : i > p.panels ? p.span + p.eave : i * w; };
    const auto topOf = [&](int k, int i) { return i < 0 ? edges[static_cast<std::size_t>(k)][0] : i > p.panels ? edges[static_cast<std::size_t>(k)][1] : up[static_cast<std::size_t>(k)][static_cast<std::size_t>(i)]; };
    const auto lay = [&](int a, int b, double width, bool freeA, bool freeB, int size) {
        const int id = bar(a, b, steel, size, freeA ? kPin : 0u, freeB ? kPin : 0u);
        if (!error.empty()) return;
        out.purlins.push_back(id);
        if (size != purlins) out.edging.push_back(id);
        auto rules = m.elements().at(id).steel;
        rules.sheeted = true;
        m.setSteelRules(id, rules);
        for (const auto& [value, action] : {std::pair{p.dead, model::Action::Permanent}, std::pair{p.live, model::Action::Live}}) {
            if (!(value > 0)) continue;
            model::Load l;
            l.type = model::LoadType::Distributed, l.value = -value * width, l.action = action;
            note(m.addLoadOnElement(l, id, 0, m.length(id)));
        }
    };
    for (int k = 0; k < p.bays; ++k)
        for (int i = first; i <= last; ++i) {
            const double x = placeOf(i), z = p.level + upperAt(p, x);
            const double width = ((i > first ? x - placeOf(i - 1) : 0) + (i < last ? placeOf(i + 1) - x : 0)) / 2;
            const int size = i == 0 || i == p.panels ? edging : purlins;
            std::vector<int> line{topOf(k, i)};
            const bool crossing = std::find(braced.begin(), braced.end(), k) != braced.end() && std::any_of(exes.begin(), exes.end(), [i](const auto& e) { return e[1] - e[0] == 2 && e[0] + 1 == i; });
            const bool hanging = !rows.empty() && p.bay > kHung && (i == 0 || i == p.panels);  // a corrente das longarinas desce dali
            const auto middle = [&] {
                if (crossing || hanging) line.push_back(middles[{k, i}] = node(x, (k + (hanging ? hangAt(k) : 0.5)) * p.bay, z));
            };
            if (std::find(arms.begin(), arms.end(), i) != arms.end()) {
                const double reach = reachAt(p, i);
                line.push_back(tips[{k, i}] = node(x, k * p.bay + reach, z));
                middle();
                if (k + 1 == p.bays) line.push_back(tips[{p.bays, i}] = node(x, (k + 1) * p.bay - reach, z));
            } else middle();
            line.push_back(topOf(k + 1, i));
            // Com beiral no oitão, a terça passa inteira pela tesoura da ponta.
            const bool before = p.verge > 0 && k == 0, after = p.verge > 0 && k + 1 == p.bays;
            if (before) lay(node(x, -p.verge, z), line.front(), width, false, false, size);
            for (std::size_t n = 0; n + 1 < line.size(); ++n) lay(line[n], line[n + 1], width, n == 0 && !before, n + 2 == line.size() && !after, size);
            if (after) lay(line.back(), node(x, p.bays * p.bay + p.verge, z), width, false, false, size);
            if (!error.empty()) return error;
        }
    // Longarinas, de pilar a pilar por fora, com a altura do perfil contra o vento e a telha na mesa de fora.
    const auto piece = [&](int a, int b, const Point3& outward, double height, unsigned ra, unsigned rb) {
        const int id = bar(a, b, steel, girts, ra, rb);
        if (!error.empty()) return;
        for (double degrees : {90.0, -90.0}) {
            note(m.setRoll(id, degrees * std::numbers::pi / 180));
            const auto y = solver::localAxes(m, id).y;
            if (y.x * outward.x + y.y * outward.y > 0) break;
        }
        auto rules = m.elements().at(id).steel;
        rules.sheeted = true;
        m.setSteelRules(id, rules);
        out.girts.push_back(id);
        if (!(p.wall > 0)) return;
        model::Load l;
        l.type = model::LoadType::Distributed, l.value = -p.wall * height, l.action = model::Action::Permanent;
        note(m.addLoadOnElement(l, id, 0, m.length(id)));
    };
    // Correntes: no meio de cada longarina comprida, de uma a outra e daí à terça da linha dos pilares ou a um nó da tesoura.
    std::map<std::array<long, 2>, std::vector<std::pair<double, int>>> lines;  // por posição em planta: cotas e nós
    const auto girt = [&](double x0, double y0, double x1, double y1, double z, double at, const Point3& outward, double height) {
        const int a = stationAt(x0, y0, z), b = stationAt(x1, y1, z);
        if (std::hypot(x1 - x0, y1 - y0) <= kHung || at <= 0 || at >= 1) return piece(a, b, outward, height, kPin, kPin);
        const double x = x0 + (x1 - x0) * at, y = y0 + (y1 - y0) * at;
        const int middle = node(x, y, z);
        lines[{std::lround(x * 1000), std::lround(y * 1000)}].push_back({z, middle});
        piece(a, middle, outward, height, kPin, 0), piece(middle, b, outward, height, 0, kPin);
    };
    for (std::size_t r = 0; r < rows.size(); ++r) {
        // O peso da telha fica nas longarinas: cada uma com a faixa até o meio das vizinhas; a de cima, com a parede até o telhado.
        const double z = rows[r], from = r ? (rows[r - 1] + z) / 2 : 0;
        const auto to = [&](double x) { return r + 1 < rows.size() ? (z + rows[r + 1]) / 2 : p.level + (x < 0 ? (upperAt(p, p.span / 4) + upperAt(p, 3 * p.span / 4)) / 2 : upperAt(p, x)); };
        for (int k = 0; k < p.bays; ++k)
            for (int side : {0, 1}) girt(side ? p.span : 0, k * p.bay, side ? p.span : 0, (k + 1) * p.bay, z, hangAt(k), {side ? 1.0 : -1.0, 0, 0}, to(side ? p.span : 0) - from);
        for (int end : {0, 1}) {
            const double y = end * p.bays * p.bay, over = lintel(end);
            std::vector<int> at{0};
            for (int i : p.gableNodes(end)) at.push_back(i);
            at.push_back(p.panels);
            // A corrente do oitão sobe a um nó da tesoura: o mais perto do meio.
            const auto split = [&](int a, int b) { return double((a + b) / 2 - a) / (b - a); };
            for (std::size_t i = 0; i + 1 < at.size(); ++i) {
                if (over > 0 && at[i] == p.gateNodes()[0] && z < over + 0.30) continue;  // no portão, ou tão perto da verga que ela serve
                girt(at[i] * w, y, at[i + 1] * w, y, z, split(at[i], at[i + 1]), {0, end ? 1.0 : -1.0, 0}, to(-1) - from);
            }
            if (over > 0 && r + 1 == rows.size()) girt(p.gateNodes()[0] * w, y, p.gateNodes()[1] * w, y, over, 0.5, {0, end ? 1.0 : -1.0, 0}, std::max(0.5, (z - over) / 2));
            if (!error.empty()) return error;
        }
    }
    for (auto& [at, list] : lines) {
        std::sort(list.begin(), list.end());
        const double x = at[0] / 1000.0, y = at[1] / 1000.0;
        const bool wall = at[0] == 0 || at[0] == std::lround(p.span * 1000);  // de lado, sobe à terça; no oitão, ao banzo de baixo
        list.push_back({0, wall ? middles.at({static_cast<int>(y / p.bay), at[0] ? p.panels : 0}) : down[y > 1e-6 ? static_cast<std::size_t>(p.bays) : 0][static_cast<std::size_t>(std::lround(x / w))]});
        for (std::size_t i = 0; i + 1 < list.size(); ++i) {
            const int id = bar(list[i].second, list[i + 1].second, steel, rods, kPin, kPin);
            if (!error.empty()) return error;
            auto rules = m.elements().at(id).steel;
            rules.tie = true;
            m.setSteelRules(id, rules);
            out.hangers.push_back(id);
        }
    }
    for (const auto& [where, at] : tips) out.knees.push_back(bar(down[where.first][where.second], at, steel, knees, kPin, kPin));
    // Contraventos em X, só à tração, presos um no outro no cruzamento: no telhado e, em pé, na linha dos apoios.
    const auto tie = [&](int a, int b, int middle = 0) {
        std::vector<int> parts;
        if (middle) parts = {bar(a, middle, steel, ties, kPin, 0), bar(middle, b, steel, ties, 0, kPin)};
        else parts = {bar(a, b, steel, ties, kPin, kPin)};
        double length = 0;
        for (int id : parts) length += id ? m.length(id) : 0;
        for (int id : parts) {
            if (!id) continue;
            out.ties.push_back(id);
            auto rules = m.elements().at(id).steel;
            rules.tie = true, rules.lx = rules.ly = std::ceil(length / 2 * 100) / 100;
            m.setSteelRules(id, rules);
        }
    };
    std::map<std::pair<int, int>, int> crossings;  // meio do X da parede, por vão e lado, com a escora passando
    if (metallic && p.stays) {
        const int stays = section(p.stay);
        for (int side : {0, 1})
            for (int k = 0; k < p.bays; ++k) {
                const double x = side ? p.span : 0, z = p.stayAt(side);
                const auto at = [&](int line) { return stations.at({std::lround(x * 1000), std::lround(line * p.bay * 1000), std::lround(z * 1000)}); };
                std::vector<int> line{at(k)};
                if (std::find(braced.begin(), braced.end(), k) != braced.end()) line.push_back(crossings[{k, side ? p.panels : 0}] = node(x, (k + 0.5) * p.bay, z));
                line.push_back(at(k + 1));
                for (std::size_t i = 0; i + 1 < line.size(); ++i) out.stays.push_back(bar(line[i], line[i + 1], steel, stays, i == 0 ? kPin : 0u, i + 2 == line.size() ? kPin : 0u, 180));  // de costas para a aba dos contraventos
            }
        if (!error.empty()) return error;
        // Presa na alma, a escora não impede a mesa comprimida de tombar.
        for (int id : out.columns) {
            auto rules = m.elements().at(id).steel;
            rules.lb = p.level + upperAt(p, m.point3d(m.elements().at(id).start).x - p.x < p.span / 2 ? 0 : p.span) - p.pedestalUp;
            m.setSteelRules(id, rules);
        }
    }
    for (int k : braced) {
        for (const auto& [from, to] : exes) {
            const auto found = middles.find({k, from + 1});
            const int at = to - from == 2 && found != middles.end() ? found->second : 0;
            tie(up[k][from], up[k + 1][to], at), tie(up[k][to], up[k + 1][from], at);
        }
        for (int i : {0, p.panels}) {
            const auto line = [&](int at, const auto& rowsOf) { return metallic ? feet.at({std::lround(i * w * 1000), std::lround(at * p.bay * 1000)}) : rowsOf[static_cast<std::size_t>(at)][static_cast<std::size_t>(i)]; };
            const auto cross = crossings.find({k, i});
            const int at = cross == crossings.end() ? 0 : cross->second;
            tie(line(k, down), up[k + 1][i], at), tie(up[k][i], line(k + 1, down), at);
        }
    }
    if (!error.empty()) return error;
    target = std::move(m);
    if (bars) *bars = std::move(out);
    return {};
}

TrussRoofSketch trussRoofSketch(const TrussRoofPlan& p) {
    using Ink = TrussRoofSketch::Ink;
    TrussRoofSketch out;
    if (!trussRoofProblems(p).empty()) return out;
    const double w = p.panel();
    const auto low = [&](int i) { return p.level + lowerAt(p, i * w); };
    const auto high = [&](int i) { return p.level + upperAt(p, i * w); };
    for (int i = 0; i < p.panels; ++i) {
        out.truss.push_back({Ink::Chord, i * w, low(i), (i + 1) * w, low(i + 1)}), out.truss.push_back({Ink::Chord, i * w, high(i), (i + 1) * w, high(i + 1)});
        if (falls(p, i)) out.truss.push_back({Ink::Web, i * w, high(i), (i + 1) * w, low(i + 1)});
        else out.truss.push_back({Ink::Web, i * w, low(i), (i + 1) * w, high(i + 1)});
    }
    for (int i = 0; i <= p.panels; ++i) out.truss.push_back({Ink::Web, i * w, low(i), i * w, high(i)});
    if (p.stands()) {
        for (double x : {0.0, p.span}) out.truss.push_back({Ink::Column, x, 0, x, p.level + (p.under == Under::Steel ? upperAt(p, x) : lowerAt(p, x))});
        // A escora vem de frente: um traço grosso atravessado no pilar.
        if (p.stays && p.under == Under::Steel)
            for (int side : {0, 1}) out.truss.push_back({Ink::Knee, side * p.span - 0.20, p.stayAt(side), side * p.span + 0.20, p.stayAt(side)});
        const int shown = !p.gated(0) && p.gated(1) ? 1 : 0;
        for (int i : p.gableNodes(shown)) out.truss.push_back({Ink::Gable, i * w, 0, i * w, low(i)});
        const double a = p.gateNodes()[0] * w, b = p.gateNodes()[1] * w;
        for (double z : p.girtRows()) {
            if (!p.gated(shown) || z >= p.gateHeight + 0.30) out.truss.push_back({Ink::Girt, 0, z, p.span, z});
            else out.truss.push_back({Ink::Girt, 0, z, a, z}), out.truss.push_back({Ink::Girt, b, z, p.span, z});
        }
        if (p.gated(shown)) out.truss.push_back({Ink::Gate, a, 0, a, p.gateHeight}), out.truss.push_back({Ink::Gate, a, p.gateHeight, b, p.gateHeight}), out.truss.push_back({Ink::Gate, b, p.gateHeight, b, 0});
    }
    if (p.eave > 0)
        for (const auto& [foot, tip] : {std::pair{0.0, -p.eave}, std::pair{p.span, p.span + p.eave}}) {
            out.truss.push_back({Ink::Chord, foot, p.level + upperAt(p, foot), tip, p.level + upperAt(p, tip)});
            out.truss.push_back({Ink::Web, foot, p.level + lowerAt(p, foot), tip, p.level + upperAt(p, tip)});
        }
    const double length = p.bays * p.bay;
    for (int k = 0; k <= p.bays; ++k) out.plan.push_back({Ink::Chord, -p.eave, k * p.bay, p.span + p.eave, k * p.bay});
    for (int i = 0; i <= p.panels; ++i) out.plan.push_back({Ink::Purlin, i * w, -p.verge, i * w, length + p.verge});
    if (p.eave > 0)
        for (double x : {-p.eave, p.span + p.eave}) out.plan.push_back({Ink::Purlin, x, -p.verge, x, length + p.verge});
    for (int end : {0, 1})
        for (int i : p.gableNodes(end)) out.plan.push_back({Ink::Gable, i * w - 0.15, end * length, i * w + 0.15, end * length});
    for (int i : kneed(p))
        for (int k = 0; k <= p.bays; ++k) out.plan.push_back({Ink::Knee, i * w, k * p.bay, i * w, k * p.bay + (k < p.bays ? 1 : -1) * reachAt(p, i)});
    for (int k : bracedBays(p))
        for (const auto& [from, to] : crosses(p)) {
            out.plan.push_back({Ink::Tie, from * w, k * p.bay, to * w, (k + 1) * p.bay});
            out.plan.push_back({Ink::Tie, to * w, k * p.bay, from * w, (k + 1) * p.bay});
        }
    return out;
}
}
