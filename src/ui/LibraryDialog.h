#pragma once
#include "ui/Document.h"

#include <QDialog>

class QComboBox;
class QLineEdit;
class QListWidget;

namespace viga::ui {
// Materiais ou seções do projeto: criar, alterar, excluir e copiar para a biblioteca global.
class LibraryDialog : public QDialog {
    Q_OBJECT
public:
    enum class Kind { Materials, Sections };
    LibraryDialog(Document* document, Kind kind, QWidget* parent = nullptr);

private:
    void reload(int selectId);
    void display(int id);  // preenche o formulário
    bool apply(int id);
    int currentId() const;

    Document* document_;
    Kind kind_;
    QListWidget* list_;
    QLineEdit* name_;
    QLineEdit* first_;   // E ou A
    QLineEdit* second_;  // I
    QComboBox* firstUnit_;
    QComboBox* secondUnit_ = nullptr;
};
}
