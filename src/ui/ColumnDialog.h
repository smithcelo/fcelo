#pragma once
#include "core/concrete/Column.h"
#include "ui/Document.h"

#include <QDialog>

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;
class QTextEdit;

namespace viga::ui {
class ColumnSectionDrawing;
class InteractionDrawing;

// Detalhamento de um pilar: os dados e as opções recalculam na hora; só
// "Salvar detalhamento" grava no projeto. Exige a estrutura calculada.
class ColumnDialog : public QDialog {
    Q_OBJECT
public:
    // elements deve ter passado por concrete::checkColumn.
    ColumnDialog(Document* document, std::vector<int> elements, QWidget* parent = nullptr);
    const concrete::ColumnDesign& design() const { return design_; }
    const concrete::BeamDetail& draft() const { return draft_; }
    int shownLance() const { return lance_; }

private:
    void recompute();
    void readParams();
    void showLance(int index);
    void showReport();
    void save();
    void remove();

    Document* document_;
    concrete::BeamDetail draft_;
    concrete::ColumnDesign design_;
    bool stored_ = false;
    int lance_ = 0;
    QLineEdit *fck_, *fyk_, *cover_, *gammaF_, *gammaC_, *gammaS_, *aggregate_;
    QComboBox* align_[2]{};
    QPushButton* passages_;
    QComboBox *phi_, *stirrup_, *barsB_, *barsH_;
    QTableWidget *lances_, *options_;
    ColumnSectionDrawing* section_;
    InteractionDrawing* interaction_;
    QTextEdit* report_;
    QLabel* status_;
    QPushButton* remove_;
};
}
