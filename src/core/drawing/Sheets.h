#pragma once
#include "core/concrete/Schedule.h"
#include "core/drawing/Drawing.h"
#include "core/joints/JointDesign.h"
#include "core/steel/Fabrication.h"

#include <array>
#include <map>
#include <string>
#include <vector>

// Pranchas: locação dos pilares e fundações e, depois, a armação: vigas (elevação, cortes e estribos), pilares, lajes, sapatas e escadas, com a
// relação e o resumo do aço. Só entra o que atende. Desenho em centímetros na escala 1:50;
// cortes e sapatas ampliados para 1:25, com as cotas escritas em tamanho real.
namespace viga::drawing {

struct SheetData {
    const model::StructuralModel* model = nullptr;
    const std::map<int, concrete::Design>* beams = nullptr;
    const std::map<int, concrete::ColumnDesign>* columns = nullptr;
    const std::vector<slabs::SlabDesign>* slabs = nullptr;
    const std::map<int, foundations::FootingDesign>* footings = nullptr;
    const std::vector<stairs::StairDesign>* stairs = nullptr;
    const std::vector<works::WorkDesign>* works = nullptr;  // muros, reservatórios e consolos
    const std::vector<joints::JointDesign>* joints = nullptr;  // ligações metálicas
    const std::vector<metal::MemberDesign>* steel = nullptr;   // barras de aço, pelas vigas mistas
    const metal::Shop* shop = nullptr;   // tesouras e lista de cortes dos perfis
    const std::vector<concrete::Piece>* pieces = nullptr;  // a relação de aço
    // Força normal de serviço no pé de cada pilar, por nó: a maior e a menor (N), para a locação.
    const std::map<int, std::array<double, 2>>* feet = nullptr;
    std::string project;  // nome no carimbo
    std::string version;
    double stock = 12;    // m: as barras maiores saem com o aviso de emenda
};

std::vector<Sheet> reinforcementSheets(const SheetData& data);
// Plantas do radier em 1:50, uma por face e, onde há reforços, uma por direção; depois, os cortes nos
// pilares diferentes e a punção dos que levam conectores.
std::vector<Drawing> raftDrawings(const model::StructuralModel& m, const foundations::FootingDesign& design, const std::vector<concrete::Piece>& pieces);
// Planta (1:50) e corte transversal (1:25) da sapata corrida; a viga sai à parte.
Drawing stripDrawing(const model::StructuralModel& m, const foundations::FootingDesign& design, const std::vector<concrete::Piece>& pieces);
// Planta, cortes e barras de uma escada, nas mesmas unidades das pranchas.
Drawing stairDrawing(const stairs::StairDesign& design, const std::vector<concrete::Piece>& pieces, double stock);
// Cortes, plantas e barras de um muro, reservatório ou consolo.
Drawing workDrawing(const works::WorkDesign& design, const std::vector<concrete::Piece>& pieces, double stock);
}
