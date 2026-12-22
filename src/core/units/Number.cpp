#include "core/units/Number.h"

#include <algorithm>
#include <cmath>
#include <locale>
#include <sstream>

namespace viga::units {
std::optional<double> parseDecimal(const std::string& text) {
    const auto first = text.find_first_not_of(" \t");
    if (first == std::string::npos) return std::nullopt;
    std::string s = text.substr(first, text.find_last_not_of(" \t") - first + 1);
    std::replace(s.begin(), s.end(), ',', '.');
    if (s.find_first_not_of("0123456789.+-eE") != std::string::npos) return std::nullopt;
    std::istringstream in(s);
    in.imbue(std::locale::classic());
    double value = 0;
    in >> value;
    if (in.fail() || in.peek() != std::char_traits<char>::eof() || !std::isfinite(value)) return std::nullopt;
    return value;
}

double unitFactor(const std::string& id) {
    for (const auto* table : {kModulusUnits, kAreaUnits, kInertiaUnits, kLengthUnits})
        for (int i = 0; i < 3; ++i)
            if (id == table[i].id) return table[i].factor;
    return 0;
}

std::string formatDecimal(double value) {
    if (value == 0) value = 0;  // evita "-0"
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out.precision(10);
    out << value;
    std::string s = out.str();
    std::replace(s.begin(), s.end(), '.', ',');
    return s;
}
}
