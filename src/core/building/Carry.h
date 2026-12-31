#pragma once
#include "core/model/Fragment.h"
#include "core/model/Motion.h"

#include <optional>
#include <string>

// Espelhar e girar um trecho copiado. As medidas não mudam; mudam as direções: das cargas, dos apoios, das
// seções que não são simétricas, das escadas, das lajes numa direção só.
namespace viga::building {

// Por que esta cópia não serve: cairia em cima do original. Vazio: pode seguir.
std::optional<std::string> obstacle(const model::StructuralModel& m, const model::Fragment& piece, const model::Motion& motion);

// O trecho já no lugar novo, pronto para model::paste com deslocamento zero. Uma cantoneira de abas diferentes
// espelhada é outra seção: ela é criada em m. O que não pôde ser virado fica em Fragment::notes.
model::Fragment carried(model::StructuralModel& m, const model::Fragment& piece, const model::Motion& motion);

// Tudo de uma vez: `copies` cópias, cada uma um passo adiante.
model::PasteReport paste(model::StructuralModel& m, const model::Fragment& piece, const model::Motion& motion, int copies = 1,
                         const model::PasteOptions& options = {});
}
