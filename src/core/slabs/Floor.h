#pragma once
#include "core/slabs/Plate.h"
#include "core/slabs/Slabs.h"

#include <map>
#include <memory>
#include <string>
#include <vector>

// Um piso inteiro por malha: as lajes são placas contínuas (elementos de Plate.h) ligadas às
// vigas, que cedem com a rigidez delas à flexão e à torção; os pilares seguram o piso na
// vertical e resistem ao giro com 4EI/ℓ. Serve para lajes de qualquer contorno com lados
// paralelos a X e Y, com bordas livres e aberturas. Só entram as cargas das lajes: a laje não
// ajuda a viga a levar as cargas lançadas nela, a favor da segurança.
namespace viga::slabs {

// Lado de uma laje apoiado numa linha de vigas (que pode passar por dentro dela).
struct SlabSupport {
    bool alongX = true;
    double at = 0, from = 0, to = 0;
    int before = 0, after = 0;    // laje antes e depois da linha (no sentido de y ou de x); 0 = nenhuma
    bool continuous() const { return before && after; }
};

// Os carregamentos de cada resultado de FloorSolution.
enum FloorCase { kDead = 0, kLive = 1, kQuasi = 2, kFloorCases = 3 };

struct FloorSolution {
    std::string error;                  // impede o cálculo
    double z = 0;
    std::vector<double> xs, ys;         // linhas da malha
    std::vector<int> owner;             // laje de cada elemento (0 = nenhuma), linha a linha em x
    int nx() const { return static_cast<int>(xs.size()) - 1; }
    int ny() const { return static_cast<int>(ys.size()) - 1; }
    // Força para baixo (N) que cada elemento entrega aos nós dele sobre vigas ou pilares.
    struct Given {
        int node = 0;                   // j · (nx + 1) + i
        int corner = 0;                 // canto do elemento que fica nesse nó: 0 (-,-), 1 (+,-), 2 (+,+), 3 (-,+)
        std::array<double, kFloorCases> force{};
    };
    std::map<int, std::vector<Given>> given;  // por laje
    std::vector<SlabSupport> supports;
    std::vector<int> pillars;           // nós da malha com pilar e sem viga: laje direto no pilar
    // O que a laje entrega a cada um deles, na mesma ordem: força para baixo e força × excentricidade
    // em X e em Y, por carregamento, e o acidental de cada laje, se separado.
    struct Pillar {
        int grid = 0;
        model::NodeId node = 0;
        std::array<std::array<double, 3>, kFloorCases> given{};
        std::vector<std::array<double, 3>> live;
    };
    std::vector<Pillar> columns;
    // Laje neste ponto da planta; 0 fora delas.
    int slabAt(double x, double y) const;
    // Deslocamentos nos nós (w, w,x, w,y) por carregamento; o último é o quase permanente com as
    // vigas indeformáveis, para a flecha só da laje.
    std::vector<std::array<std::array<double, 3>, kFloorCases + 1>> moved;
    std::map<int, double> rigidity;           // por laje: a maior das duas direções
    std::map<int, PlateStiffness> stiffness;  // por laje
    // As cargas do piso no pórtico, sem número: permanentes e acidentais. origin: laje de cada
    // acidental, se separadas por laje; senão, 0.
    std::vector<model::Load> loads;
    std::vector<int> origin;
    double total = 0;                   // N
};

// Resolve o piso da cota z. O resultado fica guardado enquanto nada do piso mudar.
std::shared_ptr<const FloorSolution> solveFloor(const model::StructuralModel& m, double z, bool selfWeight,
                                                const MeshOptions& mesh);

// Flecha e momentos de uma laje nos nós da malha. O carregamento 0 é dead·permanente +
// live·acidental; o 1, o quase permanente (com rigid, sobre vigas indeformáveis).
PlateField fieldOf(const FloorSolution& floor, int slab, double dead, double live, bool rigid);
}
