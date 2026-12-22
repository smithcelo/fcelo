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

    // AnaliseDeVigas [projeto.viga] [--smoke-test captura.png]
    QStringList args = app.arguments().mid(1);
    QString screenshot;
    const int i = args.indexOf("--smoke-test");
    if (i >= 0 && i + 1 < args.size()) {
        screenshot = args.takeAt(i + 1);
        args.removeAt(i);
    }
    const bool opened = args.isEmpty() || window.openProject(args.first());
    if (!screenshot.isEmpty()) {
        QTimer::singleShot(1500, &app, [&window, screenshot, opened] {
            QDir().mkpath(QFileInfo(screenshot).absolutePath());
            const bool ok = opened && window.isVisible() && window.grab().save(screenshot);
            QCoreApplication::exit(ok ? 0 : 1);
        });
    }
    return app.exec();
}
