#pragma once
#include <string>
#include <utility>
#include <vector>

// Uma plantinha em DXF escrita à mão, em centímetros e longe da origem: três pilares de 20 × 40 nos
// eixos x = 0, 4,20 e 9 m, dois eixos, uma porta em bloco, um texto e uma camada desligada.
namespace viga::tests {
struct DxfSample {
    int units = 5;           // $INSUNITS: 5 = cm; 0 = não diz
    double k = 100;          // unidades por metro
    double x = 250000, y = 700000;
    std::string more;        // entidades a mais

    using Pairs = std::vector<std::pair<int, std::string>>;
    static std::string write(const Pairs& pairs) {
        std::string out;
        for (const auto& [code, value] : pairs) out += "  " + std::to_string(code) + "\r\n" + value + "\r\n";
        return out;
    }
    static std::string n(double v) { return std::to_string(v); }
    std::string line(const std::string& layer, double ax, double ay, double bx, double by) const {
        return write({{0, "LINE"}, {8, layer}, {10, n(x + ax * k)}, {20, n(y + ay * k)}, {11, n(x + bx * k)}, {21, n(y + by * k)}});
    }
    std::string text() const {
        std::string out = write({{0, "SECTION"}, {2, "HEADER"}, {9, "$INSUNITS"}, {70, std::to_string(units)}, {0, "ENDSEC"}});
        out += write({{0, "SECTION"}, {2, "TABLES"}, {0, "TABLE"}, {2, "LAYER"}, {0, "LAYER"}, {2, "PILARES"}, {62, "1"}, {0, "LAYER"}, {2, "RASCUNHO"}, {62, "-7"},
                      {0, "ENDTAB"}, {0, "ENDSEC"}});
        // Porta: folha de 80 cm e arco de 90°, com a base no eixo da dobradiça.
        out += write({{0, "SECTION"}, {2, "BLOCKS"}, {0, "BLOCK"}, {8, "0"}, {2, "PORTA"}, {10, "10"}, {20, "10"}, {0, "LINE"}, {8, "0"}, {10, "10"}, {20, "10"},
                      {11, "10"}, {21, n(10 + 0.8 * k)}, {0, "ARC"}, {8, "0"}, {10, "10"}, {20, "10"}, {40, n(0.8 * k)}, {50, "0"}, {51, "90"}, {0, "ENDBLK"}, {0, "ENDSEC"}});
        out += write({{0, "SECTION"}, {2, "ENTITIES"}});
        for (double c : {0.0, 4.2, 9.0})
            out += write({{0, "LWPOLYLINE"}, {8, "PILARES"}, {90, "4"}, {70, "1"}, {10, n(x + (c - 0.1) * k)}, {20, n(y - 0.2 * k)}, {10, n(x + (c + 0.1) * k)}, {20, n(y - 0.2 * k)},
                          {10, n(x + (c + 0.1) * k)}, {20, n(y + 0.2 * k)}, {10, n(x + (c - 0.1) * k)}, {20, n(y + 0.2 * k)}});
        out += line("EIXOS", -1, 5, 10, 5) + line("EIXOS", 4.2, 1, 4.2, 7);
        out += write({{0, "INSERT"}, {8, "ESQUADRIAS"}, {2, "PORTA"}, {10, n(x + 2 * k)}, {20, n(y + 5 * k)}, {50, "90"}});
        out += write({{0, "TEXT"}, {8, "TEXTOS"}, {10, n(x + 6 * k)}, {20, n(y + 2 * k)}, {40, n(0.25 * k)}, {1, "SAL\xC3O"}});  // ANSI, como nos arquivos antigos
        out += line("RASCUNHO", -900, -900, 900, 900);
        return out + more + write({{0, "ENDSEC"}, {0, "EOF"}});
    }
};
}
