#pragma once
#include "core/sections/Folded.h"
#include "core/steel/Strength.h"

#include <string>
#include <vector>

// Perfis de chapa dobrada (U e U enrijecido) pelo método da resistência direta da ABNT NBR 14762:2010. O texto da
// norma não foi consultado: as expressões vieram de trabalhos que a citam (docs/referencias.md). As tensões de
// flambagem saem de faixas finitas (core/steel/FiniteStrip), sem tabela. Unidades SI.
namespace viga::metal::cold {

inline constexpr double kGammaPush = 1.20, kGammaBend = 1.10;  // compressão; flexão e cortante

// Tensões de flambagem elástica na fibra mais comprimida (Pa). 0: esse modo não existe na seção.
struct Buckling {
    double local = 0, distortional = 0;
    double localWave = 0, distortionalWave = 0;  // meia onda (m)
};
struct Elastic {
    Buckling push, strong, lips, web;  // compressão; flexão em x; em y com as bordas ou com a alma comprimidas
};
const Elastic& elasticOf(const sections::Folded& f);  // guardado: só a primeira vez custa

sections::Folded foldedOf(const Profile& p);

Capacity compression(const Profile& p, const Steel& s, double lx, double ly, double lz);
Capacity bendingStrong(const Profile& p, const Steel& s, double lb, double cb);
// Momento crítico do tombamento na flexão em torno de y, com a alma ou com as bordas comprimidas.
double weakCritical(const Profile& p, double lb, bool webPushed);
Capacity bendingWeak(const Profile& p, const Steel& s, double lb);  // a pior das duas mesas de giro
Capacity shearWeb(const Profile& p, const Steel& s);
Capacity shearFlanges(const Profile& p, const Steel& s);
// Só a seção, sem tombamento nem distorção: entra na conta do momento junto com o cortante.
double sectionMoment(const Profile& p, const Steel& s);
// Vento para cima com a telha aparafusada na mesa de cima: a de baixo, comprimida, está solta mas a telha a segura
// em parte (fator R sobre o momento da seção). error diz por que a regra não vale para o perfil.
Capacity uplift(const Profile& p, const Steel& s, bool continuous);
// Quanto da inércia sobra para a flecha, com o momento em serviço.
double stiffnessShare(const Profile& p, double moment);
// Esmagamento da alma sob força concentrada, com a mesa solta do apoio (NBR 14762, anexo D). length: comprimento de
// contato; end: a menos de 1,5 h da ponta. De cálculo; error se as medidas saem do que a regra cobre.
Capacity webCrushing(const Profile& p, const Steel& s, double length, bool end);
// Medidas fora do que a norma cobre; vazio se estão dentro.
std::string outOfRange(const Profile& p);
}
