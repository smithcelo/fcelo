#pragma once
#include <array>
#include <vector>

// Faixas finitas: a tensão que faz flambar uma chapa dobrada comprida, para um comprimento de meia onda dado.
// Cada faixa é um pedaço reto da linha média; ao longo da barra tudo varia como um seno. Unidades SI.
namespace viga::metal {

struct Strips {
    std::vector<std::array<double, 2>> nodes;  // ao longo da linha média
    std::vector<double> stress;                // em cada nó, compressão positiva
    std::vector<char> fixedX, fixedY;          // nós presos (vazio: todos soltos)
    double thickness = 0;
};
// O menor múltiplo da tensão que flamba o perfil com meia onda de comprimento length; ceiling se passar dele.
double bucklingFactor(const Strips& s, double length, double ceiling);
}
