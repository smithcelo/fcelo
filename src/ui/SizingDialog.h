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
// Preços para comparar seções: os do projeto e da tabela do estado (Analisar > Preços). O que se
// digita nas janelas vale enquanto o programa estiver aberto e os preços do projeto forem os mesmos.
sizing::StartingPrices& sessionPrices(const Document& document);
// "SINAPI, novembro de 2026, São Paulo", ou o aviso de que são só valores de partida.
QString pricesOrigin(const sizing::StartingPrices& prices);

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
    double& formPrice();  // a do tipo de peça escolhido
    void showForm();
    sizing::Prices prices_;
    std::vector<sizing::Member> members_;
    std::map<int, model::Footing> standard_;
    bool filling_ = false;
    QComboBox *kind_, *types_;
    QCheckBox *keepWidth_, *detail_, *selected_;
    QLineEdit *concrete_, *steel_, *form_;
    QPushButton *run_, *apply_;
    QTableWidget* table_;
    QLabel *totals_, *status_, *formLabel_;
};
}
