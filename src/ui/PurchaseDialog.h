#pragma once
#include "ui/Document.h"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QTableWidget;

namespace viga::ui {
// Preço de cada concreto, bitola, fôrma e alvenaria, já preenchidos com a tabela do estado escolhido,
// e o comprimento da barra que se compra. Só o que o usuário muda fica no projeto.
class PurchaseDialog : public QDialog {
    Q_OBJECT
public:
    explicit PurchaseDialog(Document* document, QWidget* parent = nullptr);

private:
    void edited(int row, int column);
    void repeatSteel();
    void fill(const concrete::Purchase& p);
    void mark(QTableWidget* table, int row, int column);
    void perBar(int row);
    bool collect(concrete::Purchase& next);
    bool apply();

    Document* document_;
    std::vector<std::string> materials_;           // uma linha cada
    std::vector<concrete::SteelKey> steel_;
    bool filling_ = false;
    QLineEdit *stock_, *useful_, *profile_;
    QComboBox *region_, *walls_;
    QCheckBox* typed_;
    QTableWidget *materialTable_, *steelTable_;
    QLabel* status_;
};
}
