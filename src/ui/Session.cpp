#include "ui/Session.h"
#include "ui/Document.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>
#include <QTimer>
#include <QUuid>

#include <algorithm>

namespace viga::ui {
namespace {
QString beside(const QString& copy, const char* suffix) {
    return copy.left(copy.size() - 5) + suffix;  // troca ".viga"
}
}

Session::Session(const QString& dir, Document* document, QObject* parent)
    : QObject(parent), document_(document), dir_(dir + "/recuperacao"),
      id_(QUuid::createUuid().toString(QUuid::WithoutBraces)), settings_(dir + "/sigma.ini", QSettings::IniFormat) {
    QDir().mkpath(dir_);
    lock_ = std::make_unique<QLockFile>(beside(copyFile(), ".lock"));
    lock_->setStaleLockTime(0);  // só é velho o de um programa que não está mais rodando
    lock_->tryLock(0);
    auto* timer = new QTimer(this);
    timer->setInterval(kEverySeconds * 1000);
    connect(timer, &QTimer::timeout, this, &Session::keep);
    timer->start();
    connect(document_, &Document::changed, this, [this] {
        if (document_->isModified()) pending_ = true;
        else drop();
    });
}

Session::~Session() = default;

QString Session::copyFile() const { return dir_ + "/" + id_ + ".viga"; }

void Session::keep() {
    if (!pending_ || !document_->isModified()) return;
    if (!document_->writeCopy(copyFile())) return;
    QSaveFile info(beside(copyFile(), ".json"));
    if (!info.open(QIODevice::WriteOnly)) return;
    info.write(QJsonDocument(QJsonObject{{"original", document_->filePath()},
                                         {"when", QDateTime::currentDateTime().toString(Qt::ISODate)}})
                   .toJson());
    if (info.commit()) pending_ = false;
}

void Session::drop() {
    pending_ = false;
    QFile::remove(copyFile());
    QFile::remove(beside(copyFile(), ".json"));
}

std::vector<Session::Recovery> Session::orphans() const {
    std::vector<Recovery> out;
    for (const QFileInfo& file : QDir(dir_).entryInfoList({"*.viga"}, QDir::Files)) {
        if (file.completeBaseName() == id_) continue;
        // Outra janela aberta agora segura a sua trava: a cópia dela não é órfã.
        QLockFile other(beside(file.absoluteFilePath(), ".lock"));
        other.setStaleLockTime(0);
        if (!other.tryLock(0)) continue;
        other.unlock();
        Recovery item{file.absoluteFilePath(), {}, file.lastModified()};
        QFile info(beside(item.file, ".json"));
        if (info.open(QIODevice::ReadOnly)) {
            const auto json = QJsonDocument::fromJson(info.readAll()).object();
            item.original = json.value("original").toString();
            const auto when = QDateTime::fromString(json.value("when").toString(), Qt::ISODate);
            if (when.isValid()) item.when = when;
        }
        out.push_back(item);
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.when > b.when; });
    return out;
}

void Session::erase(const Recovery& item) {
    QFile::remove(item.file);
    QFile::remove(beside(item.file, ".json"));
    QFile::remove(beside(item.file, ".lock"));
}

QStringList Session::recent() const { return settings_.value("recent").toStringList(); }

void Session::remember(const QString& path) {
    if (path.isEmpty()) return;
    const QString full = QFileInfo(path).absoluteFilePath();
    QStringList list = recent();
    list.removeAll(full);
    list.prepend(full);
    while (list.size() > kRecent) list.removeLast();
    settings_.setValue("recent", list);
    settings_.sync();
}

void Session::forget(const QString& path) {
    QStringList list = recent();
    list.removeAll(path);
    settings_.setValue("recent", list);
    settings_.sync();
}
}
