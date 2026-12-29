#pragma once
#include "ui/Pending.h"

#include <functional>

class QComboBox;
class QLabel;
class QTableWidget;

namespace viga::ui {
// Os números principais de cada peça numa tabela que se ordena; o clique leva até a peça.
class ResultsTable : public QWidget {
public:
    enum Kind { Beams, Columns, Others, Slabs, Footings, Reactions };
    ResultsTable(Document* document, std::function<void(const Pending&)> go, QWidget* parent = nullptr);
    void refresh();

private:
    Document* document_;
    std::function<void(const Pending&)> go_;
    QComboBox* kind_;
    QLabel* what_;
    QTableWidget* table_;
};
}
