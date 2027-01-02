#include "persistence/ProjectSerializer.h"

#include "core/sections/Folded.h"
#include "core/joints/Fields.h"
#include "core/works/Fields.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <iterator>
#include <optional>
#include <stdexcept>

namespace viga::persistence {
namespace {
using Json = nlohmann::ordered_json;
constexpr const char* kLoadNames[] = {"point_force", "point_moment", "distributed"};
constexpr const char* kDirectionNames[] = {"y", "x", "local", "projected_y", "depth"};
constexpr const char* kAxisNames[] = {"front", "x", "z"};
constexpr const char* kActionNames[] = {"permanent", "live", "wind_x_plus", "wind_x_minus", "wind_y_plus", "wind_y_minus",
                                         "wind_x_plus_2", "wind_x_minus_2", "wind_y_plus_2", "wind_y_minus_2"};
constexpr const char* kOpeningNames[] = {"all", "two_x", "two_y", "dominant", "sealed", "given"};
constexpr const char* kOriginNames[] = {"user", "wall", "wind", "wind_balance"};
constexpr const char* kFacingNames[] = {"down", "left", "up", "right"};
constexpr const char* kAnalysisNames[] = {"linear", "p_delta", "large_displacement", "buckling"};

std::vector<std::tuple<const char*, double*, double>> strainFields(solver::StrainOptions& o) {  // nome, valor e o maior aceito
    return {{"rise", &o.rise, 60}, {"fall", &o.fall, 60}, {"expansion", &o.expansion, 1e-4}, {"shrinkage", &o.shrinkage, 1e-3}, {"gamma", &o.gamma, 3},
            {"psi0", &o.psi0, 1}, {"psi1", &o.psi1, 1}, {"psi2", &o.psi2, 1}};
}

std::array<std::pair<const char*, double*>, 10> combinationFields(solver::CombinationOptions& o) {
    return {{{"gammaG", &o.gammaG}, {"gammaGFavourable", &o.gammaGFavourable}, {"gammaQ", &o.gammaQ},
             {"gammaW", &o.gammaW}, {"psi0", &o.psi0}, {"psi1", &o.psi1}, {"psi2", &o.psi2},
             {"psi0Wind", &o.psi0Wind}, {"psi1Wind", &o.psi1Wind}, {"psi2Wind", &o.psi2Wind}}};
}

// Há sapata isolada com kv informado.
bool sprung(const model::StructuralModel& m) {
    return std::any_of(m.footings().begin(), m.footings().end(), [](const auto& f) {
        return f.second.kind == model::FootingKind::Isolated && f.second.subgrade > 0;
    });
}

// Grupos: o primeiro em "group", como sempre foi; os outros em "moreGroups", só quando há.
template <class T> void readGroups(T& piece, const Json& item, const model::StructuralModel& m) {
    std::vector<int> all = item.value("moreGroups", std::vector<int>{});
    all.insert(all.begin(), item.value("group", 0));
    for (int group : all)
        if (m.groups().count(group)) join(piece, group);
}
void writeMore(Json& item, const std::vector<int>& more) {
    if (!more.empty()) item["moreGroups"] = more;
    else item.erase("moreGroups");
}

// Posição de um nome em uma lista; -1 se não estiver.
template <std::size_t N>
int indexOf(const char* const (&names)[N], const std::string& name) {
    const auto found = std::find(std::begin(names), std::end(names), name);
    return found == std::end(names) ? -1 : static_cast<int>(found - std::begin(names));
}

// Objeto original com o mesmo id, para não perder campos desconhecidos.
Json previous(const Json& source, const char* key, int id) {
    if (source.contains(key) && source.at(key).is_array())
        for (const auto& item : source.at(key))
            if (item.is_object() && item.value("id", 0) == id) return item;
    return Json::object();
}
}

Project fromJson(const std::string& text) {
    Json j;
    std::optional<bool> soil;  // ausente em arquivos anteriores à opção
    try {
        j = Json::parse(text);
    } catch (const std::exception&) {
        throw std::runtime_error("O arquivo não é um JSON válido (pode estar corrompido).");
    }
    if (!j.is_object() || !j.contains("format") || j.at("format") != Json("analise-de-vigas"))
        throw std::runtime_error("Este não é um projeto do SIGMA.");
    Project p;
    try {
        const std::string version = j.at("formatVersion");
        if (std::stoi(version) < 1 || std::stoi(version) > kFormatMajorBuried)
            throw std::runtime_error("Versão de formato " + version +
                                     " incompatível. Atualize o programa para abrir este projeto.");
        p.rules = j.value("detailingRules", 0);
        const auto& settings = j.at("settings");
        p.snap.enabled = settings.at("snapEnabled");
        p.snap.spacing = settings.at("gridSpacing");
        if (!(p.snap.spacing > 0)) throw std::runtime_error("Espaçamento de grade inválido.");
        if (settings.contains("analysis")) {
            const auto& a = settings.at("analysis");
            const std::string type = a.value("type", "linear");
            int index = -1;
            for (int i = 0; i < 4; ++i)
                if (type == kAnalysisNames[i]) index = i;
            p.analysis.type = static_cast<solver::AnalysisType>(index);
            p.analysis.plumb = a.value("plumb", 0.0);
            p.analysis.bow = a.value("bow", 0.0);
            p.analysis.steps = a.value("steps", 20);
            p.analysis.deflectionRatio = a.value("deflectionRatio", 250.0);
            p.analysis.cantileverDouble = a.value("cantileverDouble", false);
            p.analysis.selfWeight = a.value("selfWeight", false);
            p.analysis.torsionStiffness = a.value("torsionStiffness", 1.0);
            p.analysis.jointReduction = a.value("jointReduction", 0.0);
            p.analysis.plumbAxis = a.value("plumbAxis", 0) == 1 ? 1 : 0;
            p.analysis.physicalNonlinearity = a.value("physicalNonlinearity", false);
            p.analysis.gammaF = a.value("gammaF", 1.4);
            p.analysis.diaphragm = a.value("diaphragm", false);
            p.analysis.slabMesh = a.value("slabMesh", false);
            p.analysis.rigidJoints = a.value("rigidJoints", false);
            p.analysis.slabEdgeSteel = a.value("slabEdgeSteel", false);
            if (a.contains("soil")) soil = a.at("soil").get<bool>();
            p.analysis.soilShared = a.value("soilShared", false);
            p.analysis.slabFrames = a.value("slabFrames", false);
            if (a.contains("strain")) {
                const auto& s = a.at("strain");
                auto& o = p.analysis.strain;
                o.enabled = s.value("enabled", false);
                for (const auto& [name, field, most] : strainFields(o)) {
                    *field = s.value(name, *field);
                    if (!(*field >= 0) || !(*field <= most)) throw std::runtime_error("Temperatura ou retração inválida.");
                }
            }
            if (a.contains("combinations")) {
                const auto& c = a.at("combinations");
                solver::CombinationOptions& o = p.analysis.combinations;
                o.enabled = c.value("enabled", false);
                o.alternate = c.value("alternate", false);
                for (const auto& [name, field] : combinationFields(o)) {
                    *field = c.value(name, *field);
                    const bool factor = std::string(name).rfind("gamma", 0) == 0;
                    if (!(*field >= 0) || !(*field <= (factor ? 3 : 1)))
                        throw std::runtime_error("Coeficiente de combinação inválido.");
                }
            }
            if (!(p.analysis.gammaF >= 1 && p.analysis.gammaF <= 3))
                throw std::runtime_error("Coeficiente das cargas inválido.");
            if (!(p.analysis.torsionStiffness > 0 && p.analysis.torsionStiffness <= 1))
                throw std::runtime_error("Rigidez à torção inválida.");
            if (p.analysis.jointReduction != 0 && !(p.analysis.jointReduction >= 1 && p.analysis.jointReduction <= 100))
                throw std::runtime_error("Redução da rigidez das ligações inválida.");
            if (!(p.analysis.deflectionRatio >= 0)) throw std::runtime_error("Limite de flecha inválido.");
            if (index < 0 || !(p.analysis.plumb >= 0) || !(p.analysis.bow >= 0) || p.analysis.steps < 1 ||
                p.analysis.steps > 1000)
                throw std::runtime_error("Configuração de análise inválida.");
        }
        for (const auto& u : settings.value("underlays", Json::array())) {
            drawing::Underlay plan;
            plan.file = u.value("file", ""), plan.relative = u.value("relative", "");
            if (u.contains("level") && u.at("level").is_number()) plan.level = u.at("level").get<double>();
            plan.metres = u.value("metres", 1.0);
            plan.base = u.value("base", drawing::PlanPoint{}), plan.at = u.value("at", drawing::PlanPoint{});
            plan.angle = u.value("angle", 0.0), plan.shown = u.value("shown", true);
            for (const auto& layer : u.value("hidden", Json::array())) plan.hidden.insert(layer.get<std::string>());
            // É só referência: uma planta com dados estragados não impede de abrir o projeto.
            if (plan.metres > 0 && std::isfinite(plan.metres) && !plan.file.empty()) p.underlays.push_back(std::move(plan));
        }
        if (settings.contains("wind")) {
            const auto& w = settings.at("wind");
            actions::WindSettings& o = p.wind;
            o.v0 = w.value("v0", o.v0), o.s1 = w.value("s1", o.s1), o.s3 = w.value("s3", o.s3);
            o.category = std::clamp(w.value("category", o.category), 1, 5);
            o.drag = w.value("drag", o.drag);
            o.influence = w.value("influence", o.influence), o.facade = w.value("facade", o.facade);
            o.directions = w.value("directions", o.directions);
            if (w.contains("shed")) {
                const auto& g = w.at("shed");
                o.shed.on = g.value("on", true), o.shed.face = std::clamp(g.value("face", 0), 0, 3), o.shed.ratio = g.value("ratio", o.shed.ratio);
                o.shed.openings = static_cast<actions::ShedSettings::Openings>(std::max(indexOf(kOpeningNames, g.value("openings", "all")), 0));
                o.shed.given = g.value("internal", o.shed.given), o.shed.peaks = g.value("peaks", true), o.shed.below = g.value("below", 0.0);
                if (g.contains("gates"))
                    for (const auto& q : g.at("gates")) o.shed.gates.push_back({std::clamp(q.value("wall", 2), 0, 3), q.value("from", 0.0), q.value("to", 0.0), q.value("height", 0.0)});
            }
        }
        if (settings.contains("purchase")) {
            const auto& w = settings.at("purchase");
            p.purchase.stock = w.value("stock", p.purchase.stock);
            p.purchase.useful = w.value("useful", p.purchase.useful);
            p.purchase.profileStock = w.value("profileStock", p.purchase.profileStock);
            for (const auto& item : w.value("materials", Json::array()))
                p.purchase.materials[item.at("name").get<std::string>()] = item.at("price").get<double>();
            for (const auto& item : w.value("steel", Json::array()))
                p.purchase.steel[concrete::steelKey(item.at("diameter").get<double>(), item.at("grade").get<int>())] =
                    item.at("price").get<double>();
            for (const auto& item : w.value("work", Json::array()))
                p.purchase.work[item.at("name").get<std::string>()] = item.at("price").get<double>();
            for (const auto& item : w.value("steelWork", Json::array()))
                p.purchase.steelWork[concrete::steelKey(item.at("diameter").get<double>(), item.at("grade").get<int>())] =
                    item.at("price").get<double>();
            // Até a versão 0.40 não havia tabela: quem já tinha preços continua só com os seus.
            const bool own = !p.purchase.materials.empty() || !p.purchase.steel.empty();
            p.purchase.region = w.value("region", own ? std::string() : p.purchase.region);
            p.purchase.wallType = w.value("wallType", p.purchase.wallType);
            p.purchase.typedWalls = w.value("typedWalls", p.purchase.typedWalls);
            if (const auto wrong = concrete::checkPurchase(p.purchase); !wrong.empty()) throw std::runtime_error(wrong);
        }
        if (!j.contains("materials") && !j.contains("sections")) {
            // Formato 1.0: ganha a biblioteca de exemplo, sem atribuir nada aos elementos.
            p.model.addExampleLibrary();
        }
        for (const auto& m : j.value("materials", Json::array())) {
            const double tension = m.value("strengthTension", 0.0), compression = m.value("strengthCompression", 0.0);
            if (!(tension >= 0) || !(compression >= 0)) throw std::runtime_error("Resistência de material inválida.");
            const double weight = m.value("unitWeight", 0.0);
            if (!(weight >= 0)) throw std::runtime_error("Peso específico de material inválido.");
            const double poisson = m.value("poisson", 0.0);
            if (!(poisson >= 0) || !(poisson < 0.5)) throw std::runtime_error("Coeficiente de Poisson inválido.");
            if (!p.model.insertMaterial(
                    {m.at("id"), m.at("name"), m.at("e"), m.at("unit"), tension, compression, weight, poisson}))
                throw std::runtime_error("Identificador de material repetido ou inválido.");
        }
        for (const auto& s : j.value("sections", Json::array()))
            if (!p.model.insertSection({s.at("id"), s.at("name"), s.at("area"), s.at("inertia"),
                                        s.at("areaUnit"), s.at("inertiaUnit"), s.value("shape", "custom"),
                                        s.value("dimensions", std::vector<double>{}),
                                        s.value("dimensionUnit", "mm"), s.value("inertiaWeak", 0.0),
                                        s.value("torsion", 0.0)}))
                throw std::runtime_error("Identificador de seção repetido ou inválido.");
        for (const auto& n : j.at("nodes"))
            if (!p.model.insertNode({n.at("id"), n.at("x"), n.at("y"), n.at("z")}))
                throw std::runtime_error("Identificador de nó repetido ou inválido.");
        // Antes do formato 4 não havia terceira dimensão.
        if (std::stoi(version) < 4 && !p.model.planar())
            throw std::runtime_error("Geometria inválida no arquivo: há nó fora do plano em um projeto 2D.");
        for (const auto& g : j.value("groups", Json::array()))
            if (!p.model.insertGroup(g.at("id"), g.at("name")))
                throw std::runtime_error("Grupo repetido ou sem nome.");
        for (const auto& e : j.at("elements")) {
            if (e.at("type") != Json("beam_eb"))
                throw std::runtime_error("Tipo de elemento desconhecido.");
            if (!p.model.insertElement({e.at("id"), e.at("nodes").at(0), e.at("nodes").at(1),
                                        model::ElementType::BeamEulerBernoulli,
                                        e.value("material", 0), e.value("section", 0),
                                        e.value("releaseStart", 0u), e.value("releaseEnd", 0u),
                                        e.value("springStart", 0.0), e.value("springEnd", 0.0),
                                        0,
                                        e.value("roll", 0.0)}))
                throw std::runtime_error("Elemento repetido ou ligado a nó inexistente.");
            model::Element grouped;
            readGroups(grouped, e, p.model);
            for (int group : groupsOf(grouped)) p.model.joinGroup({e.at("id")}, group);
            if (e.value("follow", false)) p.model.setFollow(e.at("id"), true);
            if (e.contains("steel")) {
                const auto& s = e.at("steel");
                metal::Rules rules{s.value("lx", 0.0), s.value("ly", 0.0), s.value("lb", 0.0), s.value("net", 0.75), s.value("centred", false), s.value("tie", false), s.value("sheeted", false), {}};
                if (!(rules.lx >= 0) || !(rules.ly >= 0) || !std::isfinite(rules.lx + rules.ly + rules.lb) || !(rules.net > 0) || !(rules.net <= 1))
                    throw std::runtime_error("Dados de barra de aço inválidos.");
                if (s.contains("composite")) {
                    const auto& c = s.at("composite");
                    auto& r = rules.composite;
                    r.on = c.value("on", true), r.stud = c.value("stud", r.stud), r.studs = c.value("studs", 0), r.deck = c.value("deck", 0.0), r.pitch = c.value("pitch", r.pitch);
                    r.alongDeck = c.value("alongDeck", false), r.shored = c.value("shored", false), r.camber = c.value("camber", 0.0);
                    if (!(r.stud > 0) || !(r.stud < 0.1) || r.studs < 0 || !(r.deck >= 0) || !(r.pitch > 0) || !(r.camber >= 0)) throw std::runtime_error("Dados de viga mista inválidos.");
                }
                p.model.setSteelRules(e.at("id"), rules);
            }
        }
        for (const auto& t : j.value("floorTypes", Json::array())) {
            const int number = t.at("id");
            model::FloorType type{0, t.value("name", ""), t.at("levels").get<std::vector<double>>(), t.value("sameSteel", true)};
            if (number <= 0 || !std::all_of(type.levels.begin(), type.levels.end(), [](double z) { return std::isfinite(z); }) || !p.model.insertFloorType(number, type))
                throw std::runtime_error("Pavimento-tipo inválido ou repetido.");
        }
        for (const auto& s : j.value("supports", Json::array())) {
            if (!p.model.insertSupport(s.at("node"), {s.at("ux"), s.at("uy"), s.at("rz"), s.value("ud", false),
                                                      s.value("rx", false), s.value("rv", false)}))
                throw std::runtime_error("Apoio repetido ou em nó inexistente.");
            if (!s.contains("facing")) continue;
            const std::string name = s.at("facing");
            const auto found = std::find(std::begin(kFacingNames), std::end(kFacingNames), name);
            if (found == std::end(kFacingNames) ||
                !p.model.insertFacing(s.at("node"), static_cast<model::Facing>(found - std::begin(kFacingNames))))
                throw std::runtime_error("Orientação de apoio inválida.");
        }
        for (const auto& h : j.value("hinges", Json::array()))
            if (!p.model.insertHinge(h)) throw std::runtime_error("Rótula repetida ou em nó inexistente.");
        for (const auto& l : j.value("loads", Json::array())) {
            model::Load load;
            load.id = l.at("id");
            const std::string type = l.at("type");
            int index = -1;
            for (int i = 0; i < 3; ++i)
                if (type == kLoadNames[i]) index = i;
            if (index < 0) throw std::runtime_error("Tipo de carga desconhecido.");
            load.type = static_cast<model::LoadType>(index);
            load.value = l.at("value");
            load.node = l.value("node", 0);
            for (const auto& s : l.value("segments", Json::array()))
                load.segments.push_back({s.at("element"), s.at("a"), s.at("b")});
            const std::string direction = l.value("direction", "y");
            int axis = -1;
            for (int i = 0; i < 5; ++i)
                if (direction == kDirectionNames[i]) axis = i;
            if (axis < 0) throw std::runtime_error("Direção de carga desconhecida.");
            load.direction = static_cast<model::LoadDirection>(axis);
            if (l.contains("valueEnd")) load.valueEnd = l.at("valueEnd").get<double>();
            load.offset = l.value("offset", 0.0);
            const std::string around = l.value("axis", "front");
            int turn = -1;
            for (int i = 0; i < 3; ++i)
                if (around == kAxisNames[i]) turn = i;
            if (turn < 0) throw std::runtime_error("Eixo de momento desconhecido.");
            load.axis = static_cast<model::MomentAxis>(turn);
            const int action = indexOf(kActionNames, l.value("action", "permanent"));
            const int origin = indexOf(kOriginNames, l.value("origin", "user"));
            if (action < 0 || origin < 0) throw std::runtime_error("Tipo de ação desconhecido.");
            load.action = static_cast<model::Action>(action);
            load.origin = static_cast<model::LoadOrigin>(origin);
            if (const auto w = l.find("wall"); w != l.end() && load.origin == model::LoadOrigin::Wall)
                load.wall = {w->value("name", std::string()), w->value("height", 0.0), w->value("openings", 0.0)};
            if (!p.model.insertLoad(load)) throw std::runtime_error("Identificador de carga repetido ou inválido.");
        }
        for (const auto& s : j.value("footings", Json::array())) {
            model::Footing f;
            f.id = s.at("id"), f.node = s.at("node"), f.material = s.at("material");
            f.a = s.at("a"), f.b = s.at("b"), f.h = s.at("h");
            f.depth = s.value("depth", f.depth), f.soil = s.value("soil", f.soil);
            f.soilWeight = s.value("soilWeight", f.soilWeight), f.friction = s.value("friction", f.friction);
            f.cover = s.value("cover", f.cover), f.phi = s.value("phi", 0.0);
            f.subgrade = s.value("subgrade", 0.0);
            readGroups(f, s, p.model);
            const int kind = s.value("kind", 0);
            if (kind < 0 || kind > 5) throw std::runtime_error("Tipo de fundação desconhecido.");
            f.kind = static_cast<model::FootingKind>(kind);
            f.partner = s.value("partner", 0);
            f.gap = s.value("gap", f.gap), f.atLimit = s.value("atLimit", false), f.shift = s.value("shift", 0.0);
            f.beamWidth = s.value("beamWidth", f.beamWidth), f.beamHeight = s.value("beamHeight", f.beamHeight);
            f.piles = s.value("piles", f.piles), f.pileDiameter = s.value("pileDiameter", f.pileDiameter);
            f.pileLoad = s.value("pileLoad", f.pileLoad), f.pileSpacing = s.value("pileSpacing", f.pileSpacing);
            f.pileEmbed = s.value("pileEmbed", f.pileEmbed), f.pileMargin = s.value("pileMargin", f.pileMargin);
            f.turned = s.value("turned", false);
            f.sloped = s.value("sloped", false);
            f.others = s.value("others", f.others), f.shiftY = s.value("shiftY", 0.0), f.added = s.value("added", 0.0);
            if (!p.model.insertFooting(f)) throw std::runtime_error("Sapata inválida ou repetida.");
        }
        for (const auto& s : j.value("slabs", Json::array())) {
            model::Slab slab;
            slab.id = s.at("id");
            slab.corners = s.at("nodes").get<std::array<int, 4>>();
            slab.outline = s.value("outline", slab.outline);
            slab.openings = s.value("openings", slab.openings);
            slab.edgeLoad = s.value("edgeLoad", 0.0);
            slab.way = s.value("oneWay", 0);
            if (const std::string kind = s.value("kind", "solid"); kind != "solid") {
                if (kind != "joist" && kind != "ribbed") throw std::runtime_error("Tipo de laje desconhecido: " + kind + ".");
                slab.kind = kind == "joist" ? model::SlabKind::Joist : model::SlabKind::Ribbed;
                const auto& r = s.at("ribs");
                auto& ribs = slab.ribs;
                ribs.width = r.at("width"), ribs.spacing = r.at("spacing"), ribs.topping = r.at("topping");
                ribs.way = r.value("way", 0), ribs.filler = r.value("filler", 0.0), ribs.solid = r.value("solid", 0.0), ribs.camber = r.value("camber", 0.0);
                ribs.continuous = r.value("continuous", false), ribs.truss = r.value("truss", std::string());
            }
            slab.material = s.at("material");
            slab.thickness = s.at("thickness");
            slab.finishes = s.value("finishes", slab.finishes);
            slab.live = s.value("live", slab.live);
            slab.cover = s.value("cover", slab.cover);
            slab.psi2 = s.value("psi2", slab.psi2);
            slab.phi = s.value("phi", 0.0);
            readGroups(slab, s, p.model);
            if (!p.model.insertSlab(slab)) throw std::runtime_error("Laje inválida ou repetida.");
        }
        for (const auto& s : j.value("stairs", Json::array())) {
            model::Stair t;
            t.id = s.at("id"), t.node = s.at("node"), t.material = s.at("material");
            const int shape = s.at("shape");
            if (shape < 0 || shape > 2) throw std::runtime_error("Tipo de escada desconhecido.");
            t.shape = static_cast<model::StairShape>(shape);
            t.dx = s.value("dx", 0.0), t.dy = s.value("dy", 0.0), t.direction = s.value("direction", 0);
            t.left = s.value("left", true), t.rise = s.at("rise");
            t.risers1 = s.at("risers1"), t.risers2 = s.value("risers2", 0), t.tread = s.at("tread");
            t.start = s.value("start", 0.0), t.end = s.value("end", 0.0);
            t.width1 = s.at("width1"), t.width2 = s.value("width2", t.width1);
            t.landing = s.value("landing", t.landing), t.gap = s.value("gap", t.gap), t.carrier = s.value("carrier", 1);
            t.ground = s.value("ground", false), t.thickness = s.at("thickness");
            t.finishes = s.value("finishes", t.finishes), t.live = s.value("live", t.live);
            t.cover = s.value("cover", t.cover), t.psi2 = s.value("psi2", t.psi2), t.phi = s.value("phi", 0.0);
            readGroups(t, s, p.model);
            if (!p.model.insertStair(t)) throw std::runtime_error("Escada inválida ou repetida.");
        }
        for (const auto& s : j.value("elevators", Json::array())) {
            model::Elevator e;
            e.id = s.at("id"), e.corners = s.at("nodes").get<std::array<int, 4>>();
            e.height = s.value("height", 0.0), e.machine = s.value("machine", 0.0), e.suspended = s.value("suspended", 0.0);
            e.capacity = s.value("capacity", 0.0), e.impact = s.value("impact", e.impact), e.bearing = s.value("bearing", 0);
            readGroups(e, s, p.model);
            if (!p.model.insertElevator(e)) throw std::runtime_error("Elevador inválido ou repetido.");
        }
        for (const auto& s : j.value("connections", Json::array())) {
            static const std::map<std::string, model::JointKind> kinds{{"cleats", model::JointKind::Cleats}, {"tab", model::JointKind::Tab}, {"endPlate", model::JointKind::EndPlate},
                                                                       {"base", model::JointKind::Base}, {"splice", model::JointKind::Splice}, {"gusset", model::JointKind::Gusset}, {"purlin", model::JointKind::Purlin}, {"truss", model::JointKind::Truss}, {"bearing", model::JointKind::Seat}, {"girt", model::JointKind::Girt}, {"portal", model::JointKind::Portal}, {"cap", model::JointKind::Cap}, {"fin", model::JointKind::Fin}};
            model::Joint joint;
            joint.id = s.at("id"), joint.kind = kinds.at(s.at("kind").get<std::string>()), joint.node = s.at("node"), joint.bar = s.value("bar", 0);
            const Json data = s.value("data", Json::object());
            for (auto& field : joints::everyField(joint)) std::visit([&](auto* at) { *at = data.value(field.key, *at); }, field.at);
            if (!p.model.insertJoint(joint)) throw std::runtime_error("Ligação inválida ou repetida.");
        }
        for (const auto& s : j.value("works", Json::array())) {
            model::Work w;
            const std::string kind = s.at("kind");
            if (kind == "wall") w.data = model::RetainingWall{};
            else if (kind == "tank") w.data = model::Tank{};
            else if (kind == "corbel") w.data = model::Corbel{};
            else throw std::runtime_error("Peça desconhecida no arquivo: " + kind + ".");
            w.id = s.at("id"), w.node = s.value("node", 0), w.material = s.at("material"), w.cover = s.value("cover", w.cover);
            w.dx = s.value("dx", 0.0), w.dy = s.value("dy", 0.0), w.dz = s.value("dz", 0.0), w.direction = s.value("direction", 0);
            w.toBuilding = s.value("toBuilding", true);
            const Json& data = s.at("data");
            // Da 0.47: a tampa não tinha o reforço da abertura, e o projeto continua como estava.
            if (auto* tank = std::get_if<model::Tank>(&w.data); tank && !data.contains("hatch")) tank->hatch = 0;
            for (auto& field : works::fieldsOf(w)) std::visit([&](auto* at) { *at = data.value(field.key, *at); }, field.at);
            if (!p.model.insertWork(w)) throw std::runtime_error("Muro, reservatório ou consolo inválido ou repetido.");
        }
        for (const auto& d : j.value("details", Json::array())) {
            concrete::BeamDetail detail{d.at("id"), d.at("elements").get<std::vector<int>>(), {}};
            concrete::Params& params = detail.params;
            for (const auto& [name, field] :
                 {std::pair{"fck", &params.fck}, std::pair{"fyk", &params.fyk}, std::pair{"fywk", &params.fywk},
                  std::pair{"cover", &params.cover}, std::pair{"gammaF", &params.gammaF},
                  std::pair{"gammaC", &params.gammaC}, std::pair{"gammaS", &params.gammaS},
                  std::pair{"aggregate", &params.aggregate}, std::pair{"phiBottom", &params.phiBottom},
                  std::pair{"phiTop", &params.phiTop}, std::pair{"phiStirrup", &params.phiStirrup}}) {
                *field = d.value(name, *field);
                if (!(*field >= 0)) throw std::runtime_error("Detalhamento com valor inválido.");
            }
            params.straightBars = d.value("straightBars", false);
            params.uniformStirrups = d.value("uniformStirrups", false);
            params.effectiveFlange = d.value("effectiveFlange", true);
            params.flangeBars = d.value("flangeBars", false);
            params.crackLimit = d.value("crackLimit", params.crackLimit);
            params.camber = d.value("camber", 0.0);
            params.doubleSteel = d.value("doubleSteel", true);
            params.slabFlange = d.value("slabFlange", false);
            params.mixed = d.value("mixed", true);
            params.phiBottom2 = d.value("phiBottom2", 0.0), params.phiTop2 = d.value("phiTop2", 0.0);
            params.vibrator = d.value("vibrator", params.vibrator), params.drop = d.value("drop", 0.0);
            if (!(params.phiBottom2 >= 0) || !(params.phiTop2 >= 0) || !(params.vibrator >= 0 && params.vibrator <= 0.1) ||
                !(std::abs(params.drop) <= 2))
                throw std::runtime_error("Detalhamento com valor inválido.");
            if (!(params.camber >= 0 && params.camber <= 0.2)) throw std::runtime_error("Contraflecha inválida.");
            if (!(params.crackLimit >= 0 && params.crackLimit <= 0.001))
                throw std::runtime_error("Detalhamento com valor inválido.");
            detail.column = d.value("column", false);
            detail.barsB = d.value("barsB", 0);
            detail.barsH = d.value("barsH", 0);
            detail.alignB = d.value("alignB", 0), detail.alignH = d.value("alignH", 0);
            if (std::abs(detail.alignB) > 1 || std::abs(detail.alignH) > 1) throw std::runtime_error("Detalhamento com valor inválido.");
            if (detail.barsB < 0 || detail.barsB > 40 || detail.barsH < 0 || detail.barsH > 40)
                throw std::runtime_error("Detalhamento com valor inválido.");
            if (!p.model.insertDetail(detail)) throw std::runtime_error("Detalhamento inválido ou repetido.");
        }
    } catch (const nlohmann::json::exception& e) {
        throw std::runtime_error(std::string("Projeto incompleto ou com campo inválido: ") + e.what());
    } catch (const std::invalid_argument&) {
        throw std::runtime_error("Versão de formato ilegível.");
    }
    const auto problems = p.model.validate();
    if (!problems.empty()) throw std::runtime_error("Geometria inválida no arquivo: " + problems.front());
    p.analysis.soil = soil.value_or(sprung(p.model));
    p.source = std::move(j);
    return p;
}

std::string toJson(const Project& p) {
    Json j = p.source;
    j["format"] = "analise-de-vigas";
    j["detailingRules"] = kDetailingRules;
    // Só projetos com profundidade passam ao formato 4; os planos continuam abrindo em versões anteriores.
    bool outOfPlane = false;
    for (const auto& [node, s] : p.model.supports()) outOfPlane = outOfPlane || s.outOfPlane();
    for (const auto& [id, l] : p.model.loads()) outOfPlane = outOfPlane || l.outOfPlane();
    const bool spatial = outOfPlane || !p.model.planar();
    bool floors = !p.model.slabs().empty();
    for (const auto& [id, d] : p.model.details()) floors = floors || d.column;
    bool actions = false;
    for (const auto& [id, l] : p.model.loads()) actions = actions || l.action != model::Action::Permanent;
    const bool stairs = !p.model.stairs().empty() || !p.model.elevators().empty();
    bool meshed = p.analysis.slabMesh;
    for (const auto& [id, s] : p.model.slabs()) meshed = meshed || s.needsMesh();
    const bool ribbed = std::any_of(p.model.slabs().begin(), p.model.slabs().end(), [](const auto& s) { return s.second.ribbed(); });
    const bool walls = std::any_of(p.model.details().begin(), p.model.details().end(),
                                   [](const auto& d) { return d.second.barsB > 12 || d.second.barsH > 12; });
    const bool linked = std::any_of(p.model.footings().begin(), p.model.footings().end(),
                                    [](const auto& f) { return f.second.kind != model::FootingKind::Isolated; });
    const bool rafts = std::any_of(p.model.footings().begin(), p.model.footings().end(), [](const auto& f) { return f.second.elastic(); });
    const bool joints = p.analysis.rigidJoints ||
                        std::any_of(p.model.details().begin(), p.model.details().end(), [](const auto& item) {
                            const auto& d = item.second;
                            return d.alignB || d.alignH || d.params.drop != 0 || d.params.phiBottom2 > 0 || d.params.phiTop2 > 0;
                        });
    const bool shapes = std::any_of(p.model.slabs().begin(), p.model.slabs().end(), [](const auto& s) { return s.second.way > 0; }) ||
                        std::any_of(p.model.footings().begin(), p.model.footings().end(), [](const auto& f) { return f.second.sloped; });
    const bool ignored = !p.analysis.soil && sprung(p.model);
    const bool together = p.analysis.soilShared || p.analysis.slabFrames || p.analysis.strain.enabled;
    const bool works = !p.model.works().empty();
    const bool steel = std::any_of(p.model.sections().begin(), p.model.sections().end(), [](const auto& s) { return s.second.shape == "w"; }) ||
                       std::any_of(p.model.elements().begin(), p.model.elements().end(), [](const auto& e) { return !(e.second.steel == metal::Rules{}); });
    const bool connected = !p.model.joints().empty();
    const bool shed = p.wind.shed != actions::ShedSettings{} ||
                      std::any_of(p.model.loads().begin(), p.model.loads().end(), [](const auto& item) { return model::secondWind(item.second.action); });
    const bool composite = std::any_of(p.model.elements().begin(), p.model.elements().end(), [](const auto& item) { return item.second.steel.composite != metal::Composite{}; });
    const bool tee = std::any_of(p.model.details().begin(), p.model.details().end(), [](const auto& item) { return item.second.params.slabFlange; });
    const bool folded = std::any_of(p.model.sections().begin(), p.model.sections().end(), [](const auto& s) { return sections::isFolded(s.second.shape); }) ||
                        std::any_of(p.model.elements().begin(), p.model.elements().end(), [](const auto& e) { return e.second.steel.sheeted; });
    const bool purlins = std::any_of(p.model.sections().begin(), p.model.sections().end(), [](const auto& s) { return s.second.shape == "ze"; }) ||
                         std::any_of(p.model.joints().begin(), p.model.joints().end(), [](const auto& j) { return j.second.kind == model::JointKind::Purlin; });
    const bool trusses = std::any_of(p.model.sections().begin(), p.model.sections().end(), [](const auto& s) { return s.second.shape == "cr" || s.second.shape == "tf"; }) ||
                         std::any_of(p.model.joints().begin(), p.model.joints().end(), [](const auto& j) { return j.second.kind == model::JointKind::Truss; });
    const bool roofs = p.wind.shed.below > 0 || std::any_of(p.model.joints().begin(), p.model.joints().end(), [](const auto& j) { return j.second.kind == model::JointKind::Seat; });
    const bool cladding = !p.wind.shed.gates.empty() || std::any_of(p.model.joints().begin(), p.model.joints().end(), [](const auto& j) { return j.second.kind == model::JointKind::Girt; });
    const bool posts = std::any_of(p.model.joints().begin(), p.model.joints().end(), [](const auto& j) { return j.second.kind == model::JointKind::Portal || j.second.kind == model::JointKind::Cap || j.second.kind == model::JointKind::Fin; });
    const bool sides = std::any_of(p.model.joints().begin(), p.model.joints().end(), [](const auto& j) { return j.second.kind == model::JointKind::Portal && j.second.bar; });
    const int major = p.wind.shed.below < 0 ? kFormatMajorBuried
                      : sides        ? kFormatMajorTwoSides
                      : posts        ? kFormatMajorSteelPosts
                      : cladding     ? kFormatMajorCladding
                      : roofs        ? kFormatMajorRoofs
                      : trusses    ? kFormatMajorTrusses
                      : purlins      ? kFormatMajorPurlins
                      : folded     ? kFormatMajorFolded
                      : tee        ? kFormatMajorSlabFlange
                      : composite  ? kFormatMajorComposite
                      : shed       ? kFormatMajorShedWind
                      : connected  ? kFormatMajorJointsOfSteel
                      : steel      ? kFormatMajorSteel
                      : works      ? kFormatMajorWorks
                      : together   ? kFormatMajorTogether
                      : ignored    ? kFormatMajorSoil
                      : shapes     ? kFormatMajorShapes
                      : rafts      ? kFormatMajorRafts
                      : joints     ? kFormatMajorJoints
                      : linked     ? kFormatMajorFoundations
                      : walls      ? kFormatMajorWalls
                      : ribbed     ? kFormatMajorRibs
                      : meshed     ? kFormatMajorMesh
                      : stairs     ? kFormatMajorStairs
                      : actions    ? kFormatMajorActions
                      : floors     ? kFormatMajorFloors
                      : outOfPlane ? kFormatMajorSpatial
                      : spatial    ? kFormatMajor3d
                                   : kFormatMajor,
              minor = connected || steel || works || together || ignored || shapes || rafts || joints || linked || walls || ribbed || meshed || stairs || actions || floors || spatial ? 0 : kFormatMinor;
    const std::string current = std::to_string(major) + "." + std::to_string(minor);
    // Um arquivo mais antigo passa à versão atual; um mais novo mantém a sua.
    const std::string read = j.value("formatVersion", current);
    const bool newer = std::stoi(read) == major && std::stoi(read.substr(read.find('.') + 1)) > minor;
    j["formatVersion"] = newer ? read : current;
    j["settings"]["snapEnabled"] = p.snap.enabled;
    j["settings"]["gridSpacing"] = p.snap.spacing;
    auto& analysis = j["settings"]["analysis"];
    analysis["type"] = kAnalysisNames[static_cast<int>(p.analysis.type)];
    analysis["plumb"] = p.analysis.plumb;
    analysis["bow"] = p.analysis.bow;
    analysis["steps"] = p.analysis.steps;
    analysis["deflectionRatio"] = p.analysis.deflectionRatio;
    analysis["cantileverDouble"] = p.analysis.cantileverDouble;
    analysis["selfWeight"] = p.analysis.selfWeight;
    analysis["torsionStiffness"] = p.analysis.torsionStiffness;
    // Só quando há o que lembrar: com ligações rígidas o arquivo não ganha o campo.
    if (p.analysis.jointReduction > 0 || analysis.contains("jointReduction"))
        analysis["jointReduction"] = p.analysis.jointReduction;
    analysis["plumbAxis"] = p.analysis.plumbAxis;
    analysis["physicalNonlinearity"] = p.analysis.physicalNonlinearity;
    analysis["gammaF"] = p.analysis.gammaF;
    auto coefficients = p.analysis.combinations;
    analysis["combinations"]["enabled"] = coefficients.enabled;
    analysis["combinations"]["alternate"] = coefficients.alternate;
    analysis["diaphragm"] = p.analysis.diaphragm;
    // Sem o campo, o arquivo considera o solo quando há sapata isolada com kv: é o que sempre se fez.
    if (p.analysis.soil != sprung(p.model) || analysis.contains("soil")) analysis["soil"] = p.analysis.soil;
    if (p.analysis.soilShared || analysis.contains("soilShared")) analysis["soilShared"] = p.analysis.soilShared;
    if (p.analysis.slabFrames || analysis.contains("slabFrames")) analysis["slabFrames"] = p.analysis.slabFrames;
    if (p.analysis.strain != solver::StrainOptions{} || analysis.contains("strain")) {
        auto strain = p.analysis.strain;
        analysis["strain"]["enabled"] = strain.enabled;
        for (const auto& [name, field, most] : strainFields(strain)) analysis["strain"][name] = *field;
    }
    if (p.analysis.slabEdgeSteel || analysis.contains("slabEdgeSteel")) analysis["slabEdgeSteel"] = p.analysis.slabEdgeSteel;
    if (p.analysis.slabMesh || analysis.contains("slabMesh")) analysis["slabMesh"] = p.analysis.slabMesh;
    if (p.analysis.rigidJoints || analysis.contains("rigidJoints")) analysis["rigidJoints"] = p.analysis.rigidJoints;
    for (const auto& [name, field] : combinationFields(coefficients)) analysis["combinations"][name] = *field;
    j["settings"].erase("underlays");
    for (const auto& u : p.underlays) {
        Json item = {{"file", u.file}, {"relative", u.relative}, {"metres", u.metres}, {"base", u.base}, {"at", u.at},
                     {"angle", u.angle}, {"shown", u.shown}, {"hidden", u.hidden}};
        if (u.level) item["level"] = *u.level;
        j["settings"]["underlays"].push_back(std::move(item));
    }
    // Só quando há o que lembrar: projetos sem vento não ganham o campo.
    if (p.wind != actions::WindSettings{} || j["settings"].contains("wind"))
        j["settings"]["wind"] = {{"v0", p.wind.v0}, {"s1", p.wind.s1}, {"category", p.wind.category},
                                 {"s3", p.wind.s3}, {"drag", p.wind.drag}, {"influence", p.wind.influence},
                                 {"facade", p.wind.facade}, {"directions", p.wind.directions}};
    if (p.wind.shed != actions::ShedSettings{})
        j["settings"]["wind"]["shed"] = {{"on", p.wind.shed.on}, {"openings", kOpeningNames[static_cast<int>(p.wind.shed.openings)]}, {"face", p.wind.shed.face},
                                         {"ratio", p.wind.shed.ratio}, {"internal", p.wind.shed.given}, {"peaks", p.wind.shed.peaks}};
    if (p.wind.shed.below != 0) j["settings"]["wind"]["shed"]["below"] = p.wind.shed.below;
    for (const auto& q : p.wind.shed.gates) j["settings"]["wind"]["shed"]["gates"].push_back({{"wall", q.wall}, {"from", q.from}, {"to", q.to}, {"height", q.height}});
    if (p.purchase != concrete::Purchase{} || j["settings"].contains("purchase")) {
        Json materials = Json::array(), steel = Json::array();
        for (const auto& [name, price] : p.purchase.materials) materials.push_back({{"name", name}, {"price", price}});
        for (const auto& [key, price] : p.purchase.steel)
            steel.push_back({{"diameter", key.first / 1e4}, {"grade", key.second}, {"price", price}});
        Json work = Json::array(), steelWork = Json::array();
        for (const auto& [name, price] : p.purchase.work) work.push_back({{"name", name}, {"price", price}});
        for (const auto& [key, price] : p.purchase.steelWork)
            steelWork.push_back({{"diameter", key.first / 1e4}, {"grade", key.second}, {"price", price}});
        j["settings"]["purchase"] = {{"stock", p.purchase.stock}, {"useful", p.purchase.useful},
                                     {"materials", materials}, {"steel", steel}, {"region", p.purchase.region},
                                     {"work", work}, {"steelWork", steelWork}, {"wallType", p.purchase.wallType},
                                     {"typedWalls", p.purchase.typedWalls}};
        if (p.purchase.profileStock != concrete::Purchase{}.profileStock) j["settings"]["purchase"]["profileStock"] = p.purchase.profileStock;
    }
    Json nodes = Json::array(), elements = Json::array();
    for (const auto& [id, n] : p.model.nodes()) {
        Json item = previous(p.source, "nodes", id);
        item["id"] = id;
        item["x"] = n.x;
        item["y"] = n.y;
        item["z"] = n.depth;
        nodes.push_back(item);
    }
    for (const auto& [id, e] : p.model.elements()) {
        Json item = previous(p.source, "elements", id);
        item["id"] = id;
        item["type"] = "beam_eb";
        item["nodes"] = {e.start, e.end};
        item["material"] = e.material;
        item["section"] = e.section;
        item["releaseStart"] = e.releaseStart;
        item["releaseEnd"] = e.releaseEnd;
        item["springStart"] = e.springStart;
        item["springEnd"] = e.springEnd;
        if (e.roll != 0) item["roll"] = e.roll;
        else item.erase("roll");
        if (e.group) item["group"] = e.group;
        else item.erase("group");
        writeMore(item, e.moreGroups);
        if (e.follow) item["follow"] = true;
        else item.erase("follow");
        if (e.steel == metal::Rules{}) item.erase("steel");
        else item["steel"] = {{"lx", e.steel.lx}, {"ly", e.steel.ly}, {"lb", e.steel.lb}, {"net", e.steel.net}, {"centred", e.steel.centred}, {"tie", e.steel.tie}};
        if (e.steel.sheeted) item["steel"]["sheeted"] = true;
        if (const auto& c = e.steel.composite; c != metal::Composite{})
            item["steel"]["composite"] = {{"on", c.on}, {"stud", c.stud}, {"studs", c.studs}, {"deck", c.deck}, {"pitch", c.pitch}, {"alongDeck", c.alongDeck}, {"shored", c.shored}, {"camber", c.camber}};
        elements.push_back(item);
    }
    Json materials = Json::array(), sections = Json::array();
    for (const auto& [id, m] : p.model.materials()) {
        Json item = previous(p.source, "materials", id);
        item["id"] = id;
        item["name"] = m.name;
        item["e"] = m.e;
        item["unit"] = m.unit;
        item["strengthTension"] = m.strengthTension;
        item["strengthCompression"] = m.strengthCompression;
        item["unitWeight"] = m.unitWeight;
        if (m.poisson > 0) item["poisson"] = m.poisson;
        else item.erase("poisson");
        materials.push_back(item);
    }
    for (const auto& [id, s] : p.model.sections()) {
        Json item = previous(p.source, "sections", id);
        item["id"] = id;
        item["name"] = s.name;
        item["area"] = s.area;
        item["inertia"] = s.inertia;
        item["areaUnit"] = s.areaUnit;
        item["inertiaUnit"] = s.inertiaUnit;
        item["shape"] = s.shape;
        item["dimensions"] = s.dimensions;
        item["dimensionUnit"] = s.dimensionUnit;
        for (const auto& [name, value] : {std::pair{"inertiaWeak", s.inertiaWeak}, std::pair{"torsion", s.torsion}}) {
            if (value > 0) item[name] = value;
            else item.erase(name);
        }
        sections.push_back(item);
    }
    Json supports = Json::array(), hinges = Json::array(), loads = Json::array();
    for (const auto& [node, s] : p.model.supports()) {
        Json item{{"node", node}, {"ux", s.ux}, {"uy", s.uy}, {"rz", s.rz}};
        if (s.outOfPlane()) item["ud"] = s.ud, item["rx"] = s.rx, item["rv"] = s.rv;
        if (const auto it = p.model.chosenFacings().find(node); it != p.model.chosenFacings().end())
            item["facing"] = kFacingNames[static_cast<int>(it->second)];
        supports.push_back(item);
    }
    for (int node : p.model.hinges()) hinges.push_back(node);
    for (const auto& [id, l] : p.model.loads()) {
        Json item = previous(p.source, "loads", id);
        item["id"] = id;
        item["type"] = kLoadNames[static_cast<int>(l.type)];
        item["value"] = l.value;
        item["direction"] = kDirectionNames[static_cast<int>(l.direction)];
        if (l.valueEnd) item["valueEnd"] = *l.valueEnd;
        else item.erase("valueEnd");
        item["offset"] = l.offset;
        if (l.axis != model::MomentAxis::Front) item["axis"] = kAxisNames[static_cast<int>(l.axis)];
        else item.erase("axis");
        if (l.action != model::Action::Permanent) item["action"] = kActionNames[static_cast<int>(l.action)];
        else item.erase("action");
        if (l.origin != model::LoadOrigin::User) item["origin"] = kOriginNames[static_cast<int>(l.origin)];
        else item.erase("origin");
        if (l.origin == model::LoadOrigin::Wall && !l.wall.name.empty())
            item["wall"] = {{"name", l.wall.name}, {"height", l.wall.height}, {"openings", l.wall.openings}};
        else item.erase("wall");
        item["node"] = l.node;
        Json segments = Json::array();
        for (const auto& s : l.segments) segments.push_back({{"element", s.element}, {"a", s.a}, {"b", s.b}});
        item["segments"] = segments;
        loads.push_back(item);
    }
    j["supports"] = supports;
    j["hinges"] = hinges;
    j["loads"] = loads;
    j["materials"] = materials;
    j["sections"] = sections;
    j["nodes"] = nodes;
    j["elements"] = elements;
    Json details = Json::array();
    for (const auto& [id, d] : p.model.details())
        details.push_back({{"id", id}, {"elements", d.elements}, {"fck", d.params.fck}, {"fyk", d.params.fyk},
                           {"fywk", d.params.fywk}, {"cover", d.params.cover}, {"gammaF", d.params.gammaF},
                           {"gammaC", d.params.gammaC}, {"gammaS", d.params.gammaS},
                           {"aggregate", d.params.aggregate}, {"phiBottom", d.params.phiBottom},
                           {"phiTop", d.params.phiTop}, {"phiStirrup", d.params.phiStirrup},
                           {"straightBars", d.params.straightBars},
                           {"uniformStirrups", d.params.uniformStirrups},
                           {"effectiveFlange", d.params.effectiveFlange},
                           {"flangeBars", d.params.flangeBars}, {"crackLimit", d.params.crackLimit},
                           {"camber", d.params.camber}, {"doubleSteel", d.params.doubleSteel}});
    for (auto& item : details) {
        const auto& d = p.model.details().at(item.at("id").get<int>());
        // Só o que saiu do padrão: assim uma versão anterior continua abrindo o arquivo.
        const concrete::Params usual;
        if (d.params.mixed != usual.mixed) item["mixed"] = d.params.mixed;
        if (d.params.slabFlange) item["slabFlange"] = true;
        if (d.params.phiBottom2 > 0) item["phiBottom2"] = d.params.phiBottom2;
        if (d.params.phiTop2 > 0) item["phiTop2"] = d.params.phiTop2;
        if (d.params.vibrator != usual.vibrator) item["vibrator"] = d.params.vibrator;
        if (d.params.drop != 0) item["drop"] = d.params.drop;
        if (d.alignB) item["alignB"] = d.alignB;
        if (d.alignH) item["alignH"] = d.alignH;
        if (!d.column) continue;
        item["column"] = true;
        item["barsB"] = d.barsB;
        item["barsH"] = d.barsH;
    }
    j["details"] = details;
    j.erase("groups");
    for (const auto& [id, name] : p.model.groups()) j["groups"].push_back({{"id", id}, {"name", name}});
    j.erase("floorTypes");
    for (const auto& [id, t] : p.model.floorTypes())
        j["floorTypes"].push_back({{"id", id}, {"name", t.name}, {"levels", t.levels}, {"sameSteel", t.sameSteel}});
    // Sem isto, lajes excluídas voltariam do arquivo lido.
    j.erase("slabs");
    if (!p.model.slabs().empty()) {
        Json floors = Json::array();
        for (const auto& [id, s] : p.model.slabs()) {
            floors.push_back({{"id", id}, {"nodes", s.corners}, {"material", s.material},
                              {"thickness", s.thickness}, {"finishes", s.finishes}, {"live", s.live},
                              {"cover", s.cover}, {"psi2", s.psi2}, {"phi", s.phi}, {"group", s.group}});
            writeMore(floors.back(), s.moreGroups);
            if (s.freeform()) floors.back()["outline"] = s.outline;
            if (!s.openings.empty()) floors.back()["openings"] = s.openings;
            if (s.edgeLoad > 0) floors.back()["edgeLoad"] = s.edgeLoad;
            if (s.way) floors.back()["oneWay"] = s.way;
            if (s.ribbed()) {
                floors.back()["kind"] = s.kind == model::SlabKind::Joist ? "joist" : "ribbed";
                floors.back()["ribs"] = {{"width", s.ribs.width}, {"spacing", s.ribs.spacing}, {"topping", s.ribs.topping}, {"way", s.ribs.way},
                                         {"filler", s.ribs.filler}, {"solid", s.ribs.solid}, {"camber", s.ribs.camber}, {"continuous", s.ribs.continuous}, {"truss", s.ribs.truss}};
            }
        }
        j["slabs"] = floors;
    }
    j.erase("stairs");
    for (const auto& [id, t] : p.model.stairs()) {
        j["stairs"].push_back({{"id", id}, {"node", t.node}, {"dx", t.dx}, {"dy", t.dy}, {"direction", t.direction},
                               {"shape", static_cast<int>(t.shape)}, {"left", t.left}, {"rise", t.rise},
                               {"risers1", t.risers1}, {"risers2", t.risers2}, {"tread", t.tread}, {"start", t.start},
                               {"end", t.end}, {"width1", t.width1}, {"width2", t.width2}, {"landing", t.landing},
                               {"gap", t.gap}, {"carrier", t.carrier}, {"ground", t.ground}, {"material", t.material},
                               {"thickness", t.thickness}, {"finishes", t.finishes}, {"live", t.live}, {"cover", t.cover},
                               {"psi2", t.psi2}, {"phi", t.phi}, {"group", t.group}});
        writeMore(j["stairs"].back(), t.moreGroups);
    }
    j.erase("elevators");
    for (const auto& [id, e] : p.model.elevators()) {
        j["elevators"].push_back({{"id", id}, {"nodes", e.corners}, {"height", e.height}, {"machine", e.machine},
                                  {"suspended", e.suspended}, {"capacity", e.capacity}, {"impact", e.impact},
                                  {"bearing", e.bearing}, {"group", e.group}});
        writeMore(j["elevators"].back(), e.moreGroups);
    }
    j.erase("connections");
    for (const auto& [id, original] : p.model.joints()) {
        static constexpr const char* kinds[] = {"cleats", "tab", "endPlate", "base", "splice", "gusset", "purlin", "truss", "bearing", "girt", "portal", "cap", "fin"};
        auto joint = original;
        Json data = Json::object();
        for (const auto& field : joints::everyField(joint)) std::visit([&](const auto* at) { data[field.key] = *at; }, field.at);
        j["connections"].push_back({{"id", id}, {"kind", kinds[static_cast<int>(joint.kind)]}, {"node", joint.node}, {"bar", joint.bar}, {"data", data}});
    }
    j.erase("works");
    for (const auto& [id, original] : p.model.works()) {
        auto w = original;
        static constexpr const char* kinds[] = {"wall", "tank", "corbel"};
        Json data = Json::object();
        for (const auto& field : works::fieldsOf(w)) std::visit([&](const auto* at) { data[field.key] = *at; }, field.at);
        j["works"].push_back({{"id", id}, {"kind", kinds[w.data.index()]}, {"node", w.node}, {"dx", w.dx}, {"dy", w.dy}, {"dz", w.dz}, {"direction", w.direction},
                              {"material", w.material}, {"cover", w.cover}, {"toBuilding", w.toBuilding}, {"data", std::move(data)}});
    }
    j.erase("footings");
    for (const auto& [id, f] : p.model.footings()) {
        Json item = {{"id", id}, {"node", f.node}, {"material", f.material}, {"a", f.a}, {"b", f.b},
                     {"h", f.h}, {"depth", f.depth}, {"soil", f.soil}, {"soilWeight", f.soilWeight},
                     {"friction", f.friction}, {"cover", f.cover}, {"phi", f.phi}, {"group", f.group},
                     {"subgrade", f.subgrade}};
        if (f.kind != model::FootingKind::Isolated)
            item.update({{"kind", static_cast<int>(f.kind)}, {"partner", f.partner}, {"gap", f.gap}, {"atLimit", f.atLimit},
                         {"shift", f.shift}, {"beamWidth", f.beamWidth}, {"beamHeight", f.beamHeight}, {"piles", f.piles},
                         {"pileDiameter", f.pileDiameter}, {"pileLoad", f.pileLoad}, {"pileSpacing", f.pileSpacing},
                         {"pileEmbed", f.pileEmbed}, {"pileMargin", f.pileMargin}, {"turned", f.turned}});
        if (f.sloped) item["sloped"] = true;
        writeMore(item, f.moreGroups);
        if (f.elastic()) item.update({{"others", f.others}, {"shiftY", f.shiftY}, {"added", f.added}});
        j["footings"].push_back(std::move(item));
    }
    return j.dump(2) + "\n";
}

Project load(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) throw std::runtime_error("Não foi possível abrir o arquivo.");
    return fromJson({std::istreambuf_iterator<char>(in), {}});
}

void save(const std::filesystem::path& file, const Project& p) {
    // Grava ao lado e renomeia, para não destruir o arquivo se algo falhar.
    auto temp = file;
    temp += ".tmp";
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        out << toJson(p);
        out.flush();
        if (!out) throw std::runtime_error("Não foi possível gravar o arquivo.");
    }
    std::error_code error;
    std::filesystem::rename(temp, file, error);
    if (error) throw std::runtime_error("Não foi possível substituir o arquivo: " + error.message());
}
}
