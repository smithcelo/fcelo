#pragma once
#include "core/concrete/Schedule.h"

#include <string>
#include <utility>
#include <vector>

// Plano de corte: quantas barras inteiras comprar de cada bitola e como cortar cada uma,
// com a menor compra possível.
namespace viga::concrete {

struct Cut {
    int length = 0;    // cm
    int quantity = 0;
    bool operator==(const Cut&) const = default;
};

// Um jeito de cortar a barra, repetido "times" vezes.
struct Pattern {
    int times = 0;
    std::vector<Cut> cuts;  // do maior para o menor
    int left = 0;           // sobra, cm
};

struct CutPlan {
    int stock = 0;     // cm
    int bars = 0;      // a comprar
    int bound = 0;     // menos que isto é impossível
    std::vector<Pattern> patterns;  // do mais repetido ao menos
    bool proven() const { return bars == bound; }
    long long used() const;  // cm aproveitados
    long long left() const;  // cm de sobra
};

// Todas as medidas têm de caber na barra. O limite inferior vem da relaxação linear do
// problema (geração de colunas de Gilmore e Gomory).
CutPlan planCuts(const std::vector<Cut>& cuts, int stock);

// Uma linha da lista de corte: todas as peças da mesma medida.
struct CutLine {
    int length = 0;         // cm, arredondado para cima
    int quantity = 0;
    bool stirrup = false;
    std::vector<std::string> marks;  // "V1 N2"
};

struct CutGroup {
    double diameter = 0;
    int grade = 500;
    std::vector<CutLine> bars, stirrups;  // da maior para a menor medida
    CutPlan plan;
    int spliced = 0;        // barras maiores que a comercial, emendadas
    double netMass = 0;     // kg da relação de aço
    double boughtMass = 0;  // kg das barras inteiras
};

// Uma barra maior que a comercial vira barras inteiras e um resto, com traspasse em cada
// emenda. Devolve as medidas em cm.
std::vector<int> pieces(const Piece& piece, int stock);
// stock em metros. Ordenado por bitola.
std::vector<CutGroup> cutting(const std::vector<Piece>& schedule, double stock);
}
