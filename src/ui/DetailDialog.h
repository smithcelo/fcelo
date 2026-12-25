#pragma once
#include "core/concrete/Design.h"
#include "ui/Document.h"

#include <QDialog>

class QComboBox;
class QLineEdit;
class QTableWidget;
class QTextEdit;
class QLabel;
class QPushButton;

namespace viga::ui {
class BeamElevation;
class SectionDrawing;

// Detalhamento de uma viga: os dados e as opções de bitola recalculam na hora;
// só "Salvar detalhamento" grava no projeto. Exige a estrutura calculada.
class DetailDialog : public QDialog {
    Q_OBJECT
public:
    // elements deve ter passado por concrete::checkBeam.
    DetailDialog(Document* document, std::vector<int> elements, QWidget* parent = nullptr);
    const concrete::Design& design() const { return design_; }
    const concrete::BeamDetail& draft() const { return draft_; }
    BeamElevation* elevation() { return elevation_; }
    SectionDrawing* section() { return section_; }

private:
    void recompute();
    void readParams();
    // Cada par é a bitola e a segunda, 0 se não há.
    using Pair = std::pair<double, double>;
    void fillOptions(QTableWidget* table, const std::vector<concrete::Option>& options, Pair chosen, Pair used,
                     bool stirrups);
    void fillSeconds();
    void showNodes();
    void showReport();
    void save();
    void remove();

    Document* document_;
    concrete::BeamDetail draft_;
    concrete::Design design_;
    bool stored_ = false;
    QLineEdit *fck_, *fyk_, *cover_, *gammaF_, *gammaC_, *gammaS_, *aggregate_, *camber_, *vibrator_, *drop_;
    QComboBox *bars_, *spacing_, *mixed_ = nullptr, *second_[2]{};
    QTableWidget *bottom_, *top_, *stirrups_;
    BeamElevation* elevation_;
    SectionDrawing* section_;
    QTextEdit* report_;
    QLabel* status_;
    QPushButton *remove_, *torsion_, *nodes_;
};
}
