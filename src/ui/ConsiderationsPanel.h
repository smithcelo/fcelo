#pragma once
#include "core/solver/Options.h"

#include <QWidget>

#include <functional>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QVBoxLayout;

namespace viga::ui {
class Document;

// Tudo o que o cálculo leva ou não em conta, num lugar só, com uma frase sobre cada escolha.
class ConsiderationsPanel : public QWidget {
public:
    struct Hooks {
        // Altera as opções e, se já havia resultado, calcula de novo.
        std::function<void(const std::function<void(solver::Options&)>&)> change;
        std::function<void(solver::AnalysisType)> analysis;
        std::function<void(const char*)> run;  // ação da janela, pelo nome
    };
    ConsiderationsPanel(Document* document, Hooks hooks, QWidget* parent = nullptr);
    void refresh();

private:
    Document* document_;
    Hooks hooks_;
    QCheckBox *soil_, *weight_, *combinations_, *alternate_, *diaphragm_, *mesh_, *edges_, *width_, *physical_, *shared_, *frames_, *strain_, *tee_;
    QLabel *soilHint_, *sharedHint_, *framesHint_, *strainHint_, *joints_, *torsion_;
    QPushButton* footings_;
    QComboBox* type_;
    QLineEdit *deflection_, *heat_, *shrinkage_;
};
}
