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

// Variação uniforme de temperatura e retração, na estrutura toda (NBR 6118:2023, 11.3.3.1 e 11.4.2.1).
// Só entram nas combinações. Contam as deformações: o encurtamento e o alongamento que os pilares impedem.
struct StrainOptions {
    bool enabled = false;
    double rise = 10, fall = 10;    // °C, em torno da média
    double expansion = 1e-5;        // por °C (8.2.3)
    double shrinkage = 15e-5;       // encurtamento do concreto (11.3.3.1)
    double gamma = 1.2;             // das duas, no estado limite último (tabela 11.1)
    double psi0 = 0.6, psi1 = 0.5, psi2 = 0.3;  // da temperatura (tabela 11.2)
    bool operator==(const StrainOptions&) const = default;
};

// O que um cálculo aplica: alongamento livre (+) ou encurtamento (−), por barra e por piso.
struct Strain {
    double concrete = 0, other = 0;  // m/m; no concreto, com a retração
    explicit operator bool() const { return concrete != 0 || other != 0; }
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
    // Radier e sapata corrida entram no cálculo do prédio, com o recalque deles.
    bool soilShared = false;
    // Laje lisa: faixas entre os pilares travam o prédio contra o vento, como num pórtico, e a laje e a
    // punção são verificadas com os momentos que ele traz.
    bool slabFrames = false;
    StrainOptions strain;
    CombinationOptions combinations;
    bool operator==(const Options&) const = default;
};
}
