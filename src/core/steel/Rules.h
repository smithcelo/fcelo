#pragma once

namespace viga::metal {

// Viga de aço ligada à laje de cima por conectores (viga mista). Medidas em m.
struct Composite {
    bool on = false;
    double stud = 0.019;      // diâmetro do pino com cabeça
    int studs = 0;            // total na viga; 0: o menor número que atende
    double deck = 0;          // altura das nervuras da fôrma de aço incorporada; 0: laje maciça
    double pitch = 0.274;     // entre nervuras, com elas atravessadas à viga
    bool alongDeck = false;   // nervuras paralelas à viga
    bool shored = false;      // escorada até o concreto curar
    double camber = 0;        // contraflecha
    bool operator==(const Composite&) const = default;
};

// O que o engenheiro escolhe na verificação de uma barra de aço (NBR 8800). Só se guarda o que ele mudou.
struct Rules {
    // Comprimentos de flambagem em torno de x (o eixo forte) e de y, já com o K, e distância entre os
    // travamentos da mesa comprimida (m). 0: o programa mede no modelo. lb negativo: mesa travada em toda a extensão.
    double lx = 0, ly = 0, lb = 0;
    // Tração: área líquida efetiva sobre a bruta (Ct · An / Ag). Depende da ligação.
    double net = 0.75;
    // Cantoneira com a força no centro de gravidade. O normal é ser presa por uma aba só.
    bool centred = false;
    // Diagonal de contravento em X que só trabalha à tração: a comprimida flamba e a outra leva a força das duas.
    bool tie = false;
    // Terça com telha de aço aparafusada na mesa de cima: essa mesa não tomba; a de baixo, comprimida pelo vento
    // para cima, é segura só em parte (NBR 14762, fator R).
    bool sheeted = false;
    Composite composite;
    bool operator==(const Rules&) const = default;
};
}
