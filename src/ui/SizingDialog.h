#pragma once
#include "core/sizing/Sizing.h"
#include "ui/Document.h"

#include <QDialog>
#include <map>
#include <vector>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;

namespace viga::ui {
// Os preços digitados valem enquanto o programa estiver aberto.
sizing::Prices& lastPrices();

// Sugere seções mais econômicas e reduz a poucos tipos. Mostra o consumo de agora e o
// sugerido; o usuário troca o que quiser e decide o que aplicar.
class SizingDialog : public QDialog {
    Q_OBJECT
public:
    explicit SizingDialog(Document* document, QWidget* parent = nullptr);
    enum Kind { Beams = 0, Columns = 1, Footings = 2 };
    const std::vector<sizing::Member>& members() const { return members_; }

private:
    bool readPrices();
    void suggest();
    void arrange();       // escolhe de novo, sem refazer os dimensionamentos
    void fillMembers();
    void fillFootings();
    void updateTotals();
    void apply();
    void clear();
    void clearTable();
    Kind kind() const;

    Document* document_;
    QSet<int> bars_, footings_;  // seleção ao abrir; vazia = todas
    sizing::Prices prices_;
    std::vector<sizing::Member> members_;
    std::map<int, model::Footing> standard_;
    bool filling_ = false;
    QComboBox *kind_, *types_;
    QCheckBox *keepWidth_, *detail_, *selected_;
    QLineEdit *concrete_, *steel_, *form_;
    QPushButton *run_, *apply_;
    QTableWidget* table_;
    QLabel *totals_, *status_;
};
}
