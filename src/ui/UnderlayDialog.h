#pragma once
#include "ui/View3D.h"

#include <QDialog>
#include <optional>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;

namespace viga::ui {
// Plantas de arquitetura (DXF) atrás do desenho: piso, escala, posição e camadas. Fica aberta ao
// lado do desenho, porque escala e posição são acertadas clicando nele.
class UnderlayDialog : public QDialog {
    Q_OBJECT
public:
    UnderlayDialog(Document* document, View3D* view, QWidget* parent = nullptr);
    bool add(QString path = {});  // vazio: pergunta

private:
    void refresh();
    void fillLayers();
    int current() const;
    std::optional<double> levelOf(const QString& text) const;
    void setLevel(const QString& text);
    void pick(const QString& hint, std::function<void(model::Point3)> done);
    void measure();
    void applyScale();
    void align();
    void applyPosition();
    std::optional<double> read(QLineEdit* edit);

    Document* document_;
    View3D* view_;
    bool filling_ = false;
    std::optional<model::Point3> first_, second_, anchor_;
    QListWidget *plans_, *layers_;
    QComboBox *level_, *unit_;
    QPushButton *replace_, *remove_, *measure_, *applyScale_, *align_, *applyPosition_, *turn_;
    QLineEdit *distance_, *x_, *y_, *filter_;
    QLabel *status_, *scale_;
    QWidget* body_;
};
}
