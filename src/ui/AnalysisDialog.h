#pragma once
#include "ui/Document.h"

#include <QDialog>

class QLabel;
class QLineEdit;
class QSpinBox;

namespace viga::ui {
// Imperfeições iniciais e incrementos de carga.
class AnalysisDialog : public QDialog {
    Q_OBJECT
public:
    explicit AnalysisDialog(Document* document, QWidget* parent = nullptr);

private:
    void apply();

    Document* document_;
    QLineEdit *plumb_, *bow_;
    QSpinBox* steps_;
    QLabel* error_;
};
}
