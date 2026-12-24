#pragma once
#include "core/drawing/Drawing.h"
#include "ui/Document.h"

#include <QDialog>
#include <QPointF>
#include <QSet>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;
class QTabWidget;
class QTextEdit;

namespace viga::ui {
// Planta, cortes e barras da escada: o mesmo desenho da prancha.
class StairView : public QWidget {
    Q_OBJECT
public:
    explicit StairView(QWidget* parent = nullptr);
    void show(const drawing::Drawing& drawing);
    void clear(const QString& why);

protected:
    void paintEvent(QPaintEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;

private:
    drawing::Drawing drawing_;
    QString why_;
    double zoom_ = 1;
    QPointF shift_, held_;
};

// Criar, alterar e excluir escadas e elevadores. Toda alteração vale no projeto na hora
// (Ctrl+Z desfaz).
class StairDialog : public QDialog {
    Q_OBJECT
public:
    explicit StairDialog(Document* document, QWidget* parent = nullptr);
    QSet<int> markedStairs() const;
    QSet<int> markedElevators() const;

private:
    QWidget* stairPage();
    QWidget* elevatorPage();
    bool number(QLineEdit* edit, double factor, double& out);
    bool readStair(model::Stair& stair, bool place);
    void loadStair(const model::Stair& stair);
    bool readElevator(model::Elevator& elevator);
    void loadElevator(const model::Elevator& elevator);
    void fillBays();
    void refresh();
    void showCurrent();
    void enableFields();
    void say(const QString& text) const;

    Document* document_;
    bool filling_ = false;
    int stair_ = 0, elevator_ = 0;  // os que estão no formulário
    std::vector<stairs::Bay> bays_;
    std::vector<std::array<model::NodeId, 4>> shafts_;
    QTabWidget* tabs_;
    // Escadas.
    QComboBox *bay_, *side_, *shape_, *turn_, *direction_, *carrier_, *material_, *phi_;
    QCheckBox *everywhere_, *beams_, *ground_;
    QLineEdit *node_, *dx_, *dy_, *rise_, *risers1_, *risers2_, *tread_, *start_, *end_, *width1_, *width2_, *landing_, *gap_,
        *thickness_, *finishes_, *live_, *psi2_, *cover_;
    QPushButton *fit_, *beam_;
    QTableWidget* table_;
    StairView* view_;
    QTextEdit* report_;
    // Elevadores.
    QComboBox *shaft_, *bearing_;
    QLineEdit *height_, *machine_, *suspended_, *capacity_, *impact_;
    QTableWidget* shaftTable_;
    QTextEdit* shaftReport_;
    QLabel* status_ = nullptr;
};
}
