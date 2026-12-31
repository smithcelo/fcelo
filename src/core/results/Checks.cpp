#include "core/results/Checks.h"

#include "core/actions/ShedWind.h"
#include "core/joints/JointDesign.h"
#include "core/sections/Shapes.h"
#include "core/solver/Spatial.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace viga::solver {
namespace {
using model::ElementId;
using model::NodeId;
using model::Point;
using model::StructuralModel;

constexpr double kMargin = 1 + 1e-9;

double length3(model::Point3 v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }

std::string list(const std::vector<std::string>& names) {
    std::string out;
    for (const auto& name : names) out += (out.empty() ? "" : ", ") + name;
    return out;
}

void checkStress(const StructuralModel& m, Results& r) {
    std::set<std::string> missing;
    bool detailed = false;
    for (const auto& [id, stress] : r.stresses) {
        if (m.detailOf(id)) {  // concreto armado: vale a verificação do detalhamento
            detailed = true;
            continue;
        }
        const auto& material = m.materials().at(m.elements().at(id).material);
        const std::pair<bool, double> sides[] = {{true, material.strengthTension}, {false, material.strengthCompression}};
        bool checked = false;
        for (const auto& [tension, limit] : sides) {
            const double value = tension ? stress.tension : stress.compression;
            if (limit <= 0) continue;
            checked = true;
            if (value > limit * kMargin) r.stressWarnings.push_back({id, tension, value, limit});
        }
        if (checked) ++r.stressChecked;
        if (material.strengthTension <= 0 || material.strengthCompression <= 0) missing.insert(material.name);
    }
    if (detailed)
        r.notes.push_back("Nas barras detalhadas a tensão da seção bruta não é comparada: vale o detalhamento.");
    if (!missing.empty())
        r.notes.push_back("Tensão sem verificação completa: informe a resistência à tração e à compressão de " +
                          list({missing.begin(), missing.end()}) + " em Propriedades > Materiais.");
}

// Barras que contam como viga: até 45° da horizontal.
bool beamLike(const StructuralModel& m, ElementId id) {
    const Point t = m.direction(id);
    return std::abs(t.y) <= std::abs(t.x) * (1 + 1e-9);
}

NodeId other(const StructuralModel& m, ElementId id, NodeId node) {
    const auto& e = m.elements().at(id);
    return e.start == node ? e.end : e.start;
}

bool aligned(const StructuralModel& m, ElementId a, ElementId b) {
    const Point p = m.direction(a), q = m.direction(b);
    return std::abs(p.x * q.y - p.y * q.x) <= 1e-6;
}

// O nó segura a viga: apoio que impede a translação transversal, ou outra barra
// que desce dele (um pilar). Uma barra que sobe do nó é carga, não apoio.
bool held(const StructuralModel& m, NodeId node, ElementId beam) {
    const Point t = m.direction(beam);
    if (const auto it = m.supports().find(node); it != m.supports().end()) {
        if ((it->second.uy && std::abs(t.x) > 0.5) || (it->second.ux && std::abs(t.y) > 0.5)) return true;
    }
    for (ElementId id : m.elementsOf(node))
        if (id != beam && !aligned(m, id, beam) && m.position(other(m, id, node)).y < m.position(node).y - 1e-9)
            return true;
    return false;
}

struct Span {
    std::vector<ElementId> elements;  // em ordem, do início ao fim
    NodeId first = 0, last = 0;
};

// Vãos: cadeias de elementos alinhados entre pontos de apoio.
std::vector<Span> spans(const StructuralModel& m) {
    std::vector<Span> out;
    std::set<ElementId> used;
    for (const auto& [id, e] : m.elements()) {
        if (used.count(id) || !beamLike(m, id)) continue;
        used.insert(id);
        Span span{{id}, e.start, e.end};
        for (const bool forward : {false, true}) {
            NodeId& end = forward ? span.last : span.first;
            ElementId from = forward ? span.elements.back() : span.elements.front();
            while (!held(m, end, from)) {
                ElementId next = 0;
                for (ElementId candidate : m.elementsOf(end))
                    if (candidate != from && !used.count(candidate) && aligned(m, from, candidate)) next = candidate;
                if (!next) break;
                used.insert(next);
                if (forward) span.elements.push_back(next);
                else span.elements.insert(span.elements.begin(), next);
                end = other(m, next, end);
                from = next;
            }
        }
        out.push_back(std::move(span));
    }
    return out;
}

void checkDeflection(const StructuralModel& m, const Options& options, Results& r) {
    if (!(options.deflectionRatio > 0)) return;
    for (const Span& span : spans(m)) {
        const bool heldFirst = held(m, span.first, span.elements.front());
        const bool heldLast = held(m, span.last, span.elements.back());
        if (!heldFirst && !heldLast) continue;  // não há vão a medir

        std::vector<std::pair<const Piece*, double>> pieces;  // trecho e início ao longo do vão
        double length = 0;
        for (ElementId id : span.elements) {
            for (const auto& p : r.pieces)
                if (p.element == id) pieces.emplace_back(&p, length + p.s0);
            length += m.length(id);
        }
        if (pieces.empty() || length <= 0) continue;
        const auto endValue = [&](bool start) {
            const Piece* found = nullptr;
            double best = 0;
            for (const auto& [p, at] : pieces)
                if (!found || (start ? at < best : at > best)) found = p, best = at;
            return found->deflection(start ? found->s0 : found->s1);
        };
        // Referência: a corda entre os apoios, ou o apoio do balanço.
        const bool cantilever = !(heldFirst && heldLast);
        const double base = heldFirst ? endValue(true) : endValue(false);
        const double slope = cantilever ? 0 : (endValue(false) - endValue(true)) / length;

        double largest = 0;
        for (const auto& [p, at] : pieces) {
            auto c = p->polynomial(Quantity::Deflection);
            c[0] -= base + slope * at;
            c[1] -= slope;
            std::array<double, 6> derivative{};
            for (int i = 1; i < 6; ++i) derivative[i - 1] = i * c[i];
            const double h = p->s1 - p->s0;
            largest = std::max({largest, std::abs(evaluate(c, 0)), std::abs(evaluate(c, h))});
            for (double x : roots(derivative, h)) largest = std::max(largest, std::abs(evaluate(c, x)));
        }
        ++r.spansChecked;
        const double reference = cantilever && options.cantileverDouble ? 2 * length : length;
        const double limit = reference / options.deflectionRatio;
        r.spans.push_back({span.elements, largest, limit, length, cantilever});
        if (largest > limit * kMargin) r.deflectionWarnings.push_back(r.spans.back());
    }
}

// ---------------------------------------------------------------- 3D

using model::Point3;

Point3 along(const StructuralModel& m, ElementId id) {
    const auto& e = m.elements().at(id);
    const Point3 a = m.point3d(e.start), b = m.point3d(e.end);
    const Point3 d{b.x - a.x, b.y - a.y, b.z - a.z};
    const double n = length3(d);
    return {d.x / n, d.y / n, d.z / n};
}

bool aligned3d(const StructuralModel& m, ElementId a, ElementId b) {
    const Point3 p = along(m, a), q = along(m, b);
    return length3({p.y * q.z - p.z * q.y, p.z * q.x - p.x * q.z, p.x * q.y - p.y * q.x}) <= 1e-6;
}

bool beamLike3d(const StructuralModel& m, ElementId id) {
    const Point3 t = along(m, id);
    return std::abs(t.z) <= std::hypot(t.x, t.y) * (1 + 1e-9);
}

// Apoio que trava a vertical, ou pilar embaixo.
bool heldDirectly(const StructuralModel& m, NodeId node, ElementId beam) {
    if (const auto it = m.supports().find(node); it != m.supports().end() && it->second.uy) return true;
    for (ElementId id : m.elementsOf(node))
        if (id != beam && !aligned3d(m, id, beam) &&
            m.position(other(m, id, node)).y < m.position(node).y - 1e-9)
            return true;
    return false;
}

// Segue as barras alinhadas a partir do nó até um apoio ou pilar.
bool reachesSupport(const StructuralModel& m, NodeId node, ElementId from) {
    std::set<ElementId> seen{from};
    NodeId at = other(m, from, node);
    ElementId last = from;
    while (!heldDirectly(m, at, last)) {
        ElementId next = 0;
        for (ElementId candidate : m.elementsOf(at))
            if (!seen.count(candidate) && aligned3d(m, last, candidate)) next = candidate;
        if (!next) return false;
        seen.insert(next);
        at = other(m, next, at);
        last = next;
    }
    return true;
}

// Também segura: uma viga transversal que chega a apoios ou pilares dos dois
// lados do nó (a viga principal que recebe a secundária).
bool held3d(const StructuralModel& m, NodeId node, ElementId beam) {
    if (heldDirectly(m, node, beam)) return true;
    std::vector<ElementId> across;
    for (ElementId id : m.elementsOf(node))
        if (id != beam && beamLike3d(m, id) && !aligned3d(m, id, beam)) across.push_back(id);
    for (ElementId a : across)
        for (ElementId b : across)
            if (a < b && aligned3d(m, a, b) && reachesSupport(m, node, a) && reachesSupport(m, node, b))
                return true;
    return false;
}

std::vector<Span> spans3d(const StructuralModel& m) {
    std::vector<Span> out;
    std::set<ElementId> used;
    for (const auto& [id, e] : m.elements()) {
        if (used.count(id) || !beamLike3d(m, id)) continue;
        used.insert(id);
        Span span{{id}, e.start, e.end};
        for (const bool forward : {false, true}) {
            NodeId& end = forward ? span.last : span.first;
            ElementId from = forward ? span.elements.back() : span.elements.front();
            while (!held3d(m, end, from)) {
                ElementId next = 0;
                for (ElementId candidate : m.elementsOf(end))
                    if (candidate != from && !used.count(candidate) && aligned3d(m, from, candidate))
                        next = candidate;
                if (!next) break;
                used.insert(next);
                if (forward) span.elements.push_back(next);
                else span.elements.insert(span.elements.begin(), next);
                end = other(m, next, end);
                from = next;
            }
        }
        out.push_back(std::move(span));
    }
    return out;
}

// Deslocamento do ponto s do trecho, nos eixos da estrutura.
Point3 displaced(const LocalAxes& frame, const Piece3d& piece, double s) {
    const auto u = piece.moved(s);
    const Point3 &x = frame.x, &y = frame.y, &z = frame.z;
    return {x.x * u[0] + y.x * u[1] + z.x * u[2], x.y * u[0] + y.y * u[1] + z.y * u[2],
            x.z * u[0] + y.z * u[1] + z.z * u[2]};
}

void checkDeflection3d(const StructuralModel& m, const Options& options, Results3d& r) {
    if (!(options.deflectionRatio > 0)) return;
    std::map<ElementId, std::vector<const Piece3d*>> own;
    for (const auto& p : r.pieces) own[p.element].push_back(&p);
    // Terça de aço: vão/180 (NBR 8800, anexo C), se o limite do projeto é o de fábrica.
    const auto purlins = options.deflectionRatio == Options{}.deflectionRatio ? actions::purlinsOf(m) : std::set<ElementId>{};
    const auto cladded = [&](ElementId id) { return purlins.count(id) || (options.deflectionRatio == Options{}.deflectionRatio && joints::isGirt(m, id)); };  // longarina: o mesmo vão/180
    for (const Span& span : spans3d(m)) {
        const bool heldFirst = held3d(m, span.first, span.elements.front());
        const bool heldLast = held3d(m, span.last, span.elements.back());
        if (!heldFirst && !heldLast) continue;

        struct Part {
            const Piece3d* piece;
            LocalAxes frame;
            double offset;    // início do elemento ao longo do vão
            bool reversed;    // o elemento aponta para o começo do vão
        };
        std::vector<Part> parts;
        double length = 0;
        NodeId at = span.first;
        for (ElementId id : span.elements) {
            const bool reversed = m.elements().at(id).start != at;
            const auto frame = localAxes(m, id);
            for (const Piece3d* p : own[id]) parts.push_back({p, frame, length, reversed});
            length += m.length(id);
            at = other(m, id, at);
        }
        if (parts.empty() || !(length > 0)) continue;
        const auto where = [&](const Part& part, double s) {
            return part.offset + (part.reversed ? m.length(part.piece->element) - s : s);
        };
        const auto endValue = [&](bool start) {
            Point3 value{};
            double best = 0;
            bool found = false;
            for (const auto& part : parts)
                for (double s : {part.piece->s0, part.piece->s1}) {
                    const double x = where(part, s);
                    if (!found || (start ? x < best : x > best))
                        best = x, value = displaced(part.frame, *part.piece, s), found = true;
                }
            return value;
        };
        const bool cantilever = !(heldFirst && heldLast);
        const Point3 first = endValue(true), last = endValue(false);
        const Point3 base = heldFirst ? first : last;

        double largest = 0;
        for (const auto& part : parts) {
            const Point3 axis = part.frame.x;
            for (int i = 0; i <= 64; ++i) {
                const double s = part.piece->s0 + (part.piece->s1 - part.piece->s0) * i / 64;
                Point3 d = displaced(part.frame, *part.piece, s);
                Point3 reference = base;
                if (!cantilever) {
                    const double share = where(part, s) / length;
                    reference = {first.x + (last.x - first.x) * share, first.y + (last.y - first.y) * share,
                                 first.z + (last.z - first.z) * share};
                }
                d = {d.x - reference.x, d.y - reference.y, d.z - reference.z};
                const double axial = d.x * axis.x + d.y * axis.y + d.z * axis.z;
                largest = std::max(largest, length3({d.x - axis.x * axial, d.y - axis.y * axial,
                                                       d.z - axis.z * axial}));
            }
        }
        ++r.spansChecked;
        const double reference = cantilever && options.cantileverDouble ? 2 * length : length;
        const bool purlin = std::all_of(span.elements.begin(), span.elements.end(), [&](ElementId id) { return cladded(id); });
        const double limit = reference / (purlin ? 180 : options.deflectionRatio);
        r.spans.push_back({span.elements, largest, limit, length, cantilever});
        if (largest > limit * kMargin) r.deflectionWarnings.push_back(r.spans.back());
    }
}

void checkStress3d(const StructuralModel& m, Results3d& r) {
    std::set<std::string> missing;
    std::vector<std::string> skipped;
    bool detailed = false;
    std::map<ElementId, std::vector<const Piece3d*>> own;
    for (const auto& p : r.pieces) own[p.element].push_back(&p);
    for (const auto& member : r.members) {
        const ElementId id = member.element;
        if (m.detailOf(id)) {
            detailed = true;
            continue;
        }
        const auto& section = m.sections().at(m.elements().at(id).section);
        const auto shape = section.shape == "custom" || section.shape == "l"
                               ? std::nullopt
                               : sections::compute(section.shape, section.dimensions);
        if (!shape) {
            skipped.push_back(m.elementName(id));
            continue;
        }
        const auto corners = sections::corners(section.shape, section.dimensions);
        const double iy = section.inertiaWeak > 0 ? section.inertiaWeak : shape->inertiaWeak;
        double tension = 0, compression = 0;
        for (const Piece3d* one : own[id]) {
            const Piece3d& piece = *one;
            for (int i = 0; i <= 64; ++i) {
                const double s = piece.s0 + (piece.s1 - piece.s0) * i / 64;
                const double normal = piece.at(Effort::Axial, s) / section.area;
                const double mz = piece.at(Effort::MomentZ, s), my = piece.at(Effort::MomentY, s);
                if (corners.empty()) {
                    const double bending = std::hypot(mz, my) * shape->top / section.inertia;
                    tension = std::max(tension, normal + bending);
                    compression = std::max(compression, bending - normal);
                }
                for (const auto& [y, z] : corners) {
                    const double value = normal - mz * y / section.inertia - my * z / iy;
                    tension = std::max(tension, value);
                    compression = std::max(compression, -value);
                }
            }
        }
        const auto& material = m.materials().at(m.elements().at(id).material);
        const std::pair<bool, double> sides[] = {{true, material.strengthTension},
                                                 {false, material.strengthCompression}};
        bool checked = false;
        for (const auto& [isTension, limit] : sides) {
            const double value = isTension ? tension : compression;
            if (limit <= 0) continue;
            checked = true;
            if (value > limit * kMargin) r.stressWarnings.push_back({id, isTension, value, limit});
        }
        if (checked) ++r.stressChecked;
        if (material.strengthTension <= 0 || material.strengthCompression <= 0) missing.insert(material.name);
    }
    if (detailed)
        r.notes.push_back("Nas barras detalhadas a tensão da seção bruta não é comparada: vale o detalhamento.");
    if (!skipped.empty())
        r.notes.push_back("Tensões normais não calculadas em " + list(skipped) +
                          ": seção personalizada ou cantoneira.");
    if (!missing.empty())
        r.notes.push_back("Tensão sem verificação completa: informe a resistência à tração e à compressão de " +
                          list({missing.begin(), missing.end()}) + " em Propriedades > Materiais.");
}
}

bool holds(const StructuralModel& m, NodeId node, ElementId beam) { return held(m, node, beam); }
bool holdsInSpace(const StructuralModel& m, NodeId node, ElementId beam) { return held3d(m, node, beam); }

void checkLimits(const StructuralModel& m, const Options& options, Results& r) {
    r.stressWarnings.clear();
    r.deflectionWarnings.clear();
    r.spans.clear();
    r.stressChecked = r.spansChecked = 0;
    checkStress(m, r);
    checkDeflection(m, options, r);
}

void checkLimits(const StructuralModel& m, const Options& options, Results3d& r) {
    r.stressWarnings.clear();
    r.deflectionWarnings.clear();
    r.spans.clear();
    r.stressChecked = r.spansChecked = 0;
    checkStress3d(m, r);
    checkDeflection3d(m, options, r);
}
}
