#pragma once

// Tipo de análise e seus parâmetros. São gravados no projeto.
namespace viga::solver {

enum class AnalysisType {
    Linear,             // primeira ordem
    PDelta,             // segunda ordem: rigidez geométrica na posição inicial
    LargeDisplacement,  // não linearidade geométrica (formulação corrotacional)
    Buckling            // flambagem elástica linear (autovalores)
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
    // Eixo do desaprumo no 3D: 0 = X, 1 = Y.
    int plumbAxis = 0;
    // Não linearidade física aproximada (NBR 6118, 15.7.3): EI das barras de
    // concreto reduzido a 0,8 nos pilares e 0,4 nas demais.
    bool physicalNonlinearity = false;
    double gammaF = 1.4;  // coeficiente das cargas no γz
    bool operator==(const Options&) const = default;
};
}
