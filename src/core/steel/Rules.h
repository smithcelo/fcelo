#pragma once

namespace viga::metal {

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
    bool operator==(const Rules&) const = default;
};
}
