#pragma once
#include "ui/Document.h"

#include <QDialog>
#include <optional>

class QComboBox;
class QLabel;
class QLineEdit;

namespace viga::ui {
// Gerador de pórticos: vãos, pavimentos, apoios, propriedades e cargas.
class FrameDialog : public QDialog {
    Q_OBJECT
public:
    explicit FrameDialog(Document* document, QWidget* parent = nullptr);
    // Lista de medidas em metros: "5; 4,5; 3x6" vale 5, 4,5, 6, 6, 6.
    static std::optional<std::vector<double>> parseList(const QString& text);

signals:
    void generated();

private:
    void generate();

    Document* document_;
    QLineEdit *spans_, *heights_, *beamLoad_, *floorForce_;
    QComboBox *base_, *material_, *column_, *beam_;
    QLabel* error_;
};
}
