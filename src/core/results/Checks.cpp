#include "core/results/Checks.h"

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
}

bool holds(const StructuralModel& m, NodeId node, ElementId beam) { return held(m, node, beam); }

void checkLimits(const StructuralModel& m, const Options& options, Results& r) {
    r.stressWarnings.clear();
    r.deflectionWarnings.clear();
    r.spans.clear();
    r.stressChecked = r.spansChecked = 0;
    checkStress(m, r);
    checkDeflection(m, options, r);
}
}
