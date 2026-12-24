#pragma once
#include "core/model/StructuralModel.h"

#include <set>

// Copiar e colar: o trecho copiado guarda posições e propriedades, não números de
// nós e barras, e é recriado deslocado. Não depende da interface.
namespace viga::model {

struct Fragment {
    struct Vertex {
        Point3 at;
        bool create = false;  // nó selecionado ou ponta de barra copiada
        std::optional<Support> support;
        std::optional<Facing> facing;
        bool hinge = false;
    };
    struct Bar {
        int a = 0, b = 0;  // índices em vertices
        Element properties;
    };
    // Trecho de carga: as pontas no espaço e os valores nelas.
    struct Spread {
        Point3 a, b;
        double first = 0, last = 0;
    };
    struct CopiedLoad {
        Load spec;
        std::vector<Spread> parts;  // carga pontual: um trecho de comprimento zero
    };
    struct Floor {
        std::array<int, 4> corners{};  // índices em vertices
        Slab properties;
    };
    std::vector<Vertex> vertices;
    std::vector<Bar> bars;
    std::vector<CopiedLoad> loads;
    std::vector<Floor> floors;  // lajes com os quatro cantos copiados
    struct Flight {
        int vertex = 0;
        Stair properties;
    };
    std::vector<Flight> stairs;      // escadas com o nó de referência copiado
    struct Shaft {
        std::array<int, 4> corners{};
        Elevator properties;
    };
    std::vector<Shaft> elevators;    // poços com os quatro cantos copiados
    std::vector<concrete::BeamDetail> details;  // elements: índices em bars

    bool empty() const;
    // Ponto de pega: o nó mais baixo e, entre eles, o mais à esquerda e à frente.
    Point3 base() const;
    int supportCount() const;
};

struct Selection {
    std::set<NodeId> nodes;
    std::set<ElementId> elements;
    std::set<int> loads;
    std::set<NodeId> supports;
};

// Barras selecionadas levam suas pontas, rótulas, detalhamento e as cargas que
// estão sobre elas; apoios só vão se estiverem selecionados (ou o nó deles).
Fragment copyFragment(const StructuralModel& m, const Selection& selection);

struct PasteOptions {
    bool loads = true;
    bool supports = true;
};

struct PasteReport {
    std::set<NodeId> nodes;        // criados
    std::set<ElementId> elements;  // criados
    std::set<int> loads;           // criadas
    int supports = 0, mergedNodes = 0, slabs = 0, stairs = 0, elevators = 0;
    int skippedBars = 0, skippedSupports = 0, skippedLoads = 0;
    std::vector<std::string> problems;  // o que não pôde ser colado, e por quê
    bool changed() const { return !nodes.empty() || !elements.empty() || !loads.empty() || supports > 0 || slabs > 0 || stairs > 0 || elevators > 0; }
};

// Cola deslocado de offset (eixos da tela: z é a cota), `copies` vezes, cada uma
// um passo adiante. Nós coincidentes são unidos e barras já existentes não se
// repetem.
PasteReport paste(StructuralModel& m, const Fragment& fragment, Point3 offset, int copies = 1,
                  const PasteOptions& options = {});

}
