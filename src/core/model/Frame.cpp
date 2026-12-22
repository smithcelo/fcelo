#include "core/model/Frame.h"

#include <cmath>

namespace viga::model {

std::optional<std::string> buildFrame(StructuralModel& model, const FrameSpec& spec) {
    const int bays = static_cast<int>(spec.spans.size()), storeys = static_cast<int>(spec.heights.size());
    if (bays < 1 || bays > kMaxBays) return "Informe de 1 a " + std::to_string(kMaxBays) + " vãos.";
    if (storeys < 1 || storeys > kMaxStoreys)
        return "Informe de 1 a " + std::to_string(kMaxStoreys) + " pavimentos.";
    for (const auto* list : {&spec.spans, &spec.heights})
        for (double v : *list)
            if (!std::isfinite(v) || v < 0.1 || v > 1000) return "Cada vão e cada altura deve estar entre 0,1 e 1000 m.";
    if (!std::isfinite(spec.beamLoad) || !std::isfinite(spec.floorForce)) return "Carga inválida.";
    if (spec.material && !model.materials().count(spec.material)) return "Material inexistente.";
    for (int section : {spec.columnSection, spec.beamSection})
        if (section && !model.sections().count(section)) return "Seção inexistente.";

    StructuralModel next;
    for (const auto& [id, m] : model.materials()) next.insertMaterial(m);
    for (const auto& [id, s] : model.sections()) next.insertSection(s);

    std::vector<double> xs = {0}, ys = {0};
    for (double v : spec.spans) xs.push_back(xs.back() + v);
    for (double v : spec.heights) ys.push_back(ys.back() + v);
    const int columns = bays + 1;
    const auto node = [columns](int floor, int line) { return floor * columns + line + 1; };
    for (int floor = 0; floor <= storeys; ++floor)
        for (int line = 0; line < columns; ++line) next.insertNode({node(floor, line), xs[line], ys[floor]});
    int element = 0;
    const auto bar = [&](int start, int end, int section) {
        next.insertElement({++element, start, end, ElementType::BeamEulerBernoulli, spec.material, section});
    };
    for (int floor = 1; floor <= storeys; ++floor) {
        for (int line = 0; line < columns; ++line) bar(node(floor - 1, line), node(floor, line), spec.columnSection);
        for (int line = 0; line < bays; ++line) bar(node(floor, line), node(floor, line + 1), spec.beamSection);
    }
    if (spec.base != Support{})
        for (int line = 0; line < columns; ++line) next.insertSupport(node(0, line), spec.base);
    for (int floor = 1; floor <= storeys; ++floor) {
        const Point left{0, ys[floor]}, right{xs.back(), ys[floor]};
        if (spec.beamLoad != 0)
            if (const auto error = next.addLoad(Load{0, LoadType::Distributed, -spec.beamLoad}, left, right))
                return error;
        if (spec.floorForce != 0) {
            Load force{0, LoadType::PointForce, spec.floorForce};
            force.direction = LoadDirection::X;
            if (const auto error = next.addLoad(force, left, left)) return error;
        }
    }
    const auto problems = next.validate();
    if (!problems.empty()) return "Não foi possível gerar o pórtico: " + problems.front() + ".";
    model = std::move(next);
    return std::nullopt;
}
}
