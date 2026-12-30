#pragma once
#include "core/works/Fields.h"
#include "ui/Document.h"

#include <QDialog>
#include <vector>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;
class QTextEdit;
class QVBoxLayout;

namespace viga::ui {
class StairView;

// Ligações das barras de aço: a lista, os dados, o desenho e o cálculo. O que se digita aparece como prévia; só entra
// no projeto ao criar ou aplicar.
class JointDialog : public QDialog {
    Q_OBJECT
public:
    explicit JointDialog(Document* document, QWidget* parent = nullptr);
    void show(int id);  // 0 = ligação nova
    using QDialog::show;
    int current() const { return current_; }

private:
    void refresh();
    void build(model::JointKind kind);  // os campos do tipo
    void load(const model::Joint& joint);
    bool read(model::Joint& joint, bool quiet = false);
    void preview();
    void store(bool fresh);
    void suggest();
    void createAll();
    void applyToMarked();
    void said(const QString& text, int tone = 0);
    model::Joint blank() const;

    Document* document_;
    int current_ = 0;
    bool filling_ = false;
    model::JointKind built_ = model::JointKind::Tab;
    std::vector<std::pair<works::Field, QWidget*>> editors_;  // o ponteiro do campo não é usado
    QComboBox* kind_;
    QLineEdit *node_, *bar_;
    QCheckBox* keep_;
    QWidget* fields_ = nullptr;
    QVBoxLayout* side_;
    QTableWidget* table_;
    StairView* view_;
    QTextEdit* report_;
    QLabel *summary_, *status_;
    QPushButton* calculate_;
};
}
