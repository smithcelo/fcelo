#include "ui/DetailDialog.h"
#include "ui/MainWindow.h"

#include <QDockWidget>
#include <QTabWidget>

#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <QTimer>

#include <cstdio>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    app.setApplicationName("SIGMA");
    app.setApplicationDisplayName("SIGMA");
    viga::ui::MainWindow window(QCoreApplication::applicationDirPath() + "/audit");
    window.show();

    // SIGMA [projeto.viga] [--smoke-test captura.png]
    QStringList args = app.arguments().mid(1);
    QString screenshot;
    const int i = args.indexOf("--smoke-test");
    if (i >= 0 && i + 1 < args.size()) {
        screenshot = args.takeAt(i + 1);
        args.removeAt(i);
    }
    // Recentes, janela e recuperação; o teste de fumaça não toca nos dados do usuário.
    if (screenshot.isEmpty())
        window.enableSession(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation));
    const bool opened = args.isEmpty() || window.openProject(args.first());
    if (!screenshot.isEmpty()) {
        // Com um projeto, o teste também calcula: o pacote precisa chegar aos resultados.
        const bool spatial = opened && window.document()->model().spatial();
        const bool solved = args.isEmpty() || (opened && window.document()->analyze());
        QTimer::singleShot(1500, &app, [&window, screenshot, opened, solved, spatial] {
            QDir().mkpath(QFileInfo(screenshot).absolutePath());
            bool ok = opened && solved && window.isVisible() && window.grab().save(screenshot);
            // Precisa caber numa tela de 1366 pontos. Só o programa de verdade diz: os testes usam outra letra.
            const int width = window.minimumSizeHint().width();
            std::fprintf(stderr, "largura minima da janela: %d\n", width);
            ok = ok && width <= 1300;
            // Estrutura 3D: também uma planta e uma elevação.
            if (ok && spatial) {
                using Show = viga::ui::Canvas3D::Show;
                const QFileInfo file(screenshot);
                const QString base = file.absolutePath() + "/" + file.completeBaseName();
                double top = 0;
                for (const auto& [id, n] : window.document()->model().nodes()) top = std::max(top, n.y);
                for (auto [show, level, suffix] : {std::tuple{Show::Plan, top, "-planta.png"},
                                                   std::tuple{Show::ElevationY, 0.0, "-elevacao.png"}}) {
                    window.view3d()->canvas()->setShow(show, level);
                    QCoreApplication::processEvents();
                    ok = ok && window.grab().save(base + suffix);
                }
                // Os diagramas sobre a isométrica: momentos e normal.
                window.view3d()->canvas()->setShow(Show::All);
                for (auto [action, suffix] : {std::pair{"plotMoment", "-momentos.png"},
                                              std::pair{"plotAxial", "-normal.png"}}) {
                    window.findChild<QAction*>(action)->trigger();
                    window.view3d()->canvas()->fit();
                    QCoreApplication::processEvents();
                    ok = ok && window.grab().save(base + suffix);
                }
                window.findChild<QAction*>("plotStructure")->trigger();
                // As tabelas do cálculo 3D, ampliadas.
                auto* dock = window.findChild<QDockWidget*>("messagesDock");
                window.view3d()->canvas()->setShow(Show::All);
                window.resizeDocks({dock}, {420}, Qt::Vertical);
                QCoreApplication::processEvents();
                ok = ok && window.document()->spatialResults().has_value() &&
                     window.grab().save(base + "-resultados.png");
            }
            if (ok && window.document()->results()) {
                const QFileInfo file(screenshot);
                const QString base = file.absolutePath() + "/" + file.completeBaseName();
                for (auto [plot, suffix] : {std::pair{viga::ui::Plot::Shear, "-dec.png"},
                                            std::pair{viga::ui::Plot::Moment, "-dmf.png"},
                                            std::pair{viga::ui::Plot::Axial, "-den.png"},
                                            std::pair{viga::ui::Plot::Deformed, "-elastica.png"},
                                            std::pair{viga::ui::Plot::Rotation, "-rotacoes.png"}}) {
                    ok = ok && window.showPlot(plot);
                    QCoreApplication::processEvents();
                    ok = ok && window.grab().save(base + suffix);
                }
                if (ok && !window.document()->results()->modes.empty()) {
                    ok = window.showPlot(viga::ui::Plot::Buckling);
                    QCoreApplication::processEvents();
                    ok = ok && window.grab().save(base + "-flambagem.png");
                }
                // Projeto com viga detalhada: a visão geral e a janela da primeira viga.
                if (ok && !window.document()->model().details().empty()) {
                    ok = window.showPlot(viga::ui::Plot::Detailing);
                    QCoreApplication::processEvents();
                    ok = ok && window.grab().save(base + "-situacao.png");
                    viga::ui::DetailDialog dialog(window.document(),
                                                  window.document()->model().details().begin()->second.elements,
                                                  &window);
                    dialog.show();
                    QCoreApplication::processEvents();
                    ok = ok && dialog.design().ok() && dialog.grab().save(base + "-detalhe.png");
                    dialog.close();
                    // A aba do quantitativo, ampliada.
                    auto* tabs = window.findChild<QTabWidget*>("bottomTabs");
                    auto* dock = window.findChild<QDockWidget*>("messagesDock");
                    tabs->setCurrentWidget(window.findChild<QWidget*>("takeoff"));
                    window.resizeDocks({dock}, {420}, Qt::Vertical);
                    QCoreApplication::processEvents();
                    ok = ok && window.grab().save(base + "-quantitativo.png");
                }
            }
            QCoreApplication::exit(ok ? 0 : 1);
        });
    }
    return app.exec();
}
