#pragma once
#include "ui/Document.h"

#include <QDialog>
#include <vector>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;

namespace viga::ui {
// Pavimento-tipo: qual piso é o modelo, onde ele se repete e o que muda em cada um para ficar igual.
class FloorTypeDialog : public QDialog {
    Q_OBJECT
public:
    explicit FloorTypeDialog(Document* document, QWidget* parent = nullptr);

protected:
    void showEvent(QShowEvent* event) override {
        QDialog::showEvent(event);
        refresh();
    }

private:
    void refresh();
    void fillTable();
    std::vector<double> marked() const;
    int currentType() const;

    Document* document_;
    bool filling_ = false;
    QComboBox *source_, *type_;
    QTableWidget* table_;
    QLineEdit* name_;
    QPushButton *make_, *detach_, *remove_;
    QCheckBox* steel_;
    QLabel* status_;
};
}
