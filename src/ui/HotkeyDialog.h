#pragma once
#include <QDialog>
#include <functional>

class QAction;
class QLabel;
class QKeySequenceEdit;
class QLineEdit;
class QPushButton;
class QStackedWidget;
class QTabWidget;
class QTreeWidget;
class QTreeWidgetItem;

namespace viga::ui {
class Hotkeys;

// Os comandos do programa em abas por grupo. Em cada aba, primeiro os que têm tecla e depois os que não têm, em ordem alfabética.
class HotkeyDialog : public QDialog {
    Q_OBJECT
public:
    explicit HotkeyDialog(Hotkeys* hotkeys, QWidget* parent = nullptr);
    // Pergunta se pode tirar a tecla do outro comando; os testes substituem.
    std::function<bool(const QString&)> confirm;

private:
    void fill();                               // as abas e o resultado da busca
    void fillList(QTreeWidget* list, const QString& group, const QString& wanted);
    QTreeWidget* current() const;
    QAction* chosen() const;
    void follow();                             // a linha escolhida vai para os campos de baixo
    void apply(bool clear);
    void usual();
    void hint();
    void say(const QString& text, bool wrong = false);

    Hotkeys* hotkeys_;
    QLineEdit* search_;
    QStackedWidget* pages_;
    QTabWidget* tabs_;
    QTreeWidget* found_;
    QLabel *name_, *status_;
    QKeySequenceEdit* key_;
    QPushButton *save_, *remove_, *usual_, *all_;
    bool filling_ = false;
};
}
