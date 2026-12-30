// Tempos que o usuário sente, medidos em cada versão: abrir, calcular (até a tela atualizar) e girar com tudo ligado.
// Uso: times arquivo.viga [arquivo.viga ...]. Compile e rode as duas versões na mesma máquina para comparar.
#include "ui/Canvas3D.h"
#include "ui/MainWindow.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QMouseEvent>
#include <algorithm>
#include <cstdio>
#include <memory>
#include <vector>

using viga::ui::Canvas3D;

namespace {
double median(std::vector<double> all) {
    std::sort(all.begin(), all.end());
    return all[all.size() / 2];
}
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    std::printf("%-44s %10s %12s %12s %12s\n", "projeto", "abrir (s)", "calcular (s)", "girar (ms)", "pior (ms)");
    for (int k = 1; k < argc; ++k) {
        std::vector<double> open, solve, turn;
        for (int round = 0; round < 3; ++round) {
            viga::ui::MainWindow w{"inexistente"};
            w.confirmDiscard = [] { return true; };
            w.document()->confirm = [](const QString&) { return true; };
            w.resize(1920, 1000);
            w.show();
            QApplication::processEvents();
            QElapsedTimer clock;
            clock.start();
            if (!w.document()->open(QString::fromUtf8(argv[k]))) return std::printf("não abriu: %s\n", argv[k]), 1;
            QApplication::processEvents(), w.grab();
            open.push_back(clock.nsecsElapsed() / 1e9);
            clock.restart();
            w.document()->analyze();
            QApplication::processEvents(), w.grab();
            solve.push_back(clock.nsecsElapsed() / 1e9);
            if (round) continue;
            w.setSpatialView(true);
            auto* view = w.findChild<Canvas3D*>();
            view->setDiagrams(15), view->setShowLoads(true), view->setShowReactions(true), view->setSolids(Canvas3D::AllSolids);
            view->fit();
            QApplication::processEvents(), view->grab();
            const auto send = [&](QEvent::Type type, QPointF at, Qt::MouseButton button, Qt::MouseButtons held) {
                QMouseEvent e(type, at, view->mapToGlobal(at), button, held, Qt::NoModifier);
                QApplication::sendEvent(view, &e);
            };
            send(QEvent::MouseButtonPress, {500, 300}, Qt::RightButton, Qt::RightButton);
            for (int i = 1; i <= 40; ++i) {
                clock.restart();
                send(QEvent::MouseMove, {500 + 6.0 * i, 300 + (i % 7) * 3.0}, Qt::NoButton, Qt::RightButton);
                view->grab();
                turn.push_back(clock.nsecsElapsed() / 1e6);
            }
            send(QEvent::MouseButtonRelease, {740, 310}, Qt::RightButton, Qt::NoButton);
        }
        QString name = QString::fromUtf8(argv[k]).section('/', -1);
        std::printf("%-44s %10.2f %12.2f %12.1f %12.1f\n", name.toUtf8().constData(), median(open), median(solve), median(turn), *std::max_element(turn.begin(), turn.end()));
        std::fflush(stdout);
    }
}
