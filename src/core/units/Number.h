#pragma once
#include <optional>
#include <string>

// Entrada e apresentação de números. O cálculo interno usa sempre metros.
namespace viga::units {
// Aceita vírgula ou ponto decimal; recusa separador de milhar e texto extra.
std::optional<double> parseDecimal(const std::string& text);
// Unidades de entrada e exibição. Fator = valor em SI de 1 unidade (0 se desconhecida).
struct Unit { const char* id; const char* label; double factor; };
inline constexpr Unit kModulusUnits[] = {{"GPa", "GPa", 1e9}, {"MPa", "MPa", 1e6}, {"kPa", "kPa", 1e3}};
inline constexpr Unit kAreaUnits[] = {{"cm2", "cm²", 1e-4}, {"mm2", "mm²", 1e-6}, {"m2", "m²", 1.0}};
inline constexpr Unit kInertiaUnits[] = {{"cm4", "cm⁴", 1e-8}, {"mm4", "mm⁴", 1e-12}, {"m4", "m⁴", 1.0}};
inline constexpr Unit kLengthUnits[] = {{"mm", "mm", 1e-3}, {"cm", "cm", 1e-2}, {"m", "m", 1.0}};
// Conversão entre o SI (cálculo) e a tela. kilo: kN, kN·m, kN/m e kN·m²;
// milli: milímetros e milirradianos.
inline constexpr double toKilo(double si) { return si / 1e3; }
inline constexpr double fromKilo(double shown) { return shown * 1e3; }
inline constexpr double toMilli(double si) { return si * 1e3; }
inline constexpr double fromMilli(double shown) { return shown / 1e3; }
inline constexpr double toMega(double si) { return si / 1e6; }  // MPa
inline constexpr double fromMega(double shown) { return shown * 1e6; }
double unitFactor(const std::string& id);
// Até 10 algarismos significativos, com vírgula decimal.
std::string formatDecimal(double value);
}
