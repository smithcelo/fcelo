#pragma once
#include "core/solver/Solver.h"

#include <QString>
#include <QStringList>

namespace viga::ui {
// Relatório em HTML, nas unidades de exibição (kN, kN·m, mm, mrad).
QString resultsHtml(const solver::Results& results);
// Aviso em vermelho para cargas acima da crítica de flambagem.
QString overloadHtml(const solver::Stability& overload);
}
