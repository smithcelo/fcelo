#pragma once
#include <optional>
#include <string>
#include <vector>

// Pasta de trabalho .xlsx simples (Office Open XML), sem biblioteca externa: texto, números e
// fórmulas, com estilos prontos e linhas que recolhem.
namespace viga::xlsx {

// Fundo e letra. Total é a linha escura; Group e Sub, os níveis abaixo; Input, a célula que se preenche.
enum class Look { Plain, Title, Note, Head, Total, Group, Sub, Input, Warning };
enum class Format { Text, Money, Two, Three, One, Integer };

struct Cell {
    std::string text;                 // texto, se não há número nem fórmula
    std::optional<double> number;     // valor; com fórmula, o resultado já calculado
    std::string formula;              // sem o "="; com text, o resultado é texto
    Look look = Look::Plain;
    Format format = Format::Text;
    int indent = 0;
};
Cell words(std::string text, Look look = Look::Plain, int indent = 0);
Cell value(double v, Format format, Look look = Look::Plain);
Cell calc(std::string formula, double v, Format format, Look look = Look::Plain);

struct Row {
    std::vector<Cell> cells;
    int level = 0;                    // 0 = sempre à vista; os outros recolhem
    bool wide = false;                // a primeira célula ocupa a largura da tabela, em várias linhas
    bool closed = false;              // recolhida ao abrir: aparece ao clicar no + da linha de cima
};
struct Sheet {
    std::string name;
    std::vector<double> widths;       // em caracteres
    std::vector<Row> rows;
    int frozen = 0;                   // linhas de cima que não rolam
};

// "A1" a partir da linha e da coluna, contadas de 1.
std::string address(int row, int column);
// O arquivo pronto, em bytes.
std::string build(const std::vector<Sheet>& sheets, const std::string& title);
}
