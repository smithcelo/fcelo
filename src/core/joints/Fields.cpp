#include "core/joints/Fields.h"

#include "core/joints/Parts.h"

#include <algorithm>

namespace viga::joints {
namespace {
using model::JointKind;
const std::string kBolts = "Parafusos", kPlates = "Chapas", kWelds = "Solda", kColumn = "Reforço do pilar", kAnchors = "Chumbadores", kBlock = "Bloco e força horizontal", kForce = "Esforço";

template <class T>
std::vector<std::string> names(const std::vector<T>& list) {
    std::vector<std::string> out;
    for (const auto& item : list) out.emplace_back(item.name);
    return out;
}
struct Entry {
    unsigned kinds;
    works::Field field;
};
constexpr unsigned of(JointKind k) { return 1u << static_cast<unsigned>(k); }
constexpr unsigned kC = of(JointKind::Cleats), kT = of(JointKind::Tab), kE = of(JointKind::EndPlate), kB = of(JointKind::Base), kS = of(JointKind::Splice), kG = of(JointKind::Gusset), kP = of(JointKind::Purlin), kW = of(JointKind::Truss), kA = of(JointKind::Seat), kQ = of(JointKind::Girt), kO = of(JointKind::Portal), kU = of(JointKind::Cap), kF = of(JointKind::Fin), kAll = (1u << model::kJointKinds) - 1;

std::vector<Entry> entries(model::Joint& j) {
    const auto kind = j.kind;
    const bool splice = kind == JointKind::Splice, gusset = kind == JointKind::Gusset, base = kind == JointKind::Base, end = kind == JointKind::EndPlate, girt = kind == JointKind::Girt, purlin = kind == JointKind::Purlin || kind == JointKind::Fin || girt, portal = kind == JointKind::Portal, cap = kind == JointKind::Cap, rest = kind == JointKind::Seat;
    const std::string plate = kind == JointKind::Cleats ? "Espessura da cantoneira" : base || rest ? "Espessura da placa" : splice ? "Espessura da chapa da mesa" : gusset ? "Espessura do gusset" : purlin ? "Espessura do suporte" : cap ? "Espessura das duas chapas" : "Espessura da chapa";
    return {
        {kC | kT | kE | kS | kG | kP | kQ | kO | kU | kF, {"grade", &j.grade, kBolts, "Tipo", "", 1, 0, names(boltGrades()), "Resistência com a rosca no plano de corte."}},
        {kC | kT | kE | kS | kG | kP | kQ | kO | kU | kF, {"size", &j.size, kBolts, "Diâmetro", "", 1, 0, names(boltSizes()), "Furo padrão, 1,5 mm maior."}},
        {kC | kT | kS | kG | kP | kQ | kF, {"rows", &j.rows, kBolts, splice ? "Fileiras na mesa, de cada lado" : gusset ? "Mínimo por barra" : "Fileiras na altura", "", 1, 0, {}, gusset ? "Cada barra leva os parafusos que o esforço dela pede, e pelo menos estes." : ""}},
        {kC | kT | kP | kQ | kF, {"columns", &j.columns, kBolts, girt ? "Colunas por longarina" : purlin ? "Colunas por terça" : "Colunas", "", 1, 0, {}, "1 ou 2."}},
        {kE, {"extended", &j.extended, kBolts, "Chapa passa das mesas, com parafusos dos dois lados delas", "", 1, 0, {}, "Desmarcado: a chapa acaba na altura da viga e só há parafusos por dentro das mesas."}},
        {kE, {"middle", &j.middle, kBolts, "Fileiras no meio da alma", "", 1, 0, {}, "Só para o cortante."}},
        {kS, {"webRows", &j.webRows, kBolts, "Fileiras na alma", "", 1, 0, {}, ""}},
        {kC | kT | kS | kG | kP | kQ | kF, {"pitch", &j.pitch, kBolts, "Entre parafusos", "mm", 1000, 1, {}, purlin ? "Pelo menos dois diâmetros de chapa livre entre os furos." : "Pelo menos 2,7 diâmetros; o usual é 3."}},
        {kE | kS | kO, {"gauge", &j.gauge, kBolts, "Entre as duas colunas, através da alma", "mm", 1000, 1, {}, ""}},
        {kE, {"offset", &j.offset, kBolts, "Do parafuso à face da mesa", "mm", 1000, 1, {}, "Perto alivia a chapa; precisa caber a chave."}},
        {kC | kT | kE | kS | kG | kP | kQ | kO | kU | kF, {"edge", &j.edge, kBolts, "Do parafuso à borda", "mm", 1000, 1, {}, purlin ? "Até a ponta da barra e até a borda do suporte." : ""}},
        {kAll & ~kW, {"steel", &j.steel, kPlates, "Aço das chapas", "", 1, 0, names(plateSteels()), ""}},
        {kAll & ~kW, {"plate", &j.plate, kPlates, plate, "mm", 1000, 1, {}, ""}},
        {kC, {"leg", &j.leg, kPlates, "Aba da cantoneira", "mm", 1000, 1, {}, "Abas iguais."}},
        {kE | kB | kS | kG | kP | kA | kQ | kO | kU, {"width", &j.width, kPlates, rest || cap ? "Placa, atravessada ao banzo" : purlin ? "Largura do suporte, ao longo da barra" : base ? "Placa, na largura do perfil" : gusset ? "Comprimento soldado, pelo menos" : "Largura da chapa", "mm", 1000, 1, {}, gusset ? "0 = o que o desenho da chapa pede." : "0 = o programa ajusta ao perfil e aos parafusos."}},
        {kB | kA | kU, {"height", &j.height, kPlates, rest || cap ? "Placa, ao longo do banzo" : "Placa, na altura do perfil", "mm", 1000, 1, {}, "0 = o programa ajusta ao perfil e aos chumbadores."}},
        {kS, {"webPlate", &j.webPlate, kPlates, "Espessura das chapas da alma", "mm", 1000, 1, {}, "Uma de cada lado."}},
        {kQ, {"webPlate", &j.webPlate, kPlates, "Espessura da chapa no pilar", "mm", 1000, 1, {}, "Chumbada na face de fora do pilar."}},
        {kQ, {"offset", &j.offset, kPlates, "Folga entre a longarina e a chapa do pilar", "mm", 1000, 1, {}, "30 mm deixam lugar para a porca do chumbador; mais nos pilares mais rasos da parede, para alinhar por fora."}},
        {kT | kE | kB | kG | kP | kW | kA | kQ | kO | kU | kF, {"electrode", &j.electrode, kWelds, "Eletrodo", "", 1, 0, {"E60 (415 MPa)", "E70 (485 MPa)"}, ""}},
        {kT | kE | kB | kG | kP | kW | kA | kQ | kO | kU | kF, {"weld", &j.weld, kWelds, end || base ? "Filete das mesas, perna" : "Filete, perna", "mm", 1000, 1, {}, kind == JointKind::Truss ? "Na borda das duas mesas do banzo. Até a espessura da chapa." : rest ? "Do banzo na placa, nos dois lados dele." : "Dos dois lados da chapa."}},
        {kW, {"width", &j.width, kWelds, "Filete ao longo de cada borda da barra", "mm", 1000, 1, {}, "Dentro do banzo, dos dois lados e nas duas mesas. 0 = só na borda do banzo."}},
        {kW, {"offset", &j.offset, "Posição das barras", "Folga entre as barras, na borda do banzo", "mm", 1000, 1, {}, "Se elas se cruzariam ali, o programa afasta uma da outra e conta a excentricidade."}},
        {kW, {"minimum", &j.minimum, kForce, "Pelo menos metade da resistência da barra", "", 1, 0, {}, "Mínimo da norma para barras de treliça."}},
        {kE | kB | kU, {"webWeld", &j.webWeld, kWelds, "Filete da alma, perna", "mm", 1000, 1, {}, ""}},
        {kE, {"groove", &j.groove, kWelds, "Mesas com penetração total", "", 1, 0, {}, "No lugar do filete. É a saída para mesas grossas."}},
        {kE, {"stiffener", &j.stiffener, kColumn, "Enrijecedor na altura das mesas", "mm", 1000, 1, {}, "Espessura; dois por mesa da viga. 0 = sem."}},
        {kE, {"doubler", &j.doubler, kColumn, "Chapa de reforço da alma", "mm", 1000, 1, {}, "Espessura. 0 = sem."}},
        {kB | kA, {"outside", &j.outside, kAnchors, rest ? "Dos dois lados do banzo" : "Fora das mesas (base engastada)", "", 1, 0, {}, rest ? "Desmarcado: em linha com ele, um atrás da ponta e outro por dentro do U. É o que cabe em pilar estreito." : "Desmarcado: dentro das mesas, para base rotulada."}},
        {kB | kA | kQ, {"anchors", &j.anchors, kAnchors, "Quantidade", "", 1, 0, {}, girt ? "2 ou 4: metade acima e metade abaixo do suporte." : rest ? "2 ou 4; em linha com o banzo, 2." : "Metade de cada lado. Com 2 por dentro, ficam no eixo, um de cada lado da alma."}},
        {kB | kA | kQ, {"anchorSteel", &j.anchorSteel, kAnchors, "Aço", "", 1, 0, names(anchorSteels()), ""}},
        {kB | kA | kQ, {"anchorSize", &j.anchorSize, kAnchors, "Diâmetro", "", 1, 0, names(anchorSizes()), ""}},
        {kB | kA, {"offset", &j.offset, kAnchors, "Do chumbador à face da mesa", "mm", 1000, 1, {}, ""}},
        {kQ, {"leg", &j.leg, kAnchors, "Entre chumbadores, na largura", "mm", 1000, 1, {}, "Só com 4."}},
        {kB | kA | kQ, {"gauge", &j.gauge, kAnchors, girt ? "Entre chumbadores, na altura do pilar" : rest ? "Entre chumbadores, ao longo do banzo" : "Entre chumbadores, na largura", "mm", 1000, 1, {}, ""}},
        {kB | kA, {"edge", &j.edge, kAnchors, "Do chumbador à borda da placa", "mm", 1000, 1, {}, ""}},
        {kB | kA | kQ, {"embedment", &j.embedment, kAnchors, "Comprimento embutido", "mm", 1000, 0, {}, girt ? "Com uma chapinha na ponta de dentro." : "Com uma chapinha na ponta de baixo."}},
        {kB | kA | kQ, {"fck", &j.fck, kBlock, girt ? "fck do pilar" : "fck do bloco", "MPa", 1e-6, 0, {}, ""}},
        {kB | kA, {"blockX", &j.blockX, kBlock, rest ? "Topo do pilar, atravessado ao banzo" : "Topo do bloco, na largura do perfil", "cm", 100, 0, {}, "O bloco ou pedestal em volta da placa."}},
        {kB | kA, {"blockY", &j.blockY, kBlock, rest ? "Topo do pilar, ao longo do banzo" : "Topo do bloco, na altura do perfil", "cm", 100, 0, {}, ""}},
        {kB | kA | kQ, {"blockSteel", &j.blockSteel, kBlock, girt ? "A armadura do pilar leva o arrancamento" : "A armadura do bloco leva o arrancamento e a borda", "", 1, 0, {}, "Dispensa o cone e a borda do concreto; o programa diz quanto aço é preciso e aperta os estribos do topo do pilar."}},
        {kB, {"lug", &j.lug, kBlock, "Barra de cisalhamento, altura", "mm", 1000, 0, {}, "Chapa soldada por baixo da placa, que entra no bloco. 0 = sem."}},
        {kB | kA, {"anchorShear", &j.anchorShear, kBlock, "Chumbadores levam a força horizontal", "", 1, 0, {}, "Pede arruelas soldadas na placa. Confere também a borda do concreto."}},
        {kO | kU, {"offset", &j.offset, kBolts, portal ? "Do parafuso à barra mais próxima" : "Do parafuso ao banzo ou à face do pilar", "mm", 1000, 1, {}, "Perto alivia a chapa; precisa caber a chave."}},
        {kF, {"offset", &j.offset, kPlates, "Da alma do pilar à ponta da terça", "mm", 1000, 1, {}, "O usual é 10 mm."}},
        {kP, {"seat", &j.seat, kPlates, "Terça sentada na mesa da viga", "", 1, 0, {}, "A carga para baixo passa direto para a viga, e a alma da terça é verificada ao esmagamento. Desmarcado: a terça fica suspensa nos parafusos."}},
        {kP, {"offset", &j.offset, kPlates, "Folga entre a terça e a viga", "mm", 1000, 1, {}, "Só com a terça suspensa. O usual é 10 mm."}},
        {kC | kT | kE | kS, {"minimum", &j.minimum, kForce, "Força de cálculo de pelo menos 45 kN", "", 1, 0, {}, "Mínimo da norma para ligações, menos em terças, travessas e tirantes."}},
    };
}
}

std::vector<works::Field> everyField(model::Joint& j) {
    std::vector<works::Field> out;
    for (auto& e : entries(j))
        if (std::none_of(out.begin(), out.end(), [&](const auto& f) { return f.key == e.field.key; })) out.push_back(std::move(e.field));
    return out;
}
std::vector<works::Field> fieldsOf(model::Joint& j) {
    std::vector<works::Field> out;
    for (auto& e : entries(j))
        if (e.kinds & of(j.kind)) out.push_back(std::move(e.field));
    return out;
}
}
