#pragma once
#include "core/concrete/Purchase.h"

#include <optional>
#include <string>
#include <vector>

// Preços de partida, por estado: SINAPI (Caixa/IBGE), novembro de 2026, regime desonerado, o mês mais
// novo publicado em 29/12/2026. São preços de referência da capital, sem frete, BDI nem impostos da
// construtora. O que o usuário informa em Purchase vale mais.
namespace viga::concrete {

inline constexpr const char* kReferenceName = "SINAPI, novembro de 2026";
struct Region {
    const char *code, *name;
};
const std::vector<Region>& regions();
const char* regionName(const std::string& code);   // vazio se não há tabela

struct ReferencePrice {
    double price = 0;            // material; na fôrma e na alvenaria, o serviço pronto
    std::optional<double> work;  // concreto: lançamento, por m³; aço: corte, dobra e montagem, por kg
    std::string source;          // códigos do SINAPI
    bool derived = false;        // calculado a partir de outros itens da tabela
};
// Pelo nome do item, como na lista de materiais. Vazio se a tabela não tem.
std::optional<ReferencePrice> referenceFor(const std::string& region, const std::string& name, const model::StructuralModel& m);
std::optional<ReferencePrice> referenceSteel(const std::string& region, const SteelKey& key);

// O preço que vale: o do usuário ou, sem ele, o da tabela.
struct Quote {
    std::optional<double> price, work;
    bool own = false, ownWork = false;  // o preço ou a mão de obra são do usuário
    bool derived = false;
    std::string source;     // só quando algum valor é da tabela
};
Quote quoteFor(const Purchase& p, const std::string& name, const model::StructuralModel& m);
Quote quoteSteel(const Purchase& p, const SteelKey& key);
// Os preços do usuário completados com os da tabela, para os itens deste quantitativo.
Purchase completed(const Purchase& p, const Takeoff& t, const model::StructuralModel& m);

// Fôrmas, por elemento (R$/m²). Um preço único, "Fôrma", de projeto antigo vale para todas.
inline constexpr const char* kFormNames[] = {"Fôrma de laje", "Fôrma de viga", "Fôrma de pilar", "Fôrma de fundação", "Fôrma de escada", "Fôrma de muro, reservatório e consolo"};
inline constexpr const char* kFormName = "Fôrma";
// "Bloco cerâmico vazado (vedação), 14 cm", pela posição na tabela de alvenarias.
std::string masonryName(int type);
}
