#pragma once
#include "core/joints/JointDesign.h"
#include "core/concrete/Column.h"
#include "core/concrete/Design.h"
#include "core/concrete/Schedule.h"
#include "core/foundations/FootingDesign.h"
#include "core/slabs/SlabDesign.h"

#include <map>
#include <string>
#include <vector>

// Quantitativo de materiais: volume das barras por material e aço das armaduras
// por bitola, este só das vigas e pilares detalhados que atendem. Unidades SI; massa em kg.
namespace viga::concrete {

struct MaterialVolume {
    int material = 0;
    std::string name;
    int bars = 0;       // elementos com este material
    int slabs = 0;      // lajes com este material
    int footings = 0;   // sapatas com este material
    double volume = 0;  // m³ (barras: área x comprimento entre nós; lajes: área x espessura)
    double mass = 0;    // kg; 0 se o material não tem peso específico
    int stairs = 0;     // escadas com este material
    int works = 0;      // muros, reservatórios e consolos
};

struct SteelByDiameter {
    double diameter = 0;
    int grade = 500;    // CA-50, CA-60
    double length = 0;  // m, somando todas as barras e estribos
    double mass = 0;    // kg
};

// O que não é concreto nem barra: treliças das vigotas (m) e enchimento (m³).
struct Supply {
    std::string name, unit;
    double quantity = 0;
    double mass = 0;  // kg
};

// Barras de aço estrutural de um perfil.
struct ProfileUse {
    std::string name, material;
    int bars = 0;
    double length = 0, mass = 0;  // m e kg
};

struct Takeoff {
    std::vector<ProfileUse> profiles;    // da maior massa à menor
    std::vector<Supply> connections;     // parafusos, chapas, chumbadores e solda das ligações
    std::vector<std::string> jointsFailing;
    std::vector<MaterialVolume> materials;
    double volume = 0;
    std::vector<Piece> pieces;           // a relação de aço, peça por peça
    std::vector<SteelByDiameter> steel;  // da menor para a maior bitola
    double steelLength = 0, steelMass = 0;  // com os traspasses das emendas
    double lapMass = 0;                // kg, só os traspasses das barras maiores que a comercial
    int incomplete = 0;                // elementos sem material ou sem seção
    std::vector<int> counted;          // detalhamentos somados no aço
    std::vector<int> failing;          // não atendem: aço não somado
    std::vector<int> pending;          // detalhados, mas ainda sem cálculo
    std::vector<int> otherConcrete;    // fck do detalhamento difere do material
    int undetailedBeams = 0;           // elementos horizontais sem detalhamento
    int columns = 0;                   // verticais ou inclinados sem detalhamento
    double slabVolume = 0, slabSteelMass = 0;  // já somados nos totais
    std::vector<Supply> supplies;      // das lajes treliçadas e nervuradas, fora do aço das barras
    std::vector<int> slabsFailing;     // lajes que não atendem: aço não somado
    double footingVolume = 0, footingSteelMass = 0;
    std::vector<int> footingsFailing;
    double stairVolume = 0, stairSteelMass = 0;
    std::vector<int> stairsFailing;
    double workVolume = 0, workSteelMass = 0;  // muros, reservatórios e consolos
    std::vector<std::string> worksFailing;
};

Takeoff takeoff(const model::StructuralModel& m, const std::map<int, Design>& designs,
                const std::map<int, ColumnDesign>& columns = {},
                const std::vector<slabs::SlabDesign>& floors = {},
                const std::map<int, foundations::FootingDesign>& footings = {},
                const std::vector<stairs::StairDesign>& stairs = {}, double stock = kStockLength,
                const std::vector<works::WorkDesign>& works = {}, const std::vector<joints::JointDesign>& joints = {},
                const std::vector<metal::MemberDesign>& steel = {});
}
