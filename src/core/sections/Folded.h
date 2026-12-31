#pragma once
#include <array>
#include <string>
#include <vector>

// Perfil U ou Z dobrado de chapa fina, com ou sem enrijecedor de borda (NBR 6355). Medidas por fora, em metros;
// cantos com raio interno igual à espessura. A alma é vertical; x cresce da alma para as mesas. No Z, a mesa de
// baixo vai para +x e a de cima para −x. A cartola é um U com as bordas para fora, deitado: a "alma" aqui é a mesa dela.
// O tubo é a volta fechada.
namespace viga::sections {

struct Folded {
    double h = 0, b = 0, lip = 0, t = 0;  // altura, mesa, enrijecedor (0: U simples) e chapa
    bool zed = false;                     // Z no lugar do U
    bool hat = false;                     // cartola: h é a mesa, b a altura e lip a aba, que sai para fora
    bool tube = false;                    // retangular fechado, h de altura por b de largura
    double radius() const { return t; }
    double half() const { return hat ? h / 2 - t + lip : h / 2; }  // do meio à fibra mais distante, na direção da alma
};

// Das medidas da seção (core/sections/Shapes): "ue" h, bf, D, t; "ud" h, bf, t; "ze" como o "ue"; "cr" h, mesa, aba, t; "tf" h, b, t.
Folded foldedOf(const std::string& shape, const std::vector<double>& d);
bool isFolded(const std::string& shape);  // "ue", "ud", "ze", "cr" ou "tf"

struct FoldedProperties {
    double area = 0, ix = 0, iy = 0;
    double centre = 0;       // da face de fora da alma ao centro de gravidade
    double shear = 0;        // do centro de gravidade ao de cisalhamento, para o lado da alma
    double j = 0, cw = 0;    // torção e empenamento
    // Assimetria na flexão em torno de y: ½ ∫ x (x² + y²) dA / Iy − xs, com xs a posição do centro de cisalhamento.
    double skew = 0;
    double wx = 0, wyWeb = 0, wyLip = 0;  // módulos elásticos: em y, da fibra da alma e da fibra das bordas
    // No Z, os eixos principais são inclinados: produto de inércia, menor inércia principal e o módulo em x da barra
    // livre para andar de lado (com ela travada, vale wx).
    double ixy = 0, least = 0, wxFree = 0;
};

// Vazia (mesmo tamanho zero) se as medidas forem impossíveis; o motivo vai em problem.
bool possible(const Folded& f, const char** problem = nullptr);
FoldedProperties propertiesOf(const Folded& f);
// Linha média, do enrijecedor de baixo ao de cima, com os cantos em arco. x a partir da face de fora da alma, y do meio.
std::vector<std::array<double, 2>> middleLine(const Folded& f, int arc = 12);
// Contorno da chapa, fechado, nas mesmas coordenadas.
std::vector<std::array<double, 2>> outline(const Folded& f, int arc = 4);
// Como a seção fica no desenho: x para o lado e y para cima, a partir do centro de gravidade. O tubo tem dois contornos,
// com o mesmo número de pontos.
std::vector<std::vector<std::array<double, 2>>> drawn(const Folded& f, int arc = 4);
}
