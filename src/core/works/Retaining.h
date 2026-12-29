#pragma once
#include "core/works/WorkDesign.h"

#include <vector>

// Estabilidade do muro de arrimo, à parte das armaduras. Por metro de muro; valores característicos.
namespace viga::works {

struct Contact {                       // tensão no solo ao longo da base
    double left = 0, right = 0, length = 0;  // na ponta, na outra extremidade do trecho comprimido, e o trecho
    double at(double x) const { return x < 0 || x > length || !(length > 0) ? 0 : left + (right - left) * x / length; }
};
// Resultante n a uma distância x da ponta, numa base de largura b que não puxa o solo.
Contact contactOf(double n, double x, double b);

struct Balance {
    bool surchargeOnHeel = false;
    double weight = 0, moment = 0;     // verticais e o momento delas em relação à ponta
    double lifted = 0;                 // empuxo da água sob a base
    double push = 0, over = 0;         // horizontais e o momento que tomba, com o da água sob a base
    double resisting = 0;              // atrito, coesão e passivo
    double normal() const { return weight - lifted; }
    double slide() const { return push > 0 ? resisting / push : 1e9; }
    double turn() const { return over > 0 ? moment / over : 1e9; }
    double resultant() const { return normal() > 0 ? (moment - over) / normal() : -1; }
    Contact contact;
};
struct Section {                       // esforços característicos num corte
    double m = 0, v = 0;
};
struct Stability {
    std::vector<Balance> cases;
    Section stem;                      // no pé da parede
};
Stability stabilityOf(const model::RetainingWall& w, double concreteWeight);
// Os da ponta (tração embaixo) e do talão (tração em cima) com pesos e empuxos multiplicados.
struct Slabs {
    Section toe, heel;
};
Slabs slabsOf(const model::RetainingWall& w, double concreteWeight, bool surchargeOnHeel, double weights, double pushes);
// Na parede, a y do topo da base.
Section stemAt(const model::RetainingWall& w, double y);
double thicknessAt(const model::RetainingWall& w, double y);
}
