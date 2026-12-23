#pragma once
#include "ui/Document.h"

#include <QDialog>

class QLabel;
class QLineEdit;
class QTableWidget;

namespace viga::ui {
// Preço de cada concreto e de cada bitola de aço, e o comprimento da barra que se compra.
// Os preços ficam no projeto.
class PurchaseDialog : public QDialog {
    Q_OBJECT
public:
    explicit PurchaseDialog(Document* document, QWidget* parent = nullptr);

private:
    void edited(int row, int column);
    void repeatSteel();
    bool apply();

    Document* document_;
    std::vector<std::string> materials_;           // uma linha cada
    std::vector<concrete::SteelKey> steel_;
    bool filling_ = false;
    QLineEdit *stock_, *useful_;
    QTableWidget *materialTable_, *steelTable_;
    QLabel* status_;
};
}
