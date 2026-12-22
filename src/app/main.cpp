#include "ui/MainWindow.h"

#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QTimer>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    app.setApplicationName("AnaliseDeVigas");
    viga::ui::MainWindow window(QCoreApplication::applicationDirPath() + "/audit");
    window.show();

    // Uso em testes do pacote: --smoke-test arquivo.png
    const QStringList args = app.arguments();
    const int i = args.indexOf("--smoke-test");
    if (i >= 0 && i + 1 < args.size()) {
        const QString file = args[i + 1];
        QTimer::singleShot(1500, &app, [&window, file] {
            QDir().mkpath(QFileInfo(file).absolutePath());
            const bool ok = window.isVisible() && window.grab().save(file);
            QCoreApplication::exit(ok ? 0 : 1);
        });
    }
    return app.exec();
}
