#include "persistence/GlobalLibrary.h"

#include "persistence/ProjectSerializer.h"

#include <stdexcept>

namespace viga::persistence {
// Usa o próprio formato de projeto, sem nós nem elementos.
model::StructuralModel loadLibrary(const std::filesystem::path& file) {
    if (file.empty()) throw std::runtime_error("Biblioteca global indisponível.");
    if (!std::filesystem::exists(file)) return {};
    return load(file).model;
}

void saveLibrary(const std::filesystem::path& file, const model::StructuralModel& library) {
    std::filesystem::create_directories(file.parent_path());
    Project p;
    p.model = library;
    save(file, p);
}
}
