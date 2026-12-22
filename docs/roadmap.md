# Roadmap

## Primeira versão
1. Estrutura do aplicativo  2. Geometria  3. Propriedades  4. Apoios e cargas
5. Solver  6. Resultados  7. Validação e distribuição

Antecipado para a primeira versão, a pedido do usuário: seções paramétricas.

## Etapas futuras

Entregas em pares, cada uma testada pelo usuário: A+B (versão 0.10.0, feita),
C+D (versão 0.11.0, ajustes do usuário na 0.12.0), avisos de tensão e flecha
pedidos pelo usuário (0.13.0), peso próprio e detalhamento de vigas de concreto
pedidos pelo usuário (0.14.0), E+F.

Pendências para E (espacial) surgidas no detalhamento: a seção só tem uma
inércia (faltam a segunda e a constante de torção J), o solver é plano e o
detalhamento não dimensiona à torção.


- **A, vigas:** diagramas de deslocamentos e rotações, flechas máximas, cargas
  variáveis e trapezoidais, materiais predefinidos,
  subdivisão automática, mais liberações internas.
- **B, axial:** graus de liberdade axiais, tração e compressão, pórtico plano,
  flexocompressão, excentricidades.
- **C, estabilidade:** flambagem, autovalores, segunda ordem, P-Delta,
  imperfeições, não linearidade geométrica.
- **D, pórticos planos:** vigas e pilares, elementos inclinados, ligações,
  múltiplos pavimentos, diagramas N, V e M.
- **E, espacial:** X, Y e Z, orientação arbitrária, inércias em dois eixos,
  seis graus de liberdade, torção.
- **F, avançado:** dinâmica, modal, não linear, normas, relatórios, exportação.
