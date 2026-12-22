#pragma once
#include <optional>
#include <string>

// Entrada e apresentação de números. O cálculo interno usa sempre metros.
namespace viga::units {
// Aceita vírgula ou ponto decimal; recusa separador de milhar e texto extra.
std::optional<double> parseDecimal(const std::string& text);
// Até 10 algarismos significativos, com vírgula decimal.
std::string formatDecimal(double value);
}
