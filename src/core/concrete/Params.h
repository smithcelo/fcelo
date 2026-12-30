#pragma once
#include <string>
#include <vector>

// Dados do detalhamento de uma viga de concreto armado. Valores em SI.
namespace viga::concrete {

// Barra comercial usual no Brasil (m).
inline constexpr double kStockLength = 12;

// Um conjunto de esforços para dimensionar: os resultados vezes factor são os
// valores de cálculo. Nas combinações o fator é 1, pois as cargas já o trazem.
template <class R>
struct LoadCase {
    const R* results = nullptr;
    double factor = 1;
    std::string name;
};

// Resultados de serviço, para a flecha e as fissuras das vigas.
template <class R>
struct ServiceLoads {
    const R* quasi = nullptr;         // quase permanente: flecha (com os vãos verificados)
    double stretch = 1;               // multiplica a flecha elástica (seção em estudo, com outra inércia)
    std::vector<LoadCase<R>> crack;   // frequentes: fissuras
};

struct Params {
    double fck = 25e6;
    double fyk = 500e6;    // armadura longitudinal
    double fywk = 500e6;   // estribos
    double cover = 0.03;   // cobrimento nominal (m)
    // gammaF não vale quando se dimensiona por combinações de ações.
    double gammaF = 1.4, gammaC = 1.4, gammaS = 1.15;
    double aggregate = 0.019;  // diâmetro máximo do agregado (m)
    // Bitolas escolhidas (m); 0 = o programa escolhe.
    double phiBottom = 0, phiTop = 0, phiStirrup = 0;
    // Duas bitolas na mesma face, vizinhas na tabela, com a mais grossa nos cantos do estribo. mixed:
    // o programa pode misturar quando compensa. As segundas bitolas valem com a primeira escolhida.
    bool mixed = true;
    double phiBottom2 = 0, phiTop2 = 0;
    double vibrator = 0.035;  // agulha do vibrador, que precisa passar entre as barras de cima (m)
    double drop = 0;          // topo da viga abaixo do piso (m); negativo: viga invertida
    bool straightBars = false;     // todas as barras de ponta a ponta, sem escalonar
    bool uniformStirrups = false;  // um só espaçamento na viga toda
    // Seções T: largura colaborante limitada pela NBR 6118 (14.6.2.2), e barras
    // tracionadas também na mesa, fora da alma.
    bool effectiveFlange = true;
    bool flangeBars = false;
    // Abertura de fissura permitida (tabela 13.4: 0,4 mm na classe I, 0,3 na II e
    // III, 0,2 na IV); 0 = não verificar.
    double crackLimit = 0.0003;
    // Armadura dupla onde o momento passa do limite x/d = 0,45; falso: aumente a seção.
    bool doubleSteel = true;
    bool slabFlange = false;  // seção retangular: a laje de cima trabalha como mesa (viga T)
    double camber = 0;  // contraflecha (m), até vão/350 em cada vão que precisar
    bool operator==(const Params&) const = default;
};

// Uma viga ou pilar detalhado: elementos alinhados e contíguos.
struct BeamDetail {
    int id = 0;
    std::vector<int> elements;
    Params params;
    // Pilar (barras verticais): params.phiBottom é a bitola longitudinal, e
    // barsB × barsH as barras por face (0 = o programa escolhe).
    bool column = false;
    int barsB = 0, barsH = 0;
    // Onde a seção do pilar muda: 0 = centralizado; −1 ou +1 = com a face alinhada, em b (eixo z
    // local) e em h (eixo y local).
    int alignB = 0, alignH = 0;
    bool operator==(const BeamDetail&) const = default;
};
}
