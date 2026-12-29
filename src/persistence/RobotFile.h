#pragma once
#include "core/model/StructuralModel.h"
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

// Importação de projetos do Autodesk Robot Structural Analysis (.rtd, e a cópia .rtb).
// O formato não é publicado: as tabelas foram decifradas e conferidas com um arquivo real
// (docs/importar_robot.md). O que não se sabe ler vira aviso, nunca um valor suposto calado.
namespace viga::persistence {

struct RobotImport {
    model::StructuralModel model;
    bool selfWeight = false;                  // havia peso próprio da estrutura toda, para baixo
    std::map<model::ElementId, int> bars;     // barra do SIGMA -> número da barra no Robot
    std::vector<std::string> notes;           // o que veio
    std::vector<std::string> warnings;        // o que não veio, ou precisa ser conferido
};

// Lançam std::runtime_error com mensagem para o usuário.
RobotImport importRobot(std::vector<std::uint8_t> bytes);
RobotImport importRobot(const std::filesystem::path& file);
}
