#include "core/works/Fields.h"

namespace viga::works {
namespace {
const std::string kSize = "Medidas", kEarth = "Terra", kWater = "Água no terreno", kSoil = "Solo de apoio", kLoad = "Cargas", kSteel = "Concreto e aço", kPlace = "Onde fica";
Field bars(double& phi) {
    return {"phi", &phi, kSteel, "Bitola principal", "mm", 1000, 1, {}, "0 = o programa escolhe a mais leve que atende."};
}
}

std::vector<Field> fieldsOf(model::RetainingWall& w) {
    return {
        {"length", &w.length, kSize, "Comprimento do muro", "m", 1, 2, {}, "Só para as quantidades: o cálculo é por metro."},
        {"height", &w.height, kSize, "Altura total, com a base", "m", 1, 2, {}, "Do fundo da base ao topo do muro."},
        {"top", &w.top, kSize, "Espessura no topo", "cm", 100, 0, {}, ""},
        {"bottom", &w.bottom, kSize, "Espessura no pé", "cm", 100, 0, {}, ""},
        {"frontBatter", &w.frontBatter, kSize, "Face da frente inclinada", "", 1, 0, {}, "Desmarcado, quem inclina é a face da terra, e a da frente fica no prumo."},
        {"base", &w.base, kSize, "Espessura da base", "cm", 100, 0, {}, ""},
        {"toe", &w.toe, kSize, "Ponta (para a frente)", "m", 1, 2, {}, "Quanto a base passa da parede para o lado livre."},
        {"heel", &w.heel, kSize, "Talão (sob a terra)", "m", 1, 2, {}, "Quanto a base entra debaixo da terra. O peso dessa terra segura o muro."},
        {"keyWidth", &w.keyWidth, kSize, "Dente: largura", "cm", 100, 0, {}, "Dente embaixo da parede, contra o deslizamento."},
        {"keyDepth", &w.keyDepth, kSize, "Dente: profundidade", "cm", 100, 0, {}, "0 = sem dente."},
        {"drop", &w.drop, kSize, "Muro acima da terra", "cm", 100, 0, {}, ""},
        {"soil", &w.soil, kEarth, "Peso da terra", "kN/m³", 1e-3, 1, {}, ""},
        {"friction", &w.friction, kEarth, "Ângulo de atrito", "°", 1, 1, {}, ""},
        {"cohesion", &w.cohesion, kEarth, "Coesão", "kPa", 1e-3, 1, {}, "Aterro costuma ser calculado sem coesão."},
        {"slope", &w.slope, kEarth, "Inclinação do terreno", "°", 1, 1, {}, ""},
        {"pressure", &w.pressure, kEarth, "Empuxo", "", 1, 0, {"Ativo, Rankine", "Ativo, Coulomb", "Em repouso"}, "Em repouso quando o muro não pode ceder, como o de um subsolo travado."},
        {"wallFriction", &w.wallFriction, kEarth, "Atrito terra-muro (Coulomb)", "°", 1, 1, {}, ""},
        {"surcharge", &w.surcharge, kEarth, "Sobrecarga no terreno", "kPa", 1e-3, 1, {}, ""},
        {"surchargeStays", &w.surchargeStays, kEarth, "Sobrecarga permanente", "", 1, 0, {}, "Marcada, ela também pesa sempre sobre o talão. Desmarcada, o programa testa com e sem esse peso."},
        {"line", &w.line, kEarth, "Carga no topo do muro", "kN/m", 1e-3, 1, {}, ""},
        {"water", &w.water, kWater, "Altura da água atrás", "m", 1, 2, {}, "Do fundo da base. 0 = muro drenado."},
        {"saturated", &w.saturated, kWater, "Peso da terra encharcada", "kN/m³", 1e-3, 1, {}, ""},
        {"uplift", &w.uplift, kWater, "Água empurra a base para cima", "", 1, 0, {}, ""},
        {"baseFriction", &w.baseFriction, kSoil, "Ângulo de atrito sob a base", "°", 1, 1, {}, ""},
        {"baseCohesion", &w.baseCohesion, kSoil, "Coesão sob a base", "kPa", 1e-3, 1, {}, ""},
        {"interface", &w.interface, kSoil, "Fração do atrito na base", "", 1, 2, {}, "Usual: 2/3 do ângulo. 1 = o ângulo inteiro."},
        {"adhesion", &w.adhesion, kSoil, "Fração da coesão na base", "", 1, 2, {}, ""},
        {"front", &w.front, kSoil, "Terra na frente", "m", 1, 2, {}, "Do fundo da base."},
        {"passive", &w.passive, kSoil, "Fração do empuxo passivo", "", 1, 2, {}, "Só conte com a terra da frente se ninguém for cavar ali."},
        {"frontSoil", &w.frontSoil, kSoil, "Peso da terra na frente", "kN/m³", 1e-3, 1, {}, ""},
        {"bearing", &w.bearing, kSoil, "Tensão admissível", "kPa", 1e-3, 0, {}, "Da sondagem."},
        {"safetyOver", &w.safetyOver, kSoil, "Segurança ao tombamento", "", 1, 2, {}, "Confira o valor na NBR 11682 para o seu caso."},
        {"safetySlide", &w.safetySlide, kSoil, "Segurança ao deslizamento", "", 1, 2, {}, "Confira o valor na NBR 11682 para o seu caso."},
        {"crack", &w.crack, kSteel, "Fissura máxima", "mm", 1000, 2, {}, "0 = não verificar."},
        bars(w.phi)};
}

std::vector<Field> fieldsOf(model::Tank& t) {
    return {
        {"place", &t.place, kPlace, "Tipo", "", 1, 0, {"Elevado, sobre pilares", "Apoiado no solo", "Enterrado"}, ""},
        {"cells", &t.cells, kPlace, "Células", "", 1, 0, {"", "Uma", "Duas, lado a lado em X"}, ""},
        {"middlePillars", &t.middlePillars, kPlace, "Pilares também no meio", "", 1, 0, {}, "Com duas células, há pilares sob a parede que as separa."},
        {"lx", &t.lx, kSize, "Comprimento interno da célula, X", "m", 1, 2, {}, ""},
        {"ly", &t.ly, kSize, "Largura interna, Y", "m", 1, 2, {}, ""},
        {"height", &t.height, kSize, "Altura interna", "m", 1, 2, {}, ""},
        {"water", &t.water, kSize, "Altura da água", "m", 1, 2, {}, "Use a altura até o extravasor, ou até a tampa se ele puder entupir."},
        {"wall", &t.wall, kSize, "Paredes", "cm", 100, 0, {}, ""},
        {"bottom", &t.bottom, kSize, "Fundo", "cm", 100, 0, {}, ""},
        {"covered", &t.covered, kSize, "Com tampa", "", 1, 0, {}, ""},
        {"lid", &t.lid, kSize, "Tampa", "cm", 100, 0, {}, ""},
        {"lidJoined", &t.lidJoined, kSize, "Tampa concretada junto", "", 1, 0, {}, "Marcada, ela fica engastada nas paredes. Desmarcada, só apoiada."},
        {"hatch", &t.hatch, kSize, "Abertura de visita na tampa", "cm", 100, 0, {}, "Quadrada, uma por célula, com barras de reforço em volta. 0 = sem abertura."},
        {"finishes", &t.finishes, kLoad, "Revestimento, tampa e fundo", "kN/m²", 1e-3, 2, {}, ""},
        {"live", &t.live, kLoad, "Sobrecarga na tampa", "kN/m²", 1e-3, 2, {}, ""},
        {"wind", &t.wind, kLoad, "Vento (pressão × coeficiente)", "kN/m²", 1e-3, 2, {}, "Só no elevado: a força vai para os pilares, nos dois sentidos de X e de Y. A pressão sai da janela do vento; para caixa baixa, coeficiente perto de 1,3."},
        {"buried", &t.buried, kEarth, "Altura de terra em volta", "m", 1, 2, {}, "Do fundo da laje de baixo. Só nos enterrados."},
        {"soil", &t.soil, kEarth, "Peso da terra", "kN/m³", 1e-3, 1, {}, ""},
        {"friction", &t.friction, kEarth, "Ângulo de atrito", "°", 1, 1, {}, ""},
        {"surcharge", &t.surcharge, kEarth, "Sobrecarga no terreno", "kPa", 1e-3, 1, {}, ""},
        {"groundwater", &t.groundwater, kEarth, "Altura do lençol", "m", 1, 2, {}, "Do fundo da laje de baixo. Empurra as paredes e levanta o reservatório vazio."},
        {"bearing", &t.bearing, kSoil, "Tensão admissível", "kPa", 1e-3, 0, {}, ""},
        {"subgrade", &t.subgrade, kSoil, "Coeficiente do solo kv", "MN/m³", 1e-6, 1, {}, "0 = 120 vezes a tensão admissível."},
        {"crack", &t.crack, kSteel, "Fissura máxima", "mm", 1000, 2, {}, "Quanto menor, menos chance de vazar e mais aço."},
        bars(t.phi)};
}

std::vector<Field> fieldsOf(model::Corbel& c) {
    return {
        {"width", &c.width, kSize, "Largura do consolo", "cm", 100, 0, {}, ""},
        {"column", &c.column, kSize, "Lado do pilar no sentido dele", "cm", 100, 0, {}, "Usado para a ancoragem dentro do pilar."},
        {"reach", &c.reach, kSize, "Comprimento", "cm", 100, 0, {}, "Da face do pilar à ponta."},
        {"height", &c.height, kSize, "Altura junto ao pilar", "cm", 100, 0, {}, ""},
        {"edge", &c.edge, kSize, "Altura na ponta", "cm", 100, 0, {}, ""},
        {"distance", &c.distance, kLoad, "Da face do pilar à força", "cm", 100, 1, {}, ""},
        {"plate", &c.plate, kLoad, "Apoio, no comprimento", "cm", 100, 1, {}, ""},
        {"plateWidth", &c.plateWidth, kLoad, "Apoio, na largura", "cm", 100, 1, {}, ""},
        {"dead", &c.dead, kLoad, "Carga permanente", "kN", 1e-3, 1, {}, "Valor característico."},
        {"live", &c.live, kLoad, "Carga acidental", "kN", 1e-3, 1, {}, "Valor característico."},
        {"share", &c.share, kLoad, "Força horizontal = 20% da vertical", "", 1, 0, {}, "Para apoio de elastômero e sem valor de projeto. Desmarque para digitar a força."},
        {"horizontal", &c.horizontal, kLoad, "Força horizontal, para fora", "kN", 1e-3, 1, {}, "Valor característico, só com a caixa acima desmarcada."},
        {"hung", &c.hung, kLoad, "Carga pendurada", "", 1, 0, {}, "Quando a viga chega de lado ou por baixo, em vez de se apoiar em cima."},
        {"joint", &c.joint, kSteel, "Ligação com o pilar", "", 1, 0, {"Concretado junto", "Junta áspera", "Junta lisa"}, ""},
        {"gammaN", &c.gammaN, kSteel, "γn", "", 1, 2, {}, "Aumenta as cargas por ser peça de ruptura frágil. Confira na NBR 9062."},
        bars(c.phi)};
}

std::vector<Field> fieldsOf(model::Work& w) {
    return std::visit([](auto& data) { return fieldsOf(data); }, w.data);
}
}
