#pragma once
#include <QHash>
#include <QKeySequence>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

#include <array>
#include <utility>

class QAction;
class QSettings;
class QAbstractButton;

namespace viga::ui {
// As teclas dos comandos: o grupo de cada um, a tecla de fábrica, as trocas do usuário e onde elas ficam guardadas.
class Hotkeys : public QObject {
public:
    struct Command {
        QAction* action = nullptr;
        QString group;
        QList<QKeySequence> usual;  // de fábrica
    };
    // Tecla que o desenho usa por conta própria e que nenhum comando pode tomar.
    struct Fixed {
        QKeySequence key;
        QString group, text;
    };

    // owner: a janela; valem as ações com nome que ela tem agora.
    explicit Hotkeys(QWidget* owner);

    static QStringList groups();                     // na ordem das abas
    static QStringList known();                      // todos os nomes classificados
    static QString groupOf(const QString& command);  // vazio: comando que ninguém classificou
    static QString label(const QAction* action);     // o texto, sem a tecla nem o &
    static QString shown(const QList<QKeySequence>& keys);  // "Ctrl+Y ou Ctrl+Shift+Z"
    const QList<Command>& commands() const { return commands_; }
    const QList<Fixed>& fixed() const { return fixed_; }

    bool changed(const QAction* action) const;
    QAction* user(const QKeySequence& key, const QAction* except = nullptr) const;  // quem usa a tecla
    QString refusal(const QKeySequence& key) const;  // motivo para não aceitar; vazio: serve
    // Troca a tecla; vazia, tira. Quem usava a tecla fica sem ela.
    void assign(QAction* action, const QKeySequence& key);
    void restore(QAction* action);  // a de fábrica; toma de volta se outro comando a usa
    void restoreAll();
    // Lê e passa a gravar as trocas aqui.
    void attach(QSettings* settings);

private:
    void set(QAction* action, const QList<QKeySequence>& keys);
    void hints(QAction* action);  // a tecla escrita no botão e na dica
    void save(const QAction* action);
    const Command* find(const QAction* action) const;

    QList<Command> commands_;
    QList<Fixed> fixed_;
    struct Hint {
        QString text, icon, tip;
        QList<std::pair<QAbstractButton*, std::array<QString, 2>>> buttons;  // texto e dica de quem mostra a mesma tecla
    };
    QHash<const QAction*, Hint> hints_;
    QSettings* settings_ = nullptr;
};
}
