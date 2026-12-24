#pragma once
#include "core/model/StructuralModel.h"
#include "core/slabs/Slabs.h"

#include <optional>
#include <string>
#include <vector>

// Geometria das escadas e dos poços de elevador, e a passagem das cargas para as vigas.
//
// Escada: cada lance é uma faixa de laje armada numa direção, biapoiada, com o vão em
// planta. Reta: uma faixa de viga a viga. Em U: duas faixas, cada uma com a sua metade do
// patamar, que se apoia na viga do lado oposto. Em L: a faixa principal segue pelo patamar
// até a viga dele; o outro lance se apoia no patamar e descarrega nele.
namespace viga::stairs {

// Folga aceita entre a posição calculada da escada e o eixo da viga (m).
inline constexpr double kFit = 0.02;

struct Pressure {
    double dead = 0, live = 0;  // N/m² em planta, ou N/m numa reação
    double total() const { return dead + live; }
};

// Trecho de uma faixa, de baixo para cima.
struct Part {
    double length = 0;          // em planta
    double z0 = 0, z1 = 0;      // cota do piso no começo e no fim
    bool flight = false;        // com degraus
    bool landing = false;
    Pressure load;              // já com o que o outro lance descarrega no patamar
};

struct Strip {
    std::string name;           // "1º lance", "2º lance" ou "Escada"
    double width = 0;
    std::vector<Part> parts;    // geometria completa, de viga a viga (ou à borda do patamar)
    // Apoios: linha em planta e cota. Sobre o patamar da outra faixa ou no solo não há viga.
    slabs::Side from, to;
    double zFrom = 0, zTo = 0;
    bool fromLanding = false, toLanding = false, fromGround = false;
    bool carries = false;       // na L, recebe o outro lance no patamar
    // Para os momentos: na faixa apoiada no patamar, o vão vai até a borda oposta dele, com
    // metade da carga do patamar (que conta inteira na principal: ele trabalha nas duas
    // direções). Ajustado por elementos finitos de placa em onze formatos (testes Stairs).
    std::vector<Part> statical() const;
    double span() const;
};

// Retângulo em planta, para desenhar e para achar o que está em cima ou embaixo.
struct Panel {
    double x0 = 0, x1 = 0, y0 = 0, y1 = 0;
    double z0 = 0, z1 = 0;      // cotas do piso no começo e no fim da subida
    int direction = -1;         // sentido da subida (0 a 3); -1 = plano
    int treads = 0;
};

struct Layout {
    std::string error;          // impede o cálculo; vazio se estiver certa
    double z0 = 0, zLanding = 0, z1 = 0;
    double riser = 0, angle = 0;
    std::vector<Strip> strips;
    std::vector<Panel> panels;
    int carrier = -1;           // na L, a faixa que recebe a outra
};
// supports = false só monta a geometria, sem procurar as vigas.
Layout layout(const model::StructuralModel& m, const model::Stair& stair, bool selfWeight, bool supports = true);

// Vigas sob uma linha de apoio; vazio se ela não estiver toda coberta.
std::vector<model::ElementId> beamsUnder(const model::StructuralModel& m, const slabs::Side& side, double z);
// Lajes que tampam a passagem da escada ou o poço.
std::vector<int> slabsOver(const model::StructuralModel& m, const model::Stair& stair);
std::vector<int> slabsOver(const model::StructuralModel& m, const model::Elevator& elevator);

// Faixa biapoiada com carga por trechos, por metro de largura.
struct Beam {
    double length = 0, a = 0, b = 0;   // vão e reações
    std::vector<double> x, moment;     // ao longo do vão
    double most = 0, at = 0;           // maior momento e posição
};
Beam solve(const std::vector<Part>& parts, double dead, double live);  // fatores das cargas
// Reações por metro nos dois apoios. Na faixa apoiada no patamar, com o apoio no meio dele, que
// é o que mais se aproxima da placa. Na viga do patamar da L, 15% a mais: a placa torce e
// leva para lá até 16% mais que a faixa.
inline constexpr double kLandingShare = 1.15;
std::pair<Pressure, Pressure> reactions(const Strip& strip);

// Motivo que impede o poço de entrar no cálculo; vazio se estiver certo.
std::string check(const model::StructuralModel& m, const model::Elevator& elevator);
double shaftBottom(const model::StructuralModel& m, const model::Elevator& elevator);

// Escada ajustada a um vão livre entre vigas: side é o lado da partida (como nas lajes);
// z0 e z1, as cotas de saída e de chegada. O nó de referência é um canto do vão embaixo.
struct Bay {
    slabs::Rect rect;
    double z0 = 0, z1 = 0;
};
std::optional<std::string> fit(const model::StructuralModel& m, const Bay& bay, int side, model::Stair& stair);
// Vãos fechados por vigas, sem laje nem escada, com outro piso de vigas embaixo.
std::vector<Bay> bays(const model::StructuralModel& m);

// Cria a viga em que o patamar se apoia, de pilar a pilar, com a seção e o material da
// viga de chegada. Devolve o motivo se não der (por exemplo, sem pilar nos dois lados).
std::optional<std::string> addLandingBeam(model::StructuralModel& m, const model::Stair& stair,
                                          model::ElementId* created = nullptr);
// O patamar precisa de uma viga que ainda não existe.
bool needsLandingBeam(const model::StructuralModel& m, const model::Stair& stair);

// Cargas de lajes, escadas e elevadores levadas às vigas, numa cópia do modelo.
struct Floors {
    model::StructuralModel model;
    std::vector<std::string> errors;
    double slabs = 0, slabWeight = 0;
    double stairs = 0, stairWeight = 0, stairGround = 0;  // N; ground: direto no solo
    double elevators = 0;
    std::map<int, int> slabOf;  // carga acidental vinda de laje -> laje
    int meshed = 0;             // lajes por malha
};
bool any(const model::StructuralModel& m);  // há laje, escada ou elevador
Floors pour(const model::StructuralModel& m, bool selfWeight, const slabs::MeshOptions& mesh = {});
}
