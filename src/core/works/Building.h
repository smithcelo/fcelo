#pragma once
#include "core/model/StructuralModel.h"
#include "core/works/Work.h"

#include <array>
#include <optional>
#include <string>
#include <vector>

// O que o reservatório elevado e o consolo entregam ao prédio.
namespace viga::works {
struct Delivery {
    model::Point3 at;                // no modelo
    double dead = 0, live = 0;       // N, para baixo; dead inclui own
    double own = 0;                  // peso próprio
    std::array<double, 2> push{}, press{};  // vento para +X e para +Y: horizontal e vertical (para baixo), N
    double arm = 0;                  // m, do ponto até a força, no sentido da peça (consolo)
};
// Vazio se a peça não descarrega no prédio.
std::vector<Delivery> deliveries(const model::StructuralModel& m, const model::Work& w);
// Onde a carga cai no modelo; vazio se não há nada ali.
struct Landing {
    model::NodeId node = 0;
    model::ElementId element = 0;
    double along = 0;
};
std::optional<Landing> landingOf(const model::StructuralModel& m, const model::Work& w, const Delivery& d);
// Por que a peça não descarrega; vazio se está certo ou se não é para descarregar.
std::string landingError(const model::StructuralModel& m, const model::Work& w);

struct Poured {
    double force = 0, weight = 0;    // N, dos quais peso próprio
    std::vector<std::string> errors;
};
bool loadsBuilding(const model::StructuralModel& m);
// Soma as cargas a target, que é uma cópia de m, e tira de lá as peças.
Poured pour(model::StructuralModel& target, const model::StructuralModel& m, bool selfWeight);
}
