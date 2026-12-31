#include "core/sections/Shapes.h"

#include "core/sections/Folded.h"

#include <algorithm>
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
        {"w", "Perfil laminado W ou HP", {"Altura d", "Largura da mesa bf", "Espessura da alma tw", "Espessura da mesa tf", "Raio R"}},
        {"u", "Perfil U (alma vertical)", {"Altura h", "Largura da mesa bf", "Espessura da alma tw", "Espessura da mesa tf"}},
        {"ue", "U enrijecido de chapa dobrada (Ue)", {"Altura h", "Largura da mesa bf", "Enrijecedor D", "Espessura t"}},
        {"ze", "Z enrijecido de chapa dobrada (Ze)", {"Altura h", "Largura da mesa bf", "Enrijecedor D", "Espessura t"}},
        {"cr", "Cartola de chapa dobrada (mesa em cima)", {"Altura h", "Largura da mesa bf", "Aba D", "Espessura t"}},
        {"tf", "Tubo retangular de chapa dobrada", {"Altura h", "Largura b", "Espessura t"}},
        {"ud", "U simples de chapa dobrada", {"Altura h", "Largura da mesa bf", "Espessura t"}},
        {"l", "L (pilar ou cantoneira)", {"Aba vertical h", "Aba horizontal b", "Espessura t"}},
        {"t", "T (mesa em cima)", {"Altura h", "Largura da mesa bf", "Largura da alma bw", "Altura da mesa hf"}},
        {"t_inverted", "T invertido (mesa embaixo)",
         {"Altura h", "Largura da mesa bf", "Largura da alma bw", "Altura da mesa hf"}},
    };
    return all;
}

const Shape* findShape(const std::string& id) {
    for (const auto& s : shapes())
        if (id == s.id) return &s;
    return nullptr;
}

double rectangleTorsion(double a, double b) {
    const double longer = std::max(a, b), shorter = std::min(a, b), r = shorter / longer;
    return longer * shorter * shorter * shorter / 3 * (1 - 0.630 * r * (1 - r * r * r * r / 12));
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
    const auto solid = [&](double b, double h) {
        return Properties{b * h, b * cube(h) / 12, h / 2, h / 2, h * cube(b) / 12, rectangleTorsion(b, h),
                          b, std::min(b, h)};
    };
    if (id == "rectangle") return solid(d[0], d[1]);
    if (id == "square") return solid(d[0], d[0]);
    if (id == "circle") {
        const double I = pi * d[0] * cube(d[0]) / 64;
        return Properties{pi * d[0] * d[0] / 4, I, d[0] / 2, d[0] / 2, I, 2 * I, d[0], d[0] / 2};
    }
    if (id == "circular_tube") {
        const double D = d[0], di = D - 2 * d[1];
        if (di <= 0) return fail("A espessura deve ser menor que metade do diâmetro.");
        const double I = pi * (D * cube(D) - di * cube(di)) / 64;
        return Properties{pi * (D * D - di * di) / 4, I, D / 2, D / 2, I, 2 * I, D, D / 2};
    }
    if (id == "rectangular_tube") {
        const double b = d[0], h = d[1], t = d[2], bi = b - 2 * t, hi = h - 2 * t;
        if (bi <= 0 || hi <= 0) return fail("A espessura é grande demais para o tubo.");
        // Torção de parede fina (Bredt), com a linha média das paredes.
        const double bm = b - t, hm = h - t;
        const double J = 2 * t * bm * bm * hm * hm / (bm + hm);
        return Properties{b * h - bi * hi, (b * cube(h) - bi * cube(hi)) / 12, h / 2, h / 2,
                          (h * cube(b) - hi * cube(bi)) / 12, J, b, J / (2 * bm * hm * t)};
    }
    if (id == "w") {
        const double h = d[0], bf = d[1], tw = d[2], tf = d[3], R = d[4], web = h - 2 * tf;
        if (web <= 2 * R) return fail("As mesas e os raios não cabem na altura.");
        if (tw + 2 * R >= bf) return fail("A alma e os raios não cabem na largura da mesa.");
        // Quatro cantos entre o quadrado e o quarto de círculo: área, centro (do lado encostado) e inércia própria.
        const double corner = (1 - pi / 4) * R * R, quarter = pi * R * R / 4, away = 4 * R / (3 * pi);
        const double centre = (cube(R) / 2 - quarter * (R - away)) / corner;
        const double onSide = R * cube(R) / 3 - (pi / 16 * R * cube(R) - quarter * away * away + quarter * (R - away) * (R - away));
        const double own = onSide - corner * centre * centre;
        const double strong = (bf * cube(h) - (bf - tw) * cube(web)) / 12 + 4 * (own + corner * (web / 2 - centre) * (web / 2 - centre));
        const double weak = (2 * tf * cube(bf) + web * cube(tw)) / 12 + 4 * (own + corner * (tw / 2 + centre) * (tw / 2 + centre));
        // Torção com o encontro arredondado da alma com as mesas (El Darwish e Johnston).
        const double a = -0.042 + 0.2204 * tw / tf + 0.1355 * R / tf - 0.0865 * tw * R / (tf * tf) - 0.0725 * tw * tw / (tf * tf);
        const double D = ((tf + R) * (tf + R) + (R + tw / 4) * tw) / (2 * R + tf);
        const double J = 2 * bf * cube(tf) / 3 + web * cube(tw) / 3 + 2 * a * D * cube(D) - 0.420 * tf * cube(tf);
        return Properties{2 * bf * tf + web * tw + 4 * corner, strong, h / 2, h / 2, weak, J, bf, std::max(tf, tw)};
    }
    if (id == "i" || id == "h" || id == "u") {
        // Sobre o eixo horizontal, o U tem as mesmas expressões do I.
        const double h = d[0], bf = d[1], tw = d[2], tf = d[3], web = h - 2 * tf;
        if (web <= 0) return fail("As duas mesas não cabem na altura.");
        if (tw >= bf) return fail("A alma deve ser mais fina que a largura da mesa.");
        const double area = 2 * bf * tf + web * tw;
        double weak = (2 * tf * cube(bf) + web * cube(tw)) / 12;
        if (id == "u") {  // o centro de gravidade sai da alma para o lado das mesas
            const double centre = (tf * bf * bf + web * tw * tw / 2) / area;
            weak = 2 * tf * cube(bf) / 3 + web * cube(tw) / 3 - area * centre * centre;
        }
        return Properties{area, (bf * cube(h) - (bf - tw) * cube(web)) / 12, h / 2, h / 2, weak,
                          (2 * bf * cube(tf) + web * cube(tw)) / 3, bf, std::max(tf, tw)};
    }
    if (sections::isFolded(id)) {
        const Folded f = foldedOf(id, d);
        const char* why = nullptr;
        if (!possible(f, &why)) return fail(why);
        const auto q = propertiesOf(f);
        if (f.hat) return Properties{q.area, q.iy, q.centre, f.b - q.centre, q.ix, q.j, 2 * f.half(), f.t};
        return Properties{q.area, q.ix, f.h / 2, f.h / 2, q.iy, q.j, f.zed ? 2 * f.b - f.t : f.b, f.t};
    }
    if (id == "t" || id == "t_inverted") {
        const double h = d[0], bf = d[1], bw = d[2], hf = d[3], web = h - hf;
        if (web <= 0) return fail("A mesa deve ser mais baixa que a altura total.");
        if (bw >= bf) return fail("A alma deve ser mais fina que a mesa.");
        const double area = bf * hf + bw * web;
        // Com a mesa em cima; o T invertido é o espelho.
        const double centre = (bf * hf * (h - hf / 2) + bw * web * web / 2) / area;
        const double arm = h - hf / 2 - centre, stem = web / 2 - centre;
        const double I = bf * cube(hf) / 12 + bf * hf * arm * arm + bw * cube(web) / 12 + bw * web * stem * stem;
        Properties p{area, I, h - centre, centre, (hf * cube(bf) + web * cube(bw)) / 12,
                     rectangleTorsion(bf, hf) + rectangleTorsion(bw, web), bf,
                     std::max(std::min(bf, hf), std::min(bw, web))};
        if (id == "t_inverted") std::swap(p.top, p.bottom);
        return p;
    }
    // Cantoneira: momentos em relação à base (ou à aba) e depois ao centro de gravidade.
    const double h = d[0], b = d[1], t = d[2];
    if (t >= h || t >= b) return fail("A espessura deve ser menor que as duas abas.");
    const double area = t * h + (b - t) * t;
    const double first = t * h * h / 2 + (b - t) * t * t / 2;
    const double second = t * cube(h) / 3 + (b - t) * cube(t) / 3;
    const double side = h * t * t / 2 + t * (b * b - t * t) / 2;
    const double sideways = h * cube(t) / 3 + t * (cube(b) - cube(t)) / 3;
    return Properties{area,
                      second - first * first / area,
                      h - first / area,
                      first / area,
                      sideways - side * side / area,
                      (h + b - t) * cube(t) / 3,
                      b,
                      t};
}

std::vector<std::pair<double, double>> corners(const std::string& id, const std::vector<double>& d) {
    const auto p = compute(id, d);
    if (!p || id == "circle" || id == "circular_tube" || id == "l") return {};
    std::vector<std::pair<double, double>> out;
    const auto both = [&](double y, double left, double right) {
        out.emplace_back(y, left);
        out.emplace_back(y, right);
    };
    const double half = p->width / 2;
    if (id == "t" || id == "t_inverted") {
        const double bw = d[2] / 2, hf = d[3], side = id == "t" ? 1 : -1;
        const double flange = id == "t" ? p->top : p->bottom, stem = id == "t" ? p->bottom : p->top;
        both(side * flange, -half, half);
        both(side * (flange - hf), -half, half);
        both(-side * stem, -bw, bw);
    } else if (id == "u") {
        const double bf = d[1], tw = d[2], tf = d[3], web = d[0] - 2 * tf;
        const double centre = (tf * bf * bf + web * tw * tw / 2) / p->area;
        both(p->top, -centre, bf - centre);
        both(-p->bottom, -centre, bf - centre);
    } else if (sections::isFolded(id)) {
        const Folded f = foldedOf(id, d);
        const double centre = propertiesOf(f).centre;
        if (f.hat) {
            both(p->top, -f.h / 2, f.h / 2);
            both(-p->bottom, -f.half(), f.half());
            return out;
        }
        if (id == "ze") both(p->top, d[3] - d[1] - centre, d[3] - centre);
        else both(p->top, -centre, d[1] - centre);
        both(-p->bottom, -centre, d[1] - centre);
    } else {
        both(p->top, -half, half);
        both(-p->bottom, -half, half);
    }
    return out;
}
}
