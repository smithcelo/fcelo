#pragma once
#include <QLineEdit>

#include <functional>
#include <vector>

class QCompleter;
class QStringListModel;

namespace viga::ui {
// Busca de peças (V3, P2, L1, N12) e de comandos, pelo começo ou por um pedaço do nome.
class SearchBox : public QLineEdit {
public:
    struct Entry {
        QString text;
        std::function<void()> run;
    };
    SearchBox(std::function<std::vector<Entry>()> entries, std::function<void()> leave, QWidget* parent = nullptr);
    void open();
    // O nome igual vale mais que o que começa assim, que vale mais que o que só contém.
    bool run(const QString& text);

protected:
    void focusInEvent(QFocusEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    void collect();
    void later(const QString& text);
    std::function<std::vector<Entry>()> source_;
    std::function<void()> leave_;
    std::vector<Entry> entries_;
    QStringListModel* names_;
    QString waiting_;
};
}
