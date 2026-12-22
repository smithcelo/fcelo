#include "ui/Document.h"

#include "persistence/GlobalLibrary.h"

#include <QUndoCommand>
#include <filesystem>

namespace viga::ui {
namespace {
// Os modelos são pequenos: cada comando guarda o estado antes e depois.
class Snapshot : public QUndoCommand {
public:
    Snapshot(Document* d, model::StructuralModel before, model::StructuralModel after, const QString& text)
        : QUndoCommand(text), document_(d), before_(std::move(before)), after_(std::move(after)) {}
    void undo() override { document_->restore(before_); }
    void redo() override { document_->restore(after_); }

private:
    Document* document_;
    model::StructuralModel before_, after_;
};

std::filesystem::path toPath(const QString& s) { return std::filesystem::path(s.toStdU16String()); }
}

Document::Document(QObject* parent) : QObject(parent) {
    project_.model.addExampleLibrary();
    connect(&undo_, &QUndoStack::cleanChanged, this, &Document::changed);
}

// Ao ser destruída, a pilha ainda emite cleanChanged; o painel já não existe.
Document::~Document() { undo_.disconnect(this); }

void Document::select(QSet<int> nodes, QSet<int> elements) {
    if (nodes == nodes_ && elements == elements_) return;
    nodes_ = std::move(nodes);
    elements_ = std::move(elements);
    emit selectionChanged();
}

void Document::restore(const model::StructuralModel& m) {
    project_.model = m;
    nodes_.removeIf([&](int id) { return !m.nodes().count(id); });
    elements_.removeIf([&](int id) { return !m.elements().count(id); });
    emit changed();
    emit selectionChanged();
}

bool Document::commit(const model::StructuralModel& next, const QString& text) {
    if (next == project_.model) return true;
    undo_.push(new Snapshot(this, project_.model, next, text));
    return true;
}

bool Document::refuse(const std::string& reason) {
    emit message(QString::fromStdString(reason));
    return false;
}

bool Document::addNode(double x) {
    auto next = project_.model;
    bool split = false;
    if (const auto host = next.elementContaining(x)) {
        split = confirm(tr("O ponto está sobre o elemento E%1. Dividir o elemento?").arg(*host));
        if (!split) return false;
    }
    if (const auto error = next.addNode(x, split)) return refuse(*error);
    return commit(next, tr("Inserir nó"));
}

bool Document::addElement(int a, int b) {
    auto next = project_.model;
    if (const auto error = next.addElement(a, b)) return refuse(*error);
    return commit(next, tr("Criar elemento"));
}

bool Document::moveNode(int id, double x) {
    auto next = project_.model;
    if (const auto error = next.moveNode(id, x)) return refuse(*error);
    return commit(next, tr("Mover nó"));
}

bool Document::deleteSelection() {
    if (nodes_.isEmpty() && elements_.isEmpty()) return false;
    QSet<int> dependents;
    for (int n : nodes_)
        for (int e : project_.model.elementsOf(n))
            if (!elements_.contains(e)) dependents.insert(e);
    if (!dependents.isEmpty()) {
        QList<int> ids(dependents.begin(), dependents.end());
        std::sort(ids.begin(), ids.end());
        QStringList names;
        for (int e : ids) names << QString("E%1").arg(e);
        if (!confirm(tr("Excluir os nós também exclui: %1. Continuar?").arg(names.join(", ")))) return false;
    }
    auto next = project_.model;
    next.remove({nodes_.begin(), nodes_.end()}, {elements_.begin(), elements_.end()});
    return commit(next, tr("Excluir"));
}

bool Document::putMaterial(const model::Material& m) {
    auto next = project_.model;
    if (const auto error = next.putMaterial(m)) return refuse(*error);
    const int used = m.id ? project_.model.materialUse(m.id) : 0;
    if (used && next != project_.model &&
        !confirm(tr("Esta alteração afeta %1 elemento(s). Continuar?").arg(used)))
        return false;
    return commit(next, tr("Material"));
}

bool Document::putSection(const model::Section& s) {
    auto next = project_.model;
    if (const auto error = next.putSection(s)) return refuse(*error);
    const int used = s.id ? project_.model.sectionUse(s.id) : 0;
    if (used && next != project_.model &&
        !confirm(tr("Esta alteração afeta %1 elemento(s). Continuar?").arg(used)))
        return false;
    return commit(next, tr("Seção"));
}

bool Document::removeMaterial(int id) {
    auto next = project_.model;
    if (const auto error = next.removeMaterial(id)) return refuse(*error);
    return commit(next, tr("Excluir material"));
}

bool Document::removeSection(int id) {
    auto next = project_.model;
    if (const auto error = next.removeSection(id)) return refuse(*error);
    return commit(next, tr("Excluir seção"));
}

bool Document::assignToSelection(std::optional<int> material, std::optional<int> section) {
    auto next = project_.model;
    if (const auto error = next.assign({elements_.begin(), elements_.end()}, material, section))
        return refuse(*error);
    return commit(next, tr("Propriedades"));
}

bool Document::exportMaterial(int id) {
    try {
        auto library = persistence::loadLibrary(toPath(libraryPath));
        auto item = project_.model.materials().at(id);
        item.id = 0;
        if (const auto error = library.putMaterial(item)) return refuse(*error);
        persistence::saveLibrary(toPath(libraryPath), library);
    } catch (const std::exception& e) {
        return refuse(e.what());
    }
    emit message(tr("Material copiado para a biblioteca global."));
    return true;
}

bool Document::exportSection(int id) {
    try {
        auto library = persistence::loadLibrary(toPath(libraryPath));
        auto item = project_.model.sections().at(id);
        item.id = 0;
        if (const auto error = library.putSection(item)) return refuse(*error);
        persistence::saveLibrary(toPath(libraryPath), library);
    } catch (const std::exception& e) {
        return refuse(e.what());
    }
    emit message(tr("Seção copiada para a biblioteca global."));
    return true;
}

int Document::importLibrary() {
    try {
        const auto library = persistence::loadLibrary(toPath(libraryPath));
        auto next = project_.model;
        int copied = 0;
        // Nomes já existentes no projeto são mantidos como estão.
        for (auto [id, m] : library.materials()) {
            m.id = 0;
            copied += !next.putMaterial(m);
        }
        for (auto [id, s] : library.sections()) {
            s.id = 0;
            copied += !next.putSection(s);
        }
        commit(next, tr("Importar biblioteca"));
        emit message(tr("%1 item(ns) importado(s) da biblioteca global.").arg(copied));
        return copied;
    } catch (const std::exception& e) {
        refuse(e.what());
        return 0;
    }
}

void Document::setSnap(bool enabled, double spacing) {
    if (!(spacing > 0) || (enabled == project_.snap.enabled && spacing == project_.snap.spacing)) return;
    project_.snap = {enabled, spacing};
    settingsModified_ = true;
    emit changed();
}

void Document::reset() {
    project_ = {};
    project_.model.addExampleLibrary();
    path_.clear();
    settingsModified_ = false;
    undo_.clear();
    nodes_.clear();
    elements_.clear();
    emit changed();
    emit selectionChanged();
}

bool Document::open(const QString& path) {
    try {
        auto loaded = persistence::load(toPath(path));
        reset();
        project_ = std::move(loaded);
        path_ = path;
        emit changed();
        emit selectionChanged();
        return true;
    } catch (const std::exception& e) {
        return refuse(e.what());
    }
}

bool Document::save(const QString& path) {
    try {
        persistence::save(toPath(path), project_);
    } catch (const std::exception& e) {
        return refuse(e.what());
    }
    path_ = path;
    settingsModified_ = false;
    undo_.setClean();
    emit changed();
    return true;
}
}
