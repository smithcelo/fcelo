#pragma once
#include "core/works/Fields.h"
#include "ui/Document.h"

#include <QDialog>
#include <vector>

class QCheckBox;
class QComboBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QTableWidget;
class QTabWidget;
class QTextEdit;

namespace viga::ui {
class StairView;

// Uma página: a lista das peças de um tipo, os dados, o desenho e o cálculo. O que se digita aparece
// na hora como prévia; só entra no projeto ao criar ou aplicar.
class WorkPage : public QWidget {
    Q_OBJECT
public:
    WorkPage(Document* document, model::WorkKind kind, QWidget* parent = nullptr);
    void refresh();
    void show(int id);  // 0 = peça nova
    int current() const { return current_; }
    int count() const;

signals:
    void said(const QString& text);

private:
    bool read(model::Work& work, bool quiet = false);
    void load(const model::Work& work);
    void preview();
    void enable();
    void store(bool fresh);
    void suggest();
    void takeColumn();
    model::Work blank() const;
    QWidget* editorOf(const std::string& key) const;

    Document* document_;
    model::WorkKind kind_;
    int current_ = 0;
    bool filling_ = false;
    std::vector<std::pair<works::Field, QWidget*>> editors_;  // o ponteiro do campo não é usado
    QComboBox *material_, *direction_;
    QLineEdit *node_, *dx_, *dy_, *dz_, *cover_;
    QCheckBox* deliver_ = nullptr;
    QTableWidget* table_;
    StairView* view_;
    QTextEdit* report_;
};

// Muros de arrimo, reservatórios e consolos (Ctrl+Z desfaz).
class WorkDialog : public QDialog {
    Q_OBJECT
public:
    explicit WorkDialog(Document* document, QWidget* parent = nullptr);
    WorkPage* page(model::WorkKind kind) const { return pages_[static_cast<std::size_t>(kind)]; }

private:
    void refresh();
    Document* document_;
    std::array<WorkPage*, 3> pages_{};
    QTabWidget* tabs_;
    QLabel* status_;
};
}
