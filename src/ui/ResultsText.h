#pragma once
#include "core/combinations/Combinations.h"
#include "core/concrete/Column.h"
#include "core/concrete/Design.h"
#include "core/concrete/Takeoff.h"
#include "core/slabs/SlabDesign.h"
#include "core/solver/Solver.h"
#include "core/solver/Spatial.h"

#include <QString>
#include <QStringList>

namespace viga::ui {
// Relatório em HTML, nas unidades de exibição (kN, kN·m, mm, mrad).
QString resultsHtml(const model::StructuralModel& model, const solver::Results& results);
QString spatialResultsHtml(const model::StructuralModel& model, const solver::Results3d& results);
// Combinações usadas, envoltória por barra e nos apoios, γz e deslocamento do vento.
// shown: índice da combinação na tela, ou os valores especiais de Document.
QString combinationsHtml(const model::StructuralModel& model, const solver::Combined& all, int shown);
// Resumo das vigas detalhadas (vazio se não houver nenhuma).
QString detailsHtml(const model::StructuralModel& model, const std::map<int, concrete::Design>& designs);
QString columnsHtml(const model::StructuralModel& model, const std::map<int, concrete::ColumnDesign>& designs);
// Resumo das lajes (vazio se não houver) e o cálculo detalhado de uma.
QString slabsHtml(const std::vector<slabs::SlabDesign>& floors);
QString slabReportHtml(const model::StructuralModel& model, const slabs::SlabDesign& floor);
// Nome da posição de uma armadura de laje e a solução: "φ6,3 c/ 12,5".
QString slabSteelPlace(const slabs::SlabSteel& steel);
QString slabSteelChoice(const slabs::SlabSteel& steel);
// Aba de quantitativo: volume por material e aço por bitola.
QString takeoffHtml(const model::StructuralModel& model, const std::map<int, concrete::Design>& designs,
                    const std::map<int, concrete::ColumnDesign>& columns = {},
                    const std::vector<slabs::SlabDesign>& floors = {});
// Frequências naturais, períodos e massa mobilizada por modo.
QString vibrationHtml(const solver::Vibration& vibration);
// Aviso em vermelho para cargas acima da crítica de flambagem.
QString overloadHtml(const model::StructuralModel& model, const solver::Stability& overload);
}
