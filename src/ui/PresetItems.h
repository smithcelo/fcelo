#pragma once
#include "core/materials/Presets.h"
#include "core/model/StructuralModel.h"

#include <QComboBox>
#include <QObject>
#include <algorithm>
#include <utility>
#include <vector>

// Listas com o que já está no projeto e, depois, o que vem pronto com o programa,
// cada parte em ordem alfabética.
// Os prontos têm número negativo (−1 é o primeiro) e entram no projeto ao ser
// escolhidos (Document::adoptMaterial e adoptSection).
namespace viga::ui {
// Chave da ordem alfabética como a pessoa lê: sem diferença de maiúscula e acento,
// e os números pelo valor (D 30 antes de D 100).
inline QString sortKey(const QString& text) {
    QString plain;
    for (const QChar c : text.normalized(QString::NormalizationForm_D))
        if (!c.isMark()) plain += c.toCaseFolded();
    QString key;
    for (qsizetype i = 0; i < plain.size();) {
        if (!plain[i].isDigit()) {
            key += plain[i++];
            continue;
        }
        qsizetype end = i;
        while (end < plain.size() && plain[end].isDigit()) ++end;
        while (i + 1 < end && plain[i] == u'0') ++i;
        // Antes dos algarismos vai a quantidade deles: número maior fica depois.
        key += u'0' + QString::number(end - i).rightJustified(4, u'0') + plain.mid(i, end - i);
        i = end;
    }
    return key;
}

// Ordena pares (nome, valor) pelo nome; empates ficam na ordem em que vieram.
template <class T>
void sortByName(std::vector<std::pair<QString, T>>& items) {
    std::stable_sort(items.begin(), items.end(),
                     [](const auto& a, const auto& b) { return sortKey(a.first) < sortKey(b.first); });
}

template <class Project, class Presets, class Keep>
void addWithPresets(QComboBox* box, const Project& project, const Presets& presets, Keep keep) {
    std::vector<std::pair<QString, int>> own, ready;
    int oldest = 0;  // o mais antigo do projeto
    for (const auto& [id, item] : project) {
        if (!keep(item)) continue;
        if (!oldest) oldest = id;
        own.emplace_back(QString::fromStdString(item.name), id);
    }
    for (std::size_t i = 0; i < presets.size(); ++i) {
        const auto& item = presets[i];
        const bool there = std::any_of(project.begin(), project.end(),
                                       [&](const auto& other) { return other.second.name == item.name; });
        if (there || !keep(item)) continue;
        ready.emplace_back(QString::fromStdString(item.name), -static_cast<int>(i) - 1);
    }
    sortByName(own);
    sortByName(ready);
    for (const auto& [name, id] : own) box->addItem(name, id);
    if (!ready.empty() && box->count()) box->insertSeparator(box->count());
    for (const auto& [name, id] : ready) box->addItem(name, id);
    // Quem não escolhe nada continua com o mais antigo do projeto, não com o primeiro do alfabeto.
    if (oldest) box->setCurrentIndex(box->findData(oldest));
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
