#pragma once
#include <string>

namespace viga::model {

// Valores sempre em SI; "unit" é só a unidade escolhida para exibição.
struct Material {
    int id = 0;
    std::string name;
    double e = 0;  // Pa
    std::string unit = "GPa";
    bool operator==(const Material&) const = default;
};
}
