#pragma once
#include "core/sizing/Sizing.h"
#include "persistence/ProjectSerializer.h"

#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <string>
#include <vector>

// Estudo de custo do prédio inteiro. Trabalha numa cópia do projeto: a cada troca de seções,
// espessuras ou concreto, recalcula a estrutura toda e refaz todas as verificações; só vale a
// solução que atende e custa menos. Unidades SI.
namespace viga::ui {

struct StudySettings {
    sizing::Prices prices;     // concreto: preço do C25
    double filler = 300;       // R$/m³ do enchimento das treliçadas (valor de partida)
    double classStep = 20;     // R$/m³ a mais a cada 5 MPa
    bool beams = true, columns = true, slabs = true, footings = true;
    bool keepBeamWidth = true, keepColumnWidth = false;
    bool stepColumns = true;   // pilares menores nos andares de cima
    bool joists = true;        // altura das lajes treliçadas
    double maxBeam = 0;        // maior altura de viga (m); 0 = até 1 m
    double minSlab = 0.10;     // menor espessura de laje maciça (m)
    int beamTypes = 0, columnTypes = 0;  // no máximo tantas seções diferentes; 0 = livre
    std::vector<int> classes;  // fck a comparar (MPa); vazio = só o do projeto
    double refineSeconds = 180;  // tempo da busca fina, com o prédio recalculado a cada troca
    double concretePrice(double fckMPa) const { return prices.concrete + classStep * (fckMPa - 25) / 5; }
};

struct StudyBill {
    enum Part { Beams, Columns, Slabs, Footings, Stairs, kParts };
    std::array<sizing::Consumption, kParts> use{};
    std::array<std::array<double, 3>, kParts> money{};  // concreto, aço, fôrma (R$)
    double of(int part) const { return money[part][0] + money[part][1] + money[part][2]; }
    double material(int which) const;
    double total() const;
    sizing::Consumption sum() const;
};

struct StudyFailure {
    std::string key, text;
};

struct StudyPoint {
    std::string name;
    StudyBill bill;
    std::vector<StudyFailure> failing;
    double gammaZ = 0, drift = 0;  // maiores; deslocamento do vento / limite
    bool ok() const { return failing.empty(); }
};

struct StudyChange {
    std::string name;
    bool column = false, varied = false;  // varied: antes mudava de seção ao longo da altura
    sizing::Shape before, after;
    // Na solução, a seção muda na cota "above" (m) para "upper"; upper.b = 0: uma só.
    sizing::Shape upper;
    double above = 0;
    bool alters() const {
        return std::abs(before.b - after.b) > 1e-6 || std::abs(before.h - after.h) > 1e-6 || upper.b > 0;
    }
    double costBefore = 0, costAfter = 0;
    double usage = 0;
};

struct StudyResult {
    std::string error;             // não foi possível estudar
    bool stopped = false;          // pelo usuário
    bool local = false;            // a busca fina terminou: nenhuma troca testada melhora
    StudyPoint before, after;
    model::StructuralModel original, model;  // de onde partiu e a solução
    std::vector<StudyChange> changes;        // todas as peças, mudem ou não
    struct Slabs { double before = 0, after = 0; int count = 0; bool joist = false; };
    std::vector<Slabs> slabs;                // por grupo de espessura
    int classBefore = 0, classAfter = 0;     // fck das vigas (MPa)
    struct Class { int fck = 0; StudyPoint point; };
    std::vector<Class> classes;              // cada fck com as suas seções, antes da busca fina
    struct Kinds { int types = 0; double cost = 0; };
    std::vector<Kinds> beamKinds, columnKinds;  // custo das peças com no máximo tantas seções
    struct Scenario { std::string name; double kept = 0, best = 0; int changes = 0; };
    std::vector<Scenario> scenarios;         // preços diferentes: mantendo a solução e escolhendo de novo
    std::vector<double> history;             // custo da melhor solução a cada recálculo do prédio
    int analyses = 0, trials = 0;
    double seconds = 0;
    std::vector<std::string> outside, notes;
    bool improved() const;
};

// progress recebe o que está fazendo e a melhor solução até agora (ou nada); devolve falso para
// parar, e o estudo termina com o que já achou.
using StudyProgress = std::function<bool(const std::string& stage, const StudyPoint* best)>;
StudyResult studyCost(const persistence::Project& project, const StudySettings& settings,
                      const StudyProgress& progress = {});
}
