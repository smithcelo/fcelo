#pragma once
#include "core/concrete/Column.h"
#include "core/concrete/Design.h"
#include "core/concrete/Takeoff.h"
#include "core/solver/Solver.h"
#include "core/solver/Spatial.h"

#include <QString>
#include <QStringList>

namespace viga::ui {
// Relatório em HTML, nas unidades de exibição (kN, kN·m, mm, mrad).
QString resultsHtml(const model::StructuralModel& model, const solver::Results& results);
QString spatialResultsHtml(const model::StructuralModel& model, const solver::Results3d& results);
// Resumo das vigas detalhadas (vazio se não houver nenhuma).
QString detailsHtml(const model::StructuralModel& model, const std::map<int, concrete::Design>& designs);
QString columnsHtml(const model::StructuralModel& model, const std::map<int, concrete::ColumnDesign>& designs);
// Aba de quantitativo: volume por material e aço por bitola.
QString takeoffHtml(const model::StructuralModel& model, const std::map<int, concrete::Design>& designs,
                    const std::map<int, concrete::ColumnDesign>& columns = {});
// Frequências naturais, períodos e massa mobilizada por modo.
QString vibrationHtml(const solver::Vibration& vibration);
// Aviso em vermelho para cargas acima da crítica de flambagem.
QString overloadHtml(const model::StructuralModel& model, const solver::Stability& overload);
}
