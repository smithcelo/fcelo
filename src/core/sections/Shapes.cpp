#include "core/sections/Shapes.h"

#include <cmath>
#include <numbers>

namespace viga::sections {
const std::vector<Shape>& shapes() {
    static const std::vector<Shape> all = {
        {"custom", "Personalizada (A e I digitados)", {}},
        {"rectangle", "Retangular", {"Base b", "Altura h"}},
        {"square", "Quadrada", {"Lado a"}},
        {"circle", "Circular", {"Diâmetro D"}},
        {"circular_tube", "Tubo circular", {"Diâmetro externo D", "Espessura t"}},
        {"rectangular_tube", "Tubo retangular", {"Base b", "Altura h", "Espessura t"}},
        {"i", "Perfil I", {"Altura h", "Largura da mesa bf", "Espessura da alma tw", "Espessura da mesa tf"}},
        {"h", "Perfil H", {"Altura h", "Largura da mesa bf", "Espessura da alma tw", "Espessura da mesa tf"}},
        {"u", "Perfil U (alma vertical)", {"Altura h", "Largura da mesa bf", "Espessura da alma tw", "Espessura da mesa tf"}},
        {"l", "Perfil L (cantoneira)", {"Aba vertical h", "Aba horizontal b", "Espessura t"}},
    };
    return all;
}

const Shape* findShape(const std::string& id) {
    for (const auto& s : shapes())
        if (id == s.id) return &s;
    return nullptr;
}

std::optional<Properties> compute(const std::string& id, const std::vector<double>& d, std::string* error) {
    const auto fail = [error](const char* why) -> std::optional<Properties> {
        if (error) *error = why;
        return std::nullopt;
    };
    const Shape* shape = findShape(id);
    if (!shape || id == "custom") return fail("Tipo de seção sem cálculo automático.");
    if (d.size() != shape->dimensions.size()) return fail("Preencha todas as medidas.");
    for (double v : d)
        if (!std::isfinite(v) || v <= 0) return fail("Todas as medidas devem ser maiores que zero.");

    constexpr double pi = std::numbers::pi;
    const auto cube = [](double v) { return v * v * v; };
    if (id == "rectangle") return Properties{d[0] * d[1], d[0] * cube(d[1]) / 12, d[1] / 2, d[1] / 2};
    if (id == "square") return Properties{d[0] * d[0], d[0] * cube(d[0]) / 12, d[0] / 2, d[0] / 2};
    if (id == "circle") return Properties{pi * d[0] * d[0] / 4, pi * d[0] * cube(d[0]) / 64, d[0] / 2, d[0] / 2};
    if (id == "circular_tube") {
        const double D = d[0], di = D - 2 * d[1];
        if (di <= 0) return fail("A espessura deve ser menor que metade do diâmetro.");
        return Properties{pi * (D * D - di * di) / 4, pi * (D * cube(D) - di * cube(di)) / 64, D / 2, D / 2};
    }
    if (id == "rectangular_tube") {
        const double b = d[0], h = d[1], bi = b - 2 * d[2], hi = h - 2 * d[2];
        if (bi <= 0 || hi <= 0) return fail("A espessura é grande demais para o tubo.");
        return Properties{b * h - bi * hi, (b * cube(h) - bi * cube(hi)) / 12, h / 2, h / 2};
    }
    if (id == "i" || id == "h" || id == "u") {
        // Sobre o eixo horizontal, o U tem as mesmas expressões do I.
        const double h = d[0], bf = d[1], tw = d[2], tf = d[3], web = h - 2 * tf;
        if (web <= 0) return fail("As duas mesas não cabem na altura.");
        if (tw >= bf) return fail("A alma deve ser mais fina que a largura da mesa.");
        return Properties{2 * bf * tf + web * tw, (bf * cube(h) - (bf - tw) * cube(web)) / 12, h / 2, h / 2};
    }
    // Cantoneira: momentos em relação à base e depois ao centro de gravidade.
    const double h = d[0], b = d[1], t = d[2];
    if (t >= h || t >= b) return fail("A espessura deve ser menor que as duas abas.");
    const double area = t * h + (b - t) * t;
    const double first = t * h * h / 2 + (b - t) * t * t / 2;
    const double second = t * cube(h) / 3 + (b - t) * cube(t) / 3;
    return Properties{area, second - first * first / area, h - first / area, first / area};
}
}
