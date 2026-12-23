#include "ui/Document.h"

#include "persistence/GlobalLibrary.h"

#include <QUndoCommand>
#include <cmath>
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
    project_.analysis.selfWeight = true;
    connect(&undo_, &QUndoStack::cleanChanged, this, &Document::changed);
}

// Ao ser destruída, a pilha ainda emite cleanChanged; o painel já não existe.
Document::~Document() { undo_.disconnect(this); }

void Document::select(QSet<int> nodes, QSet<int> elements, QSet<int> loads, QSet<int> supports) {
    if (nodes == nodes_ && elements == elements_ && loads == loads_ && supports == supports_) return;
    nodes_ = std::move(nodes);
    elements_ = std::move(elements);
    loads_ = std::move(loads);
    supports_ = std::move(supports);
    emit selectionChanged();
}

void Document::discardResults() {
    if (!results_ && !overload_ && !spatial_) return;
    results_.reset();
    spatial_.reset();
    overload_.reset();
    designs_.clear();
    emit resultsChanged();
}

bool Document::analyze() {
    auto analysis = solver::analyze(project_.model, project_.analysis);
    results_ = std::move(analysis.results);
    spatial_ = std::move(analysis.spatial);
    overload_ = std::move(analysis.overload);
    designs_.clear();
    if (results_)
        for (const auto& [id, detail] : project_.model.details())
            designs_[id] = concrete::design(project_.model, *results_, detail);
    emit resultsChanged();
    for (const auto& error : analysis.errors)
        emit message(tr("Não calculado: %1").arg(QString::fromStdString(error)));
    return solved();
}

void Document::restore(const model::StructuralModel& m) {
    project_.model = m;
    discardResults();
    nodes_.removeIf([&](int id) { return !m.nodes().count(id); });
    elements_.removeIf([&](int id) { return !m.elements().count(id); });
    loads_.removeIf([&](int id) { return !m.loads().count(id); });
    supports_.removeIf([&](int id) { return !m.supports().count(id); });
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

bool Document::addNode(double x, double y) {
    auto next = project_.model;
    bool split = false;
    if (const auto host = next.elementContaining(x, y)) {
        split = confirm(tr("O ponto está sobre o elemento E%1. Dividir o elemento?").arg(*host));
        if (!split) return false;
    }
    if (const auto error = next.addNodeAt(x, y, split)) return refuse(*error);
    return commit(next, tr("Inserir nó"));
}

bool Document::addElement(int a, int b) {
    auto next = project_.model;
    if (const auto error = next.addElement(a, b)) return refuse(*error);
    return commit(next, tr("Criar elemento"));
}

bool Document::addNode3d(model::Point3 at) {
    auto next = project_.model;
    bool split = false;
    if (const auto host = next.element3d(at)) {
        split = confirm(tr("O ponto está sobre o elemento E%1. Dividir o elemento?").arg(*host));
        if (!split) return false;
    }
    if (const auto error = next.addNode3d(at, split)) return refuse(*error);
    return commit(next, tr("Inserir nó"));
}

bool Document::addBar(model::Point3 a, model::Point3 b) {
    auto next = project_.model;
    int ends[2] = {0, 0};
    const model::Point3 points[2] = {a, b};
    for (int i = 0; i < 2; ++i) {
        if (const auto node = next.nodeAtPoint(points[i])) {
            ends[i] = *node;
            continue;
        }
        bool split = false;
        if (const auto host = next.element3d(points[i])) {
            split = confirm(tr("O ponto está sobre o elemento E%1. Dividir o elemento?").arg(*host));
            if (!split) return false;
        }
        if (const auto error = next.addNode3d(points[i], split, &ends[i])) return refuse(*error);
    }
    if (const auto error = next.addElement(ends[0], ends[1])) return refuse(*error);
    return commit(next, tr("Criar barra"));
}

bool Document::moveNode3d(int id, model::Point3 to) {
    auto next = project_.model;
    if (const auto error = next.moveNode3d(id, to)) return refuse(*error);
    return commit(next, tr("Mover nó"));
}

bool Document::moveNode(int id, double x) {
    auto next = project_.model;
    if (const auto error = next.moveNode(id, x)) return refuse(*error);
    return commit(next, tr("Mover nó"));
}

bool Document::moveNode(int id, double x, double y) {
    auto next = project_.model;
    if (const auto error = next.moveNodeTo(id, x, y)) return refuse(*error);
    return commit(next, tr("Mover nó"));
}

bool Document::deleteSelection() {
    if (nodes_.isEmpty() && elements_.isEmpty() && loads_.isEmpty() && supports_.isEmpty()) return false;
    auto next = project_.model;
    for (int node : supports_) next.setSupport(node, {});
    next.remove({nodes_.begin(), nodes_.end()}, {elements_.begin(), elements_.end()},
                {loads_.begin(), loads_.end()});
    // Avisa sobre o que some junto sem ter sido selecionado.
    QStringList elements, loads, supports;
    for (const auto& [id, e] : project_.model.elements())
        if (!next.elements().count(id) && !elements_.contains(id)) elements << QString("E%1").arg(id);
    for (const auto& [id, l] : project_.model.loads())
        if (!next.loads().count(id) && !loads_.contains(id)) loads << QString("C%1").arg(id);
    for (const auto& [node, support] : project_.model.supports())
        if (!next.supports().count(node) && !supports_.contains(node)) supports << QString("N%1").arg(node);
    QStringList also;
    if (!elements.isEmpty()) also << tr("elemento(s) %1").arg(elements.join(", "));
    if (!loads.isEmpty()) also << tr("carga(s) %1").arg(loads.join(", "));
    if (!supports.isEmpty()) also << tr("apoio(s) em %1").arg(supports.join(", "));
    if (!also.isEmpty() && !confirm(tr("Esta exclusão também remove: %1. Continuar?").arg(also.join("; "))))
        return false;
    return commit(next, tr("Excluir"));
}

bool Document::setSupport(const QSet<int>& nodes, model::Support support) {
    auto next = project_.model;
    for (int node : nodes)
        if (const auto error = next.setSupport(node, support)) return refuse(*error);
    return commit(next, tr("Apoio"));
}

bool Document::setRestraint(const QSet<int>& nodes, bool model::Support::* direction, bool locked) {
    auto next = project_.model;
    for (int node : nodes) {
        auto support = next.supports().count(node) ? next.supports().at(node) : model::Support{};
        support.*direction = locked;
        if (const auto error = next.setSupport(node, support)) return refuse(*error);
    }
    return commit(next, tr("Apoio"));
}

bool Document::setHinge(const QSet<int>& nodes, bool hinge) {
    auto next = project_.model;
    for (int node : nodes)
        if (const auto error = next.setHinge(node, hinge)) return refuse(*error);
    return commit(next, tr("Rótula"));
}

bool Document::rotateSupports(const QSet<int>& nodes) {
    auto next = project_.model;
    bool any = false;
    QStringList now;
    for (int node : nodes) {
        if (!next.supports().count(node)) continue;
        const auto before = next.supports().at(node);
        if (const auto error = next.rotateSupport(node)) return refuse(*error);
        any = true;
        const auto after = next.supports().at(node);
        if (after != before)
            now << tr("N%1 agora trava %2").arg(node).arg(after.ux ? tr("X") : tr("Y"));
    }
    if (!any) return refuse("Selecione um apoio (ou o nó dele) para girar.");
    commit(next, tr("Girar apoio"));
    // Num apoio que trava uma só direção, girar muda o que ele segura: avisa.
    if (!now.isEmpty()) emit message(tr("Apoio girado: %1.").arg(now.join("; ")));
    return true;
}

bool Document::addLoad(model::LoadType type, double x1, double x2, double value) {
    return addLoad(model::Load{0, type, value}, {x1, 0}, {x2, 0});
}

bool Document::addLoad(const model::Load& spec, model::Point a, model::Point b) {
    auto next = project_.model;
    if (const auto error = next.addLoad(spec, a, b)) return refuse(*error);
    return commit(next, tr("Criar carga"));
}

bool Document::moveLoad(int id, double x1, double x2) { return moveLoad(id, {x1, 0}, {x2, 0}); }

bool Document::moveLoad(int id, model::Point a, model::Point b) {
    auto next = project_.model;
    if (const auto error = next.moveLoad(id, a, b)) return refuse(*error);
    return commit(next, tr("Mover carga"));
}

bool Document::addLoadOnNode(const model::Load& spec, int node) {
    auto next = project_.model;
    if (const auto error = next.addLoadOnNode(spec, node)) return refuse(*error);
    return commit(next, tr("Criar carga"));
}

bool Document::addLoadOnElement(const model::Load& spec, int element, double at) {
    auto next = project_.model;
    if (const auto error = next.addLoadOnElement(spec, element, at, at)) return refuse(*error);
    return commit(next, tr("Criar carga"));
}

bool Document::addLoadOnBars(const model::Load& spec, const QSet<int>& elements) {
    auto next = project_.model;
    QList<int> ids(elements.begin(), elements.end());
    std::sort(ids.begin(), ids.end());
    for (int id : ids)
        if (const auto error = next.addLoadOnElement(spec, id, 0, next.length(id))) return refuse(*error);
    return commit(next, tr("Criar carga"));
}

bool Document::addLoad3d(const model::Load& spec, model::Point3 a, model::Point3 b) {
    auto next = project_.model;
    if (const auto error = next.addLoad3d(spec, a, b)) return refuse(*error);
    return commit(next, tr("Criar carga"));
}

bool Document::moveLoad3d(int id, model::Point3 a, model::Point3 b) {
    auto next = project_.model;
    if (const auto error = next.moveLoad3d(id, a, b)) return refuse(*error);
    return commit(next, tr("Mover carga"));
}

bool Document::setRoll(const QSet<int>& elements, double radians) {
    auto next = project_.model;
    for (int id : elements)
        if (const auto error = next.setRoll(id, radians)) return refuse(*error);
    return commit(next, tr("Girar seção"));
}

bool Document::editSelectedLoads(const std::function<void(model::Load&)>& change) {
    auto next = project_.model;
    for (int id : loads_) {
        model::Load load = next.loads().at(id);
        change(load);
        if (const auto error = next.changeLoad(load)) return refuse(*error);
    }
    return commit(next, tr("Carga"));
}

bool Document::setSelectedLoads(std::optional<double> magnitude, std::optional<bool> positive) {
    if (magnitude && !(*magnitude > 0)) return refuse("Informe um valor maior que zero; o sentido é escolhido à parte.");
    return editSelectedLoads([&](model::Load& load) {
        const bool wasUp = load.value != 0 ? load.value > 0 : load.endValue() > 0;
        const bool up = positive ? *positive : wasUp;
        const auto turn = [up](double v) { return up ? std::abs(v) : -std::abs(v); };
        load.value = turn(magnitude ? *magnitude : load.value);
        if (load.valueEnd) load.valueEnd = turn(*load.valueEnd);
    });
}

bool Document::setRelease(const QSet<int>& elements, bool atStart, unsigned bit, bool released) {
    auto next = project_.model;
    for (int id : elements) {
        const auto& e = next.elements().at(id);
        unsigned start = e.releaseStart, end = e.releaseEnd;
        unsigned& side = atStart ? start : end;
        side = released ? side | bit : side & ~bit;
        if (const auto error = next.setReleases(id, start, end)) return refuse(*error);
    }
    return commit(next, tr("Liberação"));
}

bool Document::setDetail(const concrete::BeamDetail& detail) {
    auto next = project_.model;
    if (const auto error = next.setDetail(detail)) return refuse(*error);
    const bool had = results_.has_value();
    if (!commit(next, tr("Detalhamento"))) return false;
    if (had && !results_) analyze();
    return true;
}

bool Document::removeDetail(int id) {
    auto next = project_.model;
    next.removeDetail(id);
    const bool had = results_.has_value();
    if (!commit(next, tr("Remover detalhamento"))) return false;
    if (had && !results_) analyze();
    return true;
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

void Document::setAnalysisOptions(const solver::Options& options) {
    if (options == project_.analysis) return;
    discardResults();
    project_.analysis = options;
    settingsModified_ = true;
    emit analysisChanged();
    emit changed();
}

bool Document::setSpring(const QSet<int>& elements, bool atStart, double stiffness) {
    auto next = project_.model;
    for (int id : elements)
        if (const auto error = next.setSpring(id, atStart, stiffness)) return refuse(*error);
    return commit(next, tr("Ligação semirrígida"));
}

void Document::selectElements(std::optional<bool> vertical) {
    QSet<int> chosen;
    for (const auto& [id, e] : project_.model.elements()) {
        if (!vertical || (*vertical ? project_.model.vertical(id) : project_.model.level(id))) chosen.insert(id);
    }
    select({}, chosen);
}

void Document::reset() {
    discardResults();
    project_ = {};
    project_.model.addExampleLibrary();
    project_.analysis.selfWeight = true;  // projeto novo já considera o peso próprio
    path_.clear();
    settingsModified_ = false;
    undo_.clear();
    nodes_.clear();
    elements_.clear();
    loads_.clear();
    supports_.clear();
    emit analysisChanged();
    emit changed();
    emit selectionChanged();
}

bool Document::open(const QString& path) {
    try {
        auto loaded = persistence::load(toPath(path));
        reset();
        project_ = std::move(loaded);
        path_ = path;
        emit analysisChanged();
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
