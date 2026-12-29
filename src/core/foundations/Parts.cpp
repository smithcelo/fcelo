#include "core/foundations/Parts.h"

#include "core/concrete/Formulas.h"
#include "core/materials/Material.h"
#include "core/solver/Spatial.h"
#include "core/units/Number.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace viga::foundations::parts {
using model::ElementId;
using model::NodeId;
using model::StructuralModel;

// Parte do polígono em que k0 + kx·x + ky·y >= 0.
Polygon clip(const Polygon& in, double k0, double kx, double ky) {
    Polygon out;
    for (std::size_t i = 0; i < in.size(); ++i) {
        const P2 &p = in[i], &q = in[(i + 1) % in.size()];
        const double u = k0 + kx * p.x + ky * p.y, v = k0 + kx * q.x + ky * q.y;
        if (u >= 0) out.push_back(p);
        if ((u >= 0) != (v >= 0)) {
            const double t = u / (u - v);
            out.push_back({p.x + t * (q.x - p.x), p.y + t * (q.y - p.y)});
        }
    }
    return out;
}

// Integral exata de funções até o 2º grau: pontos médios dos lados de cada triângulo.
double integrate(const Polygon& p, const std::function<double(double, double)>& f) {
    double sum = 0;
    for (std::size_t i = 2; i < p.size(); ++i) {
        const P2 &a = p[0], &b = p[i - 1], &c = p[i];
        const double area = std::abs((b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y)) / 2;
        sum += area / 3 * (f((a.x + b.x) / 2, (a.y + b.y) / 2) + f((b.x + c.x) / 2, (b.y + c.y) / 2) +
                           f((c.x + a.x) / 2, (c.y + a.y) / 2));
    }
    return sum;
}

Polygon rectangle(double a, double b) { return {{-a / 2, -b / 2}, {a / 2, -b / 2}, {a / 2, b / 2}, {-a / 2, b / 2}}; }

std::string fixed(double v, int places) {
    const double k = std::pow(10.0, places);
    return units::formatDecimal(std::round(v * k) / k);
}
std::string cm(double v) { return fixed(v * 100, 1) + " cm"; }

double upTo(double v, double step) { return std::ceil(v / step - 1e-6) * step; }

Base atBase(const Case& c, double h, double weight) {
    const auto& r = c.reaction;
    Base out;
    out.n = r[2] + weight;
    out.horizontal = std::hypot(r[0], r[1]);
    if (out.n > 0) {
        out.ex = (r[4] - h * r[0]) / out.n;
        out.ey = (r[3] - h * r[1]) / out.n;
    }
    return out;
}

// Momento na seção à distância `from` do centro, do lado `sign` da direção x
// (along = 0) ou y (along = 1): solo para cima menos o peso, para baixo.
double momentAt(const Contact& c, double a, double b, int along, int sign, double from, double weight) {
    const auto& k = c.plane;
    Polygon zone = clip(rectangle(a, b), k[0], k[1], k[2]);
    zone = along ? clip(zone, -from, 0, sign) : clip(zone, -from, sign, 0);
    const double up = integrate(zone, [&](double x, double y) {
        return (k[0] + k[1] * x + k[2] * y) * (sign * (along ? y : x) - from);
    });
    const double side = along ? b : a, across = along ? a : b, arm = side / 2 - from;
    return up - weight / (a * b) * across * arm * arm / 2;
}

void chooseBars(Direction& s, double phi, double length, double across, double cover, double h, bool tips) {
    double best = 1e300;
    for (double d : concrete::barDiameters()) {
        if (phi > 0 ? std::abs(d - phi) > 1e-6 : d < 0.0099 || d > 0.0251) continue;
        // De 10 a 20 cm entre barras; a bitola escolhida pelo usuário pode ir a 7 cm.
        const double room = across - 2 * cover - d;
        if (room <= 0 || (tips && h - 2 * cover < 8 * d - 1e-9)) continue;
        const int least = static_cast<int>(std::ceil(room / 0.20 - 1e-9)) + 1;
        const int count = std::max({2, least, static_cast<int>(std::ceil(s.required / concrete::barArea(d) - 1e-9))});
        const double spacing = room / (count - 1);
        if (spacing < (phi > 0 ? 0.07 : 0.10) - 1e-9) continue;
        // Ganchos de 90° nas duas pontas, limitados à altura da sapata.
        const double hook = std::min(std::max(12 * d, 0.10), h - 2 * cover);
        const double bar = length - 2 * cover + 2 * hook;
        const double mass = count * bar * concrete::barMass(d);
        if (mass < best) {
            best = mass;
            s.bars = count, s.diameter = d, s.spacing = spacing, s.length = bar, s.mass = mass;
            s.provided = count * concrete::barArea(d);
        }
    }
}


double startersNeed(const StructuralModel& m, const Layout& plan, const Loads& loads, const concrete::Params& p, double* starter, bool* waiting) {
    double need = 0, thickest = 0;
    bool missing = false;
    for (std::size_t q = 0; q < plan.pillars.size(); ++q) {
        const auto& pillar = plan.pillars[q];
        const auto& cases = q ? loads.others[q - 1].ultimate : loads.ultimate;
        double phi = q ? loads.others[q - 1].starter : loads.starter;
        if (!(phi > 0)) phi = 0.0125, missing = true;
        thickest = std::max(thickest, phi);
        const auto material = m.materials().find(m.elements().at(pillar.column).material);
        const double fck = material == m.materials().end() ? 0 : material->second.strengthCompression;
        // Área comprimida centrada na resultante, com 0,85·fcd.
        const bool plain = fck >= 20e6 - 1 && std::all_of(cases.begin(), cases.end(), [&](const Case& c) {
            const double n = c.reaction[2];
            if (!(n > 0)) return false;
            const double a = pillar.ap - 2 * std::abs(c.reaction[4]) / n, b = pillar.bp - 2 * std::abs(c.reaction[3]) / n;
            return a > 0 && b > 0 && a * b * 0.85 * std::min(fck, concrete::kMaxFck) / 1.4 >= n;
        });
        const double whole = concrete::anchorageLength(p, phi, true);
        need = std::max(need, plain ? std::max({0.8 * whole, 10 * phi, 0.10}) : whole);
    }
    if (starter) *starter = thickest;
    if (waiting) *waiting = missing;
    return need;
}

std::string columnAt(const StructuralModel& m, NodeId node, Column& out) {
    if (!m.nodes().count(node)) return "O nó da sapata não existe mais.";
    if (!m.supports().count(node)) return "A sapata precisa de um apoio no nó.";
    if (!m.supports().at(node).uy) return "O apoio não trava a vertical.";
    for (ElementId id : m.elementsOf(node)) {
        if (!m.vertical(id)) continue;
        const auto& e = m.elements().at(id);
        if (m.point3d(e.start == node ? e.end : e.start).z < m.point3d(node).z) continue;
        out.id = id;
    }
    if (!out.id) return "Não há pilar vertical subindo deste apoio.";
    const auto& e = m.elements().at(out.id);
    const auto section = m.sections().find(e.section);
    if (section == m.sections().end()) return "Defina a seção do pilar.";
    const auto& s = section->second;
    if (s.shape == "circle" && !s.dimensions.empty()) {
        // O quadrado de mesma área, em qualquer giro do pilar.
        out.ap = out.bp = s.dimensions[0] * std::sqrt(std::numbers::pi) / 2, out.round = true;
        return {};
    }
    if ((s.shape != "rectangle" && s.shape != "square") || s.dimensions.empty())
        return "A sapata exige pilar de seção Retangular, Quadrada ou Circular, com as medidas (sob pilar em L ainda não "
               "é calculada).";
    const double b = s.dimensions[0], h = s.shape == "square" ? b : s.dimensions.at(1);
    const auto axis = solver::localAxes(m, out.id).y;  // direção da altura da seção
    if (std::abs(axis.x) > 1 - 1e-6) out.ap = h, out.bp = b;
    else if (std::abs(axis.y) > 1 - 1e-6) out.ap = b, out.bp = h;
    else return "O pilar está girado fora dos eixos X e Y: a sapata alinhada aos eixos não se aplica.";
    return {};
}
}
