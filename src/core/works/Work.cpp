#include "core/works/Work.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>

namespace viga::model {
namespace {
struct Range {
    double value, least, most;
    const char* error;
};
std::string outside(std::initializer_list<Range> all) {
    for (const auto& r : all)
        if (!(r.value >= r.least - 1e-9 && r.value <= r.most + 1e-9)) return r.error;
    return {};
}
std::string bars(double phi) { return phi == 0 || (phi >= 0.0063 - 1e-9 && phi <= 0.025 + 1e-9) ? "" : "Bitola inválida."; }

std::string check(const RetainingWall& w, double cover) {
    auto out = outside({{w.length, 0.5, 1000, "O comprimento do muro deve ficar entre 50 cm e 1.000 m."},
                        {w.height, 0.5, 12, "A altura do muro deve ficar entre 50 cm e 12 m."},
                        {w.top, 0.10, 2, "A espessura do muro no topo deve ficar entre 10 cm e 2 m."},
                        {w.bottom, w.top, 3, "A espessura no pé do muro não pode ser menor que a do topo."},
                        {w.base, 0.15, 2, "A espessura da base deve ficar entre 15 cm e 2 m."},
                        {w.toe, 0, 10, "A ponta da base deve ficar entre 0 e 10 m."},
                        {w.heel, 0, 15, "O talão da base deve ficar entre 0 e 15 m."},
                        {w.toe + w.heel, 0.2, 25, "A base precisa passar da parede: informe a ponta ou o talão."},
                        {w.height - w.base, 0.3, 12, "A base é alta demais para a altura do muro."},
                        {w.drop, 0, std::max(0.0, w.height - w.base - 0.2), "A terra precisa passar da base."},
                        {w.keyDepth, 0, 3, "O dente deve ter até 3 m."},
                        {w.soil, 5e3, 30e3, "O peso da terra deve ficar entre 5 e 30 kN/m³."},
                        {w.friction, 5, 50, "O ângulo de atrito do aterro deve ficar entre 5° e 50°."},
                        {w.cohesion, 0, 1e6, "A coesão não pode ser negativa."},
                        {w.slope, 0, w.friction, "A inclinação do terreno não pode passar do ângulo de atrito."},
                        {w.wallFriction, 0, w.friction, "O atrito com a parede não pode passar do atrito da terra."},
                        {w.surcharge, 0, 1e6, "A sobrecarga não pode ser negativa."},
                        {w.line, 0, 1e7, "A carga no topo não pode ser negativa."},
                        {w.water, 0, w.height - w.drop, "A água não pode passar da terra."},
                        {w.saturated, 12e3, 30e3, "O peso da terra encharcada deve ficar entre 12 e 30 kN/m³."},
                        {w.baseFriction, 5, 50, "O ângulo de atrito sob a base deve ficar entre 5° e 50°."},
                        {w.baseCohesion, 0, 1e6, "A coesão não pode ser negativa."},
                        {w.interface, 0.1, 1, "A fração do atrito na base deve ficar entre 0,1 e 1."},
                        {w.adhesion, 0, 1, "A fração da coesão deve ficar entre 0 e 1."},
                        {w.passive, 0, 1, "A fração do passivo deve ficar entre 0 e 1."},
                        {w.front, 0, w.height, "A terra na frente não pode passar do muro."},
                        {w.frontSoil, 5e3, 30e3, "O peso da terra deve ficar entre 5 e 30 kN/m³."},
                        {w.bearing, 10e3, 5e6, "Informe a tensão admissível do solo."},
                        {w.safetyOver, 1, 5, "Os coeficientes de segurança devem ficar entre 1 e 5."},
                        {w.safetySlide, 1, 5, "Os coeficientes de segurança devem ficar entre 1 e 5."},
                        {w.crack, 0, 0.001, "A abertura de fissura deve ficar entre 0 e 1 mm."},
                        {static_cast<double>(w.pressure), 0, 2, "Escolha o tipo de empuxo."}});
    if (out.empty() && w.keyDepth > 0) out = outside({{w.keyWidth, 0.15, w.toe + w.bottom + w.heel, "O dente deve ter pelo menos 15 cm de largura e caber na base."}});
    if (out.empty() && w.keyDepth > 0 && (w.toe + w.bottom / 2 - w.keyWidth / 2 < -1e-9 || w.keyWidth / 2 > w.bottom / 2 + w.heel + 1e-9)) out = "O dente não cabe sob a parede.";
    if (out.empty() && w.pressure == 1 && w.slope > 0 && w.friction + w.wallFriction <= 0) out = "Ângulos inválidos.";
    if (out.empty() && w.cohesion > 0 && w.slope > 0) out = "Com terreno inclinado, a coesão do aterro não é considerada: deixe-a em zero.";
    if (out.empty()) out = outside({{cover, 0.015, std::min(w.top, w.base) / 2 - 0.005, "O cobrimento não cabe na espessura."}});
    return out.empty() ? bars(w.phi) : out;
}

std::string check(const Tank& t, double cover) {
    auto out = outside({{t.lx, 0.5, 20, "O comprimento interno do reservatório deve ficar entre 50 cm e 20 m."},
                        {t.ly, 0.5, 20, "A largura interna do reservatório deve ficar entre 50 cm e 20 m."},
                        {t.height, 0.4, 8, "A altura interna do reservatório deve ficar entre 40 cm e 8 m."},
                        {t.water, 0.1, t.height, "O nível da água não pode passar da altura interna."},
                        {static_cast<double>(t.cells), 1, 2, "São uma ou duas células."},
                        {t.wall, 0.12, 1, "As paredes devem ter de 12 cm a 1 m."},
                        {t.bottom, 0.12, 1.5, "O fundo deve ter de 12 cm a 1,5 m."},
                        {t.covered ? t.lid : 0.1, 0.07, 0.5, "A tampa deve ter de 7 a 50 cm."},
                        {t.covered ? t.hatch : 0, 0, std::min(1.2, std::min(t.lx, t.ly) / 3), "A abertura da tampa deve ter até 1,20 m e um terço do menor lado."},
                        {t.wind, 0, 1e4, "A pressão do vento deve ficar entre 0 e 10 kN/m²."},
                        {t.finishes, 0, 1e5, "As cargas não podem ser negativas."},
                        {t.live, 0, 1e5, "As cargas não podem ser negativas."},
                        {static_cast<double>(t.place), 0, 2, "Escolha onde fica o reservatório."},
                        {t.crack, 0.00005, 0.0004, "A abertura de fissura deve ficar entre 0,05 e 0,4 mm."}});
    if (out.empty() && t.place > 0) {
        const double outer = t.height + t.bottom + (t.covered ? t.lid : 0);
        out = outside({{t.subgrade, 0, 1e9, "O kv não pode ser negativo."}, {t.bearing, 10e3, 5e6, "Informe a tensão admissível do solo."},
                       {t.groundwater, 0, outer, "O lençol não pode passar do topo do reservatório."},
                       {t.place == 2 ? t.buried : 0, 0, outer, "A terra em volta não pode passar do topo do reservatório."},
                       {t.friction, 5, 50, "O ângulo de atrito deve ficar entre 5° e 50°."},
                       {t.soil, 5e3, 30e3, "O peso da terra deve ficar entre 5 e 30 kN/m³."}, {t.surcharge, 0, 1e6, "A sobrecarga não pode ser negativa."}});
    }
    if (out.empty()) out = outside({{cover, 0.015, std::min(t.wall, t.bottom) / 2 - 0.01, "O cobrimento não cabe na espessura."}});
    return out.empty() ? bars(t.phi) : out;
}

std::string check(const Corbel& c, double cover) {
    auto out = outside({{c.width, 0.12, 2, "A largura do consolo deve ficar entre 12 cm e 2 m."},
                        {c.column, 0.12, 3, "O lado do pilar deve ficar entre 12 cm e 3 m."},
                        {c.reach, 0.10, 2, "O comprimento do consolo deve ficar entre 10 cm e 2 m."},
                        {c.height, 0.15, 3, "A altura do consolo deve ficar entre 15 cm e 3 m."},
                        {c.edge, 0.05, c.height, "A altura na ponta não pode passar da altura no pilar."},
                        {c.distance, 0.01, c.reach, "A força tem de cair sobre o consolo."},
                        {c.plate, 0.03, 2 * std::min(c.distance, c.reach - c.distance) + 1e-6, "O apoio passa da face do pilar ou da ponta do consolo."},
                        {c.plateWidth, 0.03, c.width, "O apoio é mais largo que o consolo."},
                        {c.dead, 0, 1e8, "As cargas não podem ser negativas."}, {c.live, 0, 1e8, "As cargas não podem ser negativas."},
                        {c.dead + c.live, 1, 1e8, "Informe a carga do consolo."}, {c.horizontal, 0, 1e8, "A força horizontal não pode ser negativa."},
                        {static_cast<double>(c.joint), 0, 2, "Escolha a ligação com o pilar."},
                        {c.gammaN, 1, 2, "γn deve ficar entre 1 e 2."}});
    if (out.empty()) out = outside({{cover, 0.01, std::min(c.width, c.edge) / 2 - 0.01, "O cobrimento não cabe no consolo."}});
    return out.empty() ? bars(c.phi) : out;
}
}

std::string workName(const Work& w) {
    static constexpr const char* names[] = {"MA", "RES", "CON"};
    return names[w.data.index()] + std::to_string(w.id);
}

std::string workError(const Work& w) {
    if (w.direction < 0 || w.direction > 3) return "Sentido inválido.";
    for (double v : {w.dx, w.dy, w.dz})
        if (!std::isfinite(v) || std::abs(v) > 1e4) return "Posição inválida.";
    return std::visit([&](const auto& data) { return check(data, w.cover); }, w.data);
}
}
