#pragma once
#include "ui/Document.h"

#include <QDialog>

class QComboBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QListWidget;

namespace viga::ui {
class SectionPreview;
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
    std::string shapeId() const;
    std::vector<double> typedDimensions() const;  // metros
    void shapeChanged();
    void recompute();

    Document* document_;
    Kind kind_;
    QListWidget* list_;
    QLineEdit* name_;
    QLineEdit* first_;   // E ou A
    QLineEdit* second_;  // I
    QLineEdit* tension_ = nullptr;      // resistências do material (MPa)
    QLineEdit* compression_ = nullptr;
    QLineEdit* weight_ = nullptr;
    QLineEdit* poisson_ = nullptr;
    QLineEdit* weak_ = nullptr;     // inércia lateral e torção: só o cálculo 3D usa
    QLineEdit* torsion_ = nullptr;
    QComboBox* firstUnit_;
    QComboBox* secondUnit_ = nullptr;
    // Somente para seções.
    QFormLayout* form_ = nullptr;
    QComboBox* shape_ = nullptr;
    QComboBox* dimensionUnit_ = nullptr;
    static constexpr int kDimensions = 5;  // o perfil laminado W é o que tem mais
    QLineEdit* dimension_[kDimensions] = {};
    QLabel* result_ = nullptr;
    SectionPreview* preview_ = nullptr;
    int firstRow_ = 0;  // linha da primeira medida no formulário
};
}
