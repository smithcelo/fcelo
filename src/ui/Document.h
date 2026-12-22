#pragma once
#include "persistence/ProjectSerializer.h"

#include <QObject>
#include <QSet>
#include <QUndoStack>
#include <functional>

namespace viga::ui {
// Projeto aberto, seleção e histórico de desfazer. Toda edição passa por aqui.
class Document : public QObject {
    Q_OBJECT
public:
    explicit Document(QObject* parent = nullptr);
    ~Document() override;

    const model::StructuralModel& model() const { return project_.model; }
    const view::SnapGrid& snap() const { return project_.snap; }
    QUndoStack* undoStack() { return &undo_; }
    QString filePath() const { return path_; }
    bool isModified() const { return !undo_.isClean() || settingsModified_; }

    const QSet<int>& selectedNodes() const { return nodes_; }
    const QSet<int>& selectedElements() const { return elements_; }
    void select(QSet<int> nodes, QSet<int> elements);
    void clearSelection() { select({}, {}); }

    // Devolvem false e emitem message() quando a operação é recusada.
    bool addNode(double x);
    bool addElement(int a, int b);
    bool moveNode(int id, double x);
    bool deleteSelection();
    bool putMaterial(const model::Material& m);
    bool putSection(const model::Section& s);
    bool removeMaterial(int id);
    bool removeSection(int id);
    bool assignToSelection(std::optional<int> material, std::optional<int> section);
    // Biblioteca global (modelos reutilizáveis). A troca é sempre por cópia.
    QString libraryPath;
    bool exportMaterial(int id);
    bool exportSection(int id);
    int importLibrary();  // itens copiados para o projeto
    void setSnap(bool enabled, double spacing);

    void reset();
    bool open(const QString& path);
    bool save(const QString& path);

    // Perguntas ao usuário; os testes substituem.
    std::function<bool(const QString&)> confirm = [](const QString&) { return true; };

    void restore(const model::StructuralModel& m);  // usado pelo desfazer

signals:
    void changed();
    void selectionChanged();
    void message(const QString& text);

private:
    bool commit(const model::StructuralModel& next, const QString& text);
    bool refuse(const std::string& reason);

    persistence::Project project_;
    QUndoStack undo_;
    QSet<int> nodes_, elements_;
    QString path_;
    bool settingsModified_ = false;
};
}
