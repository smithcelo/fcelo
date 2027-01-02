# Roadmap

## Primeira versão
1. Estrutura do aplicativo  2. Geometria  3. Propriedades  4. Apoios e cargas
5. Solver  6. Resultados  7. Validação e distribuição

Antecipado para a primeira versão, a pedido do usuário: seções paramétricas.

## Etapas futuras

Entregas em pares, cada uma testada pelo usuário: A+B (versão 0.10.0, feita),
C+D (versão 0.11.0, ajustes do usuário na 0.12.0), avisos de tensão e flecha
pedidos pelo usuário (0.13.0), peso próprio e detalhamento de vigas de concreto
pedidos pelo usuário (0.14.0), E (0.17.0 a 0.21.0) e F (0.21.0, com o
detalhamento de pilares e as lajes). Depois do roteiro original: ações e
combinações, vento e paredes (0.22.0); esqueleto, grupos de barras e memorial
em alta resolução, pedidos pelo usuário (0.23.0); sapatas isoladas, itens prontos,
carga das lajes no painel e exibição por tipo (0.24.0); flecha e fissuração das
vigas, diafragma rígido, alternância e combinações mais rápidas (0.25.0).
Solo elástico sob as sapatas e recalque, armadura dupla e de suspensão, sugestão de
seções e padronização (0.26.0). Pranchas de armação em DXF e PDF, preços no
quantitativo e plano de corte do aço (0.27.0). Escadas retas, em L e em U, e poços de
elevador (0.28.0). Correção do vento em prédios com patamares ou nós no meio dos
pilares, achada na comparação com a creche (0.28.1). Ligações viga-pilar flexibilizadas,
torção de compatibilidade, emendas no peso do aço e armadura dupla em flexão composta,
também vindas dessa comparação (0.29.0). Vista 3D com a seção real por tipo de peça e lista
do que falta para aprovar (0.30.0). Lajes de contorno livre (L, balanço, abertura, borda sem
viga) calculadas por malha, e giro 3D mais leve (0.31.0). Lajes treliçadas e nervuradas, e
armadura nas bordas das maciças (0.32.0). Pilar circular, em L e pilar-parede, e regra do
meio do pilar corrigida por apostilas de universidades (0.33.0). Blocos sobre estacas, sapata
de divisa e associada, vigas baldrame, teclas das vistas no 3D, botão do painel de
propriedades e rolagem no detalhamento (0.34.0). Otimização do custo do prédio inteiro, com o
prédio recalculado a cada troca, e dimensionamento de pilares e vigas mais rápido (0.35.0).
Arranjo das barras das vigas por regras de obra, até duas bitolas por face, ancoragem conferida na
largura real dos apoios, pilares que mudam de seção (flambagem do andar inteiro, face alinhada,
passagem das barras), largura dos pilares no cálculo e desenho dos nós (0.36.0).

Nós terminados (altura útil no cruzamento das barras de cima, barras que cabem entre as do pilar,
cortante no nó), estudo de custo com pilares menores nos andares de cima e com a altura das lajes
treliçadas, arranques dos pilares nas fundações e planta de locação (0.37.0).

Laje lisa (apoiada direto no pilar) com punção, conectores e barras contra o colapso progressivo,
sapata corrida e radier sobre base elástica (0.38.0).

Interface por etapas (Modelar a Entregar), considerações do cálculo numa tela só com o botão do solo,
recuperação do trabalho não salvo, projetos recentes, busca e tabela de resultados (0.42.0).

Importação de projetos do Robot: geometria, seções, materiais, apoios e peso próprio (0.43.0).

Planta do arquiteto em DXF no fundo, grupos automáticos por tipo, pavimento e seção, peça em vários
grupos, vista 3D com uma fileira só de botões, plano de corte que não varia e estudo de custo com os
preços do estado (0.44.0).

Pilares do térreo ao topo numa janela só (seção que acompanha o trecho de baixo, alinhamento único),
pilares de fachada, canto e elevador reconhecidos pelas lajes em volta, e pavimento-tipo com a mesma
armadura nos pisos iguais (0.45.0).

Prédio e fundação calculados juntos (radier e sapata corrida), temperatura e retração com aviso de junta
acima de 30 m, e laje lisa ajudando contra o vento, com a armadura e a punção que isso pede (0.46.0).

Muros de arrimo em balanço, reservatórios elevados, apoiados e enterrados, e consolos curtos, com as cargas
no prédio, armação, pranchas e quantitativo (0.47.0).

Conferência com exemplos publicados de vigas, pilares e lajes (docs/conferencia.md), abertura da tampa e vento
nos reservatórios, e barras corridas no piso tracionado pela retração (0.48.0).

Barras de aço pela NBR 8800:2024, com 111 perfis prontos, travamento medido no modelo, contravento só à tração
e sugestão do perfil mais leve (0.49.0).

Ligações metálicas pela NBR 8800:2024: viga pela alma, chapa de topo, base de pilar, emenda e gusset, com
sugestão de medidas, desenho e quantitativo (0.50.0).

Vento em galpões pela NBR 6123: paredes, telhado de duas águas, pressão interna e picos nas terças (0.51.0).

Vigas mistas de aço e concreto: conectores, fase de obra, flecha por fases, costura da laje e prancha (0.52.0).

Encontros do concreto armado: barras de baixo que se cruzam, barras da laje sobre a viga, nó completo em 3D, topo do
pilar, laje como mesa e laje pendurada em viga invertida; vista 3D que só projeta ao girar (0.53.0).

Chapa dobrada pela NBR 14762 (Ue e U simples): faixas finitas, resistência direta, terça com telha; linha com o resumo do cálculo
(0.54.0).

Suporte de terça com parafusos em chapa fina e esmagamento da alma, e perfil Z enrijecido (0.55.0).

Tesouras de chapa dobrada: cartola e tubo, nó soldado dentro do banzo em U, gusset da mão-francesa e exemplo de cobertura (0.56.0).

Montador de coberturas com tesouras, apoio de tesoura com chumbadores e flambagem do conjunto (0.57.0).

Snaps escolhidos um a um, espelhar e girar cópia, no 2D e no 3D; colar em projetos grandes sem espera (0.58.0).

Pranchas de fabricação das tesouras, lista e plano de corte dos perfis, sapatas no montador e aviso de painel solto (0.59.0).

Beiral, uma água só e pilares de oitão no montador, com o vento da parede nos pilares certos e o de baixo do beiral (0.60.0).
Longarinas nas quatro paredes, correntes, portão no oitão e suporte chumbado no pilar de concreto (0.61.0).
Pilares de aço no montador, com bases em pedestal, contravento nas paredes e as ligações da tesoura, das terças e das longarinas neles (0.62.0).
A escola e os museus nos exemplos, com Arquivo > Abrir exemplo; escora no meio dos pilares de aço, beiral além deles e busca de ligações mais rápida (0.63.0).
Trecho enterrado dos pilares no montador, conserto dos galpões já salvos e parafuso do cruzamento da escora (0.64.0).
Janela Hotkeys: todos os comandos por grupo, com troca e criação de teclas (0.65.0). Galpão montado e ligações criadas em menos da metade do tempo, com o mesmo resultado (0.66.0).
Borda do concreto sob a força horizontal, barra de cisalhamento em cruz, estribos do topo no pedestal e comando de refazer as ligações que não atendem (0.67.0).
Quando o usuário mandar:
comparação com a folha do muro, com o livro dele e, mais tarde, com o Robot.

Fora do que foi entregue: rótulas plásticas, grandes deslocamentos em 3D,
sismo, capitéis, estacas em si, pilar-parede composto e lajes com lados inclinados.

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
