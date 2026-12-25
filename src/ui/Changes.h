#pragma once
#include "ui/Document.h"

#include <QDialog>
#include <QString>
#include <vector>

namespace viga::ui {
// O que as regras de armação da 0.36.0 e da 0.37.0 mudaram em cada peça já detalhada, e por quê.
struct Change {
    enum class Level { Fails, Safety, Steel };  // reprovou; correção contra a segurança; só a armação
    Level level = Level::Steel;
    int detail = 0;
    QString piece, what, why;
};
// rules: as regras com que o arquivo foi gravado (Project::rules); 0 traz as mudanças de todas as versões.
std::vector<Change> changesOf(const Document& document, int rules = 0);

class ChangesDialog : public QDialog {
    Q_OBJECT
public:
    explicit ChangesDialog(const Document& document, QWidget* parent = nullptr);
    int count() const { return count_; }

signals:
    void goTo(int detail);

private:
    int count_ = 0;
};
}
