#pragma once
#include <QDateTime>
#include <QObject>
#include <QSettings>
#include <QString>
#include <QStringList>

#include <memory>
#include <vector>

class QLockFile;

namespace viga::ui {
class Document;

// O que o programa lembra entre uma vez e outra: projetos recentes, a janela e a cópia de
// recuperação do que ainda não foi salvo. Nada disso altera o arquivo do usuário.
class Session : public QObject {
public:
    static constexpr int kRecent = 8;
    static constexpr int kEverySeconds = 60;
    Session(const QString& dir, Document* document, QObject* parent = nullptr);
    ~Session() override;

    QStringList recent() const;  // o mais novo primeiro
    void remember(const QString& path);
    void forget(const QString& path);
    QSettings& settings() { return settings_; }

    // Grava a cópia agora, se há alteração que ainda não está nela.
    void keep();
    // Apaga a cópia desta janela: o projeto foi salvo, descartado ou fechado.
    void drop();
    QString copyFile() const;

    // Cópias deixadas por uma vez em que o programa não fechou direito.
    struct Recovery {
        QString file, original;  // original vazio: projeto que nunca foi salvo
        QDateTime when;
    };
    std::vector<Recovery> orphans() const;  // a mais nova primeiro
    static void erase(const Recovery& item);

private:
    Document* document_;
    QString dir_, id_;
    mutable QSettings settings_;
    std::unique_ptr<QLockFile> lock_;
    bool pending_ = false;  // há alteração ainda não copiada
};
}
