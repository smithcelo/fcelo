#pragma once
#include "core/model/StructuralModel.h"

#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

// Geometria das lajes, detecção dos vãos fechados por vigas e a passagem das
// cargas para as vigas pelas charneiras plásticas (NBR 6118, 14.7.6.1).
namespace viga::slabs {

// Retângulo em planta: x e y são os eixos horizontais da tela; z, a cota.
struct Rect {
    double x0 = 0, x1 = 0, y0 = 0, y1 = 0, z = 0;
    double lx() const { return x1 - x0; }
    double ly() const { return y1 - y0; }
};

// Lados: 0 = y menor, 1 = x maior, 2 = y maior, 3 = x menor.
inline constexpr const char* kEdgeNames[] = {"y menor", "x maior", "y maior", "x menor"};

// Retângulo pelos quatro nós; vazio se não forem cantos de um retângulo nivelado
// com os lados paralelos aos eixos.
std::optional<Rect> rectangle(const model::StructuralModel& m, const std::array<model::NodeId, 4>& corners);
// Barras que cobrem um lado; vazio se ele não estiver todo coberto.
std::vector<model::ElementId> edgeBars(const model::StructuralModel& m, const Rect& r, int edge);
// Barra horizontal na cota z, como intervalo ao longo de x ou de y; e uma linha a cobrir.
struct Line {
    model::ElementId id = 0;
    bool alongX = true;
    double at = 0, from = 0, to = 0;  // coordenada fixa e trecho
};
struct Side {
    bool alongX = true;
    double at = 0, from = 0, to = 0;
};
std::vector<Line> linesAt(const model::StructuralModel& m, double z);
Side side(const Rect& r, int edge);
// Motivo que impede a laje de entrar no cálculo; vazio se estiver certa.
std::string check(const model::StructuralModel& m, const model::Slab& slab);
// Lado com outra laje do outro lado da viga: tratado como engastado.
std::array<bool, 4> continuity(const model::StructuralModel& m, const model::Slab& slab);

// Cantos de cada vão fechado por vigas e ainda sem laje. Com barras ou nós
// escolhidos, só os vãos deles; o térreo (vãos com todos os cantos apoiados)
// fica de fora. Vãos por onde passa uma escada ou um poço de elevador continuam na
// lista: quem cria lajes é que os pula.
std::vector<std::array<model::NodeId, 4>> bays(const model::StructuralModel& m,
                                               const std::set<model::ElementId>& elements = {},
                                               const std::set<model::NodeId>& nodes = {});

// Carga por área (N/m²): peso próprio (se pedido), revestimento e sobrecarga.
double selfLoad(const model::StructuralModel& m, const model::Slab& slab);
double totalLoad(const model::StructuralModel& m, const model::Slab& slab, bool selfWeight);

// Largura da faixa de laje que descarrega no ponto t do lado (charneiras: 45°
// entre apoios iguais, 60° a partir do lado engastado).
double tributary(const Rect& r, const std::array<bool, 4>& continuous, int edge, double t);

// Nós de cada piso ligados por lajes, para o diafragma rígido. Lajes vizinhas (com
// pelo menos dois nós em comum) formam um só.
std::vector<std::vector<model::NodeId>> diaphragms(const model::StructuralModel& m);

// O modelo com as cargas das lajes aplicadas nas vigas, sem as lajes.
struct Loaded {
    model::StructuralModel model;
    double total = 0;        // N levados às vigas
    double selfWeight = 0;   // dos quais, peso próprio das lajes
    std::vector<std::string> errors;
    std::map<int, int> origin;  // carga acidental criada -> laje
};
Loaded loaded(const model::StructuralModel& m, bool selfWeight);
}
