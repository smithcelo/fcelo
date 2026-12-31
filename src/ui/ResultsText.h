#pragma once
#include "core/steel/Fabrication.h"
#include "core/combinations/Combinations.h"
#include "core/concrete/Column.h"
#include "core/concrete/Design.h"
#include "core/concrete/Cutting.h"
#include "core/concrete/Purchase.h"
#include "core/concrete/Takeoff.h"
#include "core/foundations/FootingDesign.h"
#include "core/slabs/SlabDesign.h"
#include "core/stairs/StairDesign.h"
#include "core/steel/Member.h"
#include "core/works/WorkDesign.h"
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
// Flecha com fissuração e fluência e abertura de fissuras de uma viga detalhada.
QString serviceHtml(const model::StructuralModel& model, const concrete::Design& design);
// Armadura de suspensão, um cruzamento por linha.
QString hangingsHtml(const model::StructuralModel& model, const concrete::Design& design);
// Tabela da punção e das barras contra o colapso progressivo; vazio sem pilares.
QString punchingHtml(const model::StructuralModel& model, const std::vector<slabs::SlabColumn>& columns);
// Cortante nos nós com os pilares, em uma frase; vazio sem nós verificados.
QString jointShearHtml(const model::StructuralModel& model, const concrete::BeamDetail& detail, const concrete::Design& design);
QString columnsHtml(const model::StructuralModel& model, const std::map<int, concrete::ColumnDesign>& designs);
// Resumo das lajes (vazio se não houver) e o cálculo detalhado de uma.
QString slabsHtml(const std::vector<slabs::SlabDesign>& floors);
QString slabReportHtml(const model::StructuralModel& model, const slabs::SlabDesign& floor);
// Nome da posição de uma armadura de laje e a solução: "φ6,3 c/ 12,5".
QString slabKindName(model::SlabKind kind);  // "maciça", "treliçada", "nervurada"
QString slabSteelPlace(const slabs::SlabSteel& steel);
QString slabSteelChoice(const slabs::SlabSteel& steel);
// Resumo das sapatas (vazio se não houver) e o cálculo detalhado de uma.
QString footingsHtml(const model::StructuralModel& model, const std::map<int, foundations::FootingDesign>& designs);
QString footingReportHtml(const model::StructuralModel& model, const model::Footing& footing,
                          const foundations::FootingDesign& design, bool soil = true);
QString footingSteelChoice(const foundations::Direction& steel);  // "11 φ12,5 c/ 19"
// "P1, P2, P3" da sapata corrida e do radier.
QString foundationColumns(const model::StructuralModel& m, const model::Footing& f);
// Resumo das escadas e dos elevadores (vazio se não houver) e o cálculo detalhado de cada um.
QString stairsHtml(const model::StructuralModel& model, const std::vector<stairs::StairDesign>& designs,
                   const std::vector<stairs::ElevatorCheck>& elevators);
QString stairReportHtml(const model::StructuralModel& model, const stairs::StairDesign& design);
QString elevatorHtml(const model::StructuralModel& model, const stairs::ElevatorCheck& check);
// Uma linha da tabela: nome, tipo, cotas, degrau, h, armadura, flecha, aço e situação.
// Muros, reservatórios e consolos: o resumo, o cálculo de um e a linha dele nas listas.
QString worksHtml(const model::StructuralModel& model, const std::vector<works::WorkDesign>& designs);
QString workReportHtml(const works::WorkDesign& design);
// Barras de aço (NBR 8800).
QStringList steelCells(const metal::MemberDesign& design);  // barra, perfil, comprimento, uso, o que manda, massa e situação
QString steelHtml(const std::vector<metal::MemberDesign>& designs);
QString steelReportHtml(const metal::MemberDesign& design);
// Ligações metálicas.
QStringList jointCells(const joints::JointDesign& design);  // nome, tipo, onde, uso, peças e situação
QString jointsHtml(const std::vector<joints::JointDesign>& designs);
QString jointReportHtml(const joints::JointDesign& design);
QStringList workCells(const model::StructuralModel& model, const works::WorkDesign& design);
QStringList stairCells(const model::StructuralModel& model, const stairs::StairDesign& design);
// Aba de quantitativo: volume por material, aço por bitola, preços e custo. links: com os
// atalhos para a janela de preços (falso no memorial).
QString takeoffHtml(const model::StructuralModel& model, const concrete::Takeoff& takeoff,
                    const concrete::Purchase& purchase, const std::vector<concrete::CutGroup>& cuts, bool links);
// Aba de corte: barras e estribos por comprimento, barras inteiras a comprar e como cortar.
QString shopHtml(const metal::Shop& shop, double stock);  // perfis de aço: o que comprar e como cortar
QString cuttingHtml(const std::vector<concrete::CutGroup>& cuts, const concrete::Purchase& purchase, bool links);
QString steelName(double diameter, int grade);  // "φ10 CA-50"
QString money(double value);                    // "1.234,56"
// Frequências naturais, períodos e massa mobilizada por modo.
QString vibrationHtml(const solver::Vibration& vibration);
// Aviso em vermelho para cargas acima da crítica de flambagem.
QString overloadHtml(const model::StructuralModel& model, const solver::Stability& overload);
}
