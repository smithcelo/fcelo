#include "core/joints/Joint.h"

#include "core/joints/Parts.h"

#include <cmath>

namespace viga::model {
std::string jointName(const Joint& j) { return "LG" + std::to_string(j.id); }

std::string jointError(const Joint& j) {
    const auto inside = [](int v, std::size_t n) { return v >= 0 && v < static_cast<int>(n); };
    if (!inside(static_cast<int>(j.kind), kJointKinds)) return "Tipo de ligação desconhecido.";
    if (!inside(j.grade, joints::boltGrades().size()) || !inside(j.size, joints::boltSizes().size()) || !inside(j.steel, joints::plateSteels().size()) ||
        !inside(j.anchorSteel, joints::anchorSteels().size()) || !inside(j.anchorSize, joints::anchorSizes().size()) || !inside(j.electrode, 2))
        return "Material ou bitola fora da lista.";
    if (j.rows < 1 || j.rows > 14 || j.columns < 1 || j.columns > 2 || j.middle < 0 || j.middle > 8 || j.webRows < 2 || j.webRows > 14) return "Número de parafusos fora do que o programa aceita.";
    if (j.anchors < 2 || j.anchors > 12 || j.anchors % 2) return "Use de 2 a 12 chumbadores, em número par.";
    for (double v : {j.pitch, j.edge, j.gauge, j.plate, j.leg, j.offset, j.weld, j.webWeld, j.webPlate, j.embedment, j.fck, j.blockX, j.blockY})
        if (!(v > 0) || !std::isfinite(v)) return "As medidas precisam ser maiores que zero.";
    for (double v : {j.width, j.height, j.stiffener, j.doubler, j.lug})
        if (!(v >= 0) || !std::isfinite(v)) return "As medidas não podem ser negativas.";
    if (j.plate > 0.15 || j.pitch > 0.4 || j.edge > 0.2 || j.gauge > 0.6 || j.leg > 0.3 || j.width > 3 || j.height > 3 || j.weld > 0.03 || j.webWeld > 0.03 || j.embedment > 4 || j.blockX > 10 || j.blockY > 10 ||
        j.stiffener > 0.1 || j.doubler > 0.05 || j.offset > 0.3 || j.webPlate > 0.05 || j.lug > 0.6)
        return "Uma das medidas está grande demais: confira as unidades.";
    if (j.fck < 15e6 || j.fck > 90e6) return "O fck do bloco deve ficar entre 15 e 90 MPa.";
    return {};
}
}
