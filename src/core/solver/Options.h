#pragma once

// Tipo de análise e seus parâmetros. São gravados no projeto.
namespace viga::solver {

enum class AnalysisType {
    Linear,             // primeira ordem
    PDelta,             // segunda ordem: rigidez geométrica na posição inicial
    LargeDisplacement,  // não linearidade geométrica (formulação corrotacional)
    Buckling            // flambagem elástica linear (autovalores)
};

// Coeficientes das combinações de ações (NBR 6118:2023, tabelas 11.1 e 11.2, e
// NBR 8681). Os valores iniciais são os de edifício residencial.
struct CombinationOptions {
    bool enabled = false;     // dimensiona pela envoltória das combinações
    double gammaG = 1.4;      // permanentes desfavoráveis
    double gammaGFavourable = 1.0;
    double gammaQ = 1.4;      // acidentais
    double gammaW = 1.4;      // vento
    double psi0 = 0.5, psi1 = 0.4, psi2 = 0.3;          // acidentais
    double psi0Wind = 0.6, psi1Wind = 0.3, psi2Wind = 0;  // vento
    bool alternate = false;   // sobrecarga também em vãos alternados (NBR 6118, 14.6.6.3)
    bool operator==(const CombinationOptions&) const = default;
};

struct Options {
    AnalysisType type = AnalysisType::Linear;
    // Imperfeições iniciais, só nas análises P-Delta e não linear.
    double plumb = 0;  // desaprumo: deslocamento horizontal por altura (ex.: 1/200)
    double bow = 0;    // amplitude (m) da imperfeição com a forma do 1º modo de flambagem
    int steps = 20;    // incrementos de carga da análise não linear
    // Aviso de flecha: limite = vão / deflectionRatio (0 = não verificar).
    double deflectionRatio = 250;
    bool cantileverDouble = false;  // balanço: vão = 2 × comprimento
    bool selfWeight = false;        // soma o peso próprio das barras às cargas
    // 3D: fração da rigidez à torção considerada (1 = seção íntegra).
    double torsionStiffness = 1.0;
    // Ligações viga-pilar: 0 = rígidas; a partir de 1, mola do pilar dividida por este número.
    double jointReduction = 0;
    // Eixo do desaprumo no 3D: 0 = X, 1 = Y.
    int plumbAxis = 0;
    // Não linearidade física aproximada (NBR 6118, 15.7.3): EI das barras de
    // concreto reduzido a 0,8 nos pilares e 0,4 nas demais.
    bool physicalNonlinearity = false;
    double gammaF = 1.4;  // coeficiente das cargas no γz
    // 3D: cada piso com lajes se move como um corpo rígido no plano horizontal.
    bool diaphragm = false;
    // Todas as lajes por malha (placa sobre vigas que cedem), e não pelas charneiras. Pisos com
    // laje de contorno livre usam a malha de qualquer jeito.
    bool slabMesh = false;
    // Largura dos pilares: trechos rígidos nos nós (NBR 6118, 14.6.2.1) e vigas dimensionadas com
    // o momento na face do pilar.
    bool rigidJoints = false;
    // Lajes pelas charneiras: armadura em cima também nas bordas sem laje vizinha (a malha já põe).
    bool slabEdgeSteel = false;
    // O kv informado nas sapatas isoladas vira mola no cálculo do prédio. Desligado: apoios indeslocáveis.
    bool soil = true;
    CombinationOptions combinations;
    bool operator==(const Options&) const = default;
};
}
