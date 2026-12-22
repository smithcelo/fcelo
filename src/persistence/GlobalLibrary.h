#pragma once
#include "core/model/StructuralModel.h"

#include <filesystem>

// Biblioteca global de materiais e seções do usuário. Projetos guardam cópias.
namespace viga::persistence {
// Só materiais e seções são usados. Arquivo ausente = biblioteca vazia.
model::StructuralModel loadLibrary(const std::filesystem::path& file);
void saveLibrary(const std::filesystem::path& file, const model::StructuralModel& library);
}
