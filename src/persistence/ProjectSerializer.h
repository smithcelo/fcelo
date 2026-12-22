#pragma once
#include "core/model/StructuralModel.h"
#include "core/solver/Options.h"
#include "visualization/SnapGrid.h"

#include <filesystem>
#include <nlohmann/json.hpp>

// Formato .viga, documentado em docs/formato_projeto.md.
namespace viga::persistence {

inline constexpr int kFormatMajor = 3, kFormatMinor = 1;

struct Project {
    model::StructuralModel model;
    view::SnapGrid snap;
    solver::Options analysis;
    // JSON lido do arquivo: preserva campos que esta versão não conhece.
    nlohmann::ordered_json source = nlohmann::ordered_json::object();
};

// Lançam std::runtime_error com mensagem para o usuário.
Project fromJson(const std::string& text);
std::string toJson(const Project& project);
Project load(const std::filesystem::path& file);
void save(const std::filesystem::path& file, const Project& project);
}
