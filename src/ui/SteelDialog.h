#pragma once
#include "ui/Document.h"

#include <QDialog>
#include <optional>

class QCheckBox;
class QComboBox;
class QLabel;
class QFormLayout;
class QLineEdit;
class QPushButton;
class QTableWidget;
class QTextEdit;

namespace viga::ui {
class StairView;
// Barras de aço (NBR 8800): quanto cada uma usa do que resiste, os dados do travamento e o perfil mais leve que atende.
class SteelDialog : public QDialog {
    Q_OBJECT
public:
    explicit SteelDialog(Document* document, QWidget* parent = nullptr);

private:
    void refresh();
    void showCurrent();
    QSet<int> marked() const;  // barras das linhas marcadas
    void applyRules(bool automatic);
    void swap();
    void suggest(Document::Grouping grouping);
    void applySuggestion();
    void said(const QString& text, int tone = 0);  // 1: bom; -1: ruim

    Document* document_;
    bool filling_ = false;
    std::optional<Document::SteelSizing> sizing_;
    QComboBox *filter_, *profile_;
    QCheckBox *selected_, *braced_, *sheeted_, *centred_, *tie_;
    QLineEdit *lx_, *ly_, *lb_, *net_;
    // Viga mista.
    QCheckBox *mixed_, *alongDeck_, *shored_;
    QLineEdit *deck_, *pitch_, *studs_, *camber_;
    QComboBox* stud_;
    QFormLayout* mixedForm_;
    StairView* view_;
    QTableWidget* table_;
    QTextEdit* report_;
    QLabel *summary_, *status_;
    QPushButton *apply_, *calculate_;
};
}
