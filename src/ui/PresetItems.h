#pragma once
#include "core/materials/Presets.h"
#include "core/model/StructuralModel.h"

#include <QComboBox>
#include <QObject>
#include <algorithm>

// Listas com o que já está no projeto e, depois, o que vem pronto com o programa.
// Os prontos têm número negativo (−1 é o primeiro) e entram no projeto ao ser
// escolhidos (Document::adoptMaterial e adoptSection).
namespace viga::ui {
template <class Project, class Presets, class Keep>
void addWithPresets(QComboBox* box, const Project& project, const Presets& presets, Keep keep) {
    for (const auto& [id, item] : project)
        if (keep(item)) box->addItem(QString::fromStdString(item.name), id);
    bool first = true;
    for (std::size_t i = 0; i < presets.size(); ++i) {
        const auto& item = presets[i];
        const bool there = std::any_of(project.begin(), project.end(),
                                       [&](const auto& other) { return other.second.name == item.name; });
        if (there || !keep(item)) continue;
        if (first && box->count()) box->insertSeparator(box->count());
        first = false;
        box->addItem(QString::fromStdString(item.name), -static_cast<int>(i) - 1);
    }
    box->setMaxVisibleItems(24);
}
inline void addMaterials(QComboBox* box, const model::StructuralModel& m) {
    addWithPresets(box, m.materials(), model::presetMaterials(), [](const model::Material&) { return true; });
}
inline void addConcretes(QComboBox* box, const model::StructuralModel& m) {
    addWithPresets(box, m.materials(), model::presetMaterials(), [](const model::Material& item) {
        return model::looksConcrete(item) && item.strengthCompression >= 20e6 - 1 && item.strengthCompression <= 50e6 + 1;
    });
}
inline void addSections(QComboBox* box, const model::StructuralModel& m) {
    addWithPresets(box, m.sections(), model::presetSections(), [](const model::Section&) { return true; });
}
}
