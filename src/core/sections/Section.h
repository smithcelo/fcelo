#pragma once
#include <string>
#include <vector>

namespace viga::model {

struct Section {
    int id = 0;
    std::string name;
    double area = 0;     // m²
    double inertia = 0;  // m⁴
    std::string areaUnit = "cm2", inertiaUnit = "cm4";
    // Seção paramétrica: A e I são calculados das medidas (em metros).
    std::string shape = "custom";
    std::vector<double> dimensions = {};
    std::string dimensionUnit = "mm";
    bool operator==(const Section&) const = default;
};
}
