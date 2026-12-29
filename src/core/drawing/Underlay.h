#pragma once
#include "core/drawing/Plan.h"

#include <cmath>
#include <optional>
#include <set>
#include <string>

// Como uma planta em DXF foi colocada no projeto. O desenho em si fica no arquivo dele.
namespace viga::drawing {
struct Underlay {
    std::string file;      // caminho completo (UTF-8)
    std::string relative;  // a partir da pasta do projeto, para quando a pasta muda de lugar
    std::optional<double> level;  // cota do piso (m); vazio: acompanha o piso em que se trabalha
    double metres = 1;     // metros por unidade do desenho
    PlanPoint base{};      // ponto do desenho, nas unidades dele...
    PlanPoint at{};        // ...que cai neste ponto do projeto (m)
    double angle = 0;      // giro (rad)
    bool shown = true;
    std::set<std::string> hidden;  // camadas escondidas
    bool operator==(const Underlay&) const = default;

    PlanPoint toProject(PlanPoint p) const {
        const double x = (p[0] - base[0]) * metres, y = (p[1] - base[1]) * metres, c = std::cos(angle), s = std::sin(angle);
        return {at[0] + c * x - s * y, at[1] + s * x + c * y};
    }
    PlanPoint toDrawing(PlanPoint q) const {
        const double x = q[0] - at[0], y = q[1] - at[1], c = std::cos(angle), s = std::sin(angle);
        return {base[0] + (c * x + s * y) / metres, base[1] + (-s * x + c * y) / metres};
    }
    // Acerta a escala para que a distância entre dois pontos do projeto passe a ser real; o
    // primeiro fica no lugar.
    void calibrate(PlanPoint a, PlanPoint b, double real) {
        const PlanPoint fixed = toDrawing(a);
        const double now = std::hypot(b[0] - a[0], b[1] - a[1]);
        if (!(now > 0) || !(real > 0)) return;
        metres *= real / now;
        base = fixed, at = a;
    }
    void moveTo(PlanPoint from, PlanPoint to) { at = {at[0] + to[0] - from[0], at[1] + to[1] - from[1]}; }
    void turn(PlanPoint around, double by) {
        base = toDrawing(around), at = around;
        angle = std::remainder(angle + by, 2 * 3.14159265358979323846);
    }
};
}
