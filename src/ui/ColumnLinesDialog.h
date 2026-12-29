#pragma once
#include "ui/View3D.h"

#include <QDialog>
#include <array>
#include <map>

class QCheckBox;
class QComboBox;
class QLabel;
class QListWidget;
class QPushButton;
class QTableWidget;
class QToolButton;

namespace viga::ui {
// Pilares do térreo ao topo, numa janela só: a seção de cada trecho, quem segue o de baixo e o
// alinhamento onde a seção muda. Fica aberta ao lado do desenho, que mostra a face alinhada.
class ColumnLinesDialog : public QDialog {
    Q_OBJECT
public:
    ColumnLinesDialog(Document* document, View3D* view, QWidget* parent = nullptr);
    QSet<int> chosen() const;  // números dos pilares (a barra mais baixa)

protected:
    void showEvent(QShowEvent*) override;
    void hideEvent(QHideEvent*) override;

private:
    void refresh();
    void fromDrawing();  // a seleção do desenho escolhe na lista
    void showChosen();
    void fillTable();
    void fillAlignment();
    void marks();
    std::vector<const building::ColumnLine*> lines() const;
    QString nameOf(const building::ColumnLine& line) const;

    Document* document_;
    View3D* view_;
    bool filling_ = false;
    QComboBox* place_;
    QListWidget* list_;
    QTableWidget* table_;
    QCheckBox* carry_;
    QPushButton *link_, *unlink_, *use_;
    std::map<std::array<int, 2>, QToolButton*> grid_;
    QLabel *advice_, *state_;
    class ColumnPlan* plan_;
};
QString placeName(building::Place place);
}
