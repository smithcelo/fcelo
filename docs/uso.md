Análise de Vigas 0.13.0

Para abrir: extraia o ZIP inteiro e dê duplo clique em AnaliseDeVigas.exe.
Se o Windows mostrar o aviso do SmartScreen: "Mais informações" >
"Executar assim mesmo". Só faça isso se o arquivo veio do repositório do projeto.

PASSO A PASSO
  1. Nó (N): clique para criar os nós (em qualquer ponto do plano X-Y).
  2. Elemento (E): clique em dois nós.
  3. Selecione os elementos e escolha material e seção no painel da direita.
  4. Apoio (A), Rótula (R), Força (P), Momento (M), Distribuída (Q).
  5. Escolha o tipo de análise ao lado de Calcular e tecle F5. Depois, DEC (2),
     DMF (3), DEN (4), Elástica (5), Rotações (6) e Flambagem (7).

DESENHAR E EDITAR
  S                 selecionar (Shift+clique adiciona ou remove)
  Esc               limpa a seleção
  Delete            exclui o que está selecionado
  Ctrl+Z / Ctrl+Y   desfazer / refazer
  Painel da direita: digite X e Y para criar ou mover um nó. Vírgula ou ponto
  decimal.
  Snap e espaçamento da grade ficam na segunda barra.

SELECIONAR EM GRUPO
  Ctrl+A            todas as barras
  Ctrl+Shift+V      só as vigas (barras horizontais)
  Ctrl+Shift+P      só os pilares (barras verticais)
  Útil para trocar material ou seção de várias barras de uma vez.

LIGAÇÕES SEMIRRÍGIDAS
  Selecione barras e digite a rigidez da mola à rotação no início ou no fim,
  em kN·m/rad. Vazio (ou zero): ligação rígida. Para rótula, use "Momento" nas
  liberações. A espiral no desenho marca a mola.

VISTA
  Roda do mouse                            zoom
  Botão direito ou do meio, arrastando     mover a vista
  F                                        enquadrar a estrutura

ARQUIVOS
  Menu Arquivo: salvar e abrir projetos (.viga).
  A pasta "exemplos" tem vigas prontas para abrir e calcular.

MATERIAIS E SEÇÕES
  Menu Propriedades: criar, alterar e excluir materiais (E) e seções (A, I).
  Elementos novos começam com material e seção "Não definido".
  Nas seções, escolha o tipo e digite as medidas: A e I são calculados.
  "Personalizada" permite digitar A e I de um catálogo.
  "Copiar para a biblioteca global" guarda o item para outros projetos; os
  projetos sempre trabalham com cópias.
  Os itens marcados "(exemplo)" são ilustrativos: confira os valores.
  "Prontos" (em Materiais) adiciona aço (200 GPa), alumínio (70 GPa) ou
  concreto C20 a C50 (módulo secante Ecs da NBR 6118, agregado de granito).
  Cada material pode ter resistência à tração e à compressão (MPa). Vazio: o
  programa não verifica a tensão. Os prontos já vêm com: aço A36 (250), aço
  A572 grau 50 (345), concreto (compressão fck; tração fct,m = 0,3 fck^(2/3),
  sem armadura). O alumínio vem sem resistência, pois depende da liga.
  Projetos salvos antes da 0.13.0 têm materiais sem resistência: preencha em
  Propriedades > Materiais.

APOIOS, RÓTULAS E CARGAS
  Apoio (A): marque no painel o que ele trava (X, Y, rotação) e clique em um nó.
  Só Y: apoio móvel. X e Y: articulado. As três: engaste. Rotação com uma
  direção: mancal. Só X: móvel de lado. Só rotação: quadrado.
  O desenho se vira sozinho para o lado livre (no topo de um pilar, para cima).
  Girar 90° (tecla G ou botão no painel), com o apoio selecionado. Engaste e
  articulado giram só o desenho. Num apoio que trava uma única direção, girar
  troca também o que ele trava (Y vira X): o programa avisa na barra de baixo.
  Pilar biapoiado: o apoio do topo deve travar só X. Se travar Y, a carga do
  topo vai direto para ele e o pilar não é comprimido.
  Rótula (R): clique em um nó entre dois elementos; de novo para retirar.
  Força e Momento: informe valor e sentido na barra e clique na estrutura.
  Distribuída: informe o valor (e, se variar, o valor no fim) e clique no
  início e no fim. Zero em uma das pontas faz a carga triangular.
  Direção da carga: vertical, horizontal, perpendicular à barra ou, na
  distribuída, vertical por metro de projeção horizontal (telhado).
  Excentricidade (força selecionada): distância até o ponto de aplicação;
  o programa soma o momento correspondente.
  Carga em vermelho ficou fora da estrutura após uma mudança de geometria.

LIBERAÇÕES NAS BARRAS
  Selecione barras e marque, no início ou no fim, Momento, Cortante ou Normal:
  o esforço marcado fica nulo naquela ponta. Liberar o Momento em uma ponta
  equivale à rótula interna do lado dessa barra.

CÁLCULO
  Calcular (F5) exige material e seção em todos os elementos e uma estrutura
  estável. Reações em verde no desenho; a aba Resultados traz reações (verticais,
  horizontais e momentos), extremos de N, V, M, flecha e rotação, tensões
  normais extremas (quando a seção é paramétrica) e deslocamentos nos nós.
  Força horizontal exige um apoio que trave X. Se não houver carga horizontal,
  um apoio travando X não é necessário (o programa avisa).
  Qualquer alteração no modelo descarta o resultado.
  V mostra ou esconde as reações no desenho, sem perder o cálculo.

AVISOS NA TELA
  Aparecem depois de calcular, na vista Estrutura. Cada aviso tem sua cor, uma
  faixa no alto, a barra engrossada e uma caixa com o nome da barra, o valor
  permitido e, embaixo, o atuante. Barra com mais de um problema fica listrada.
  VERMELHO: flambagem. "N máximo permitido" é a carga crítica elástica no plano;
  a faixa mostra o fator λ. Os demais resultados não valem nesse caso.
  ROXO: tensão acima da resistência do material, na tração ou na compressão
  (soma de N/A e M/I). Exige seção com tipo e medidas (a "Personalizada" não tem
  altura) e resistência no material. Não considera cisalhamento.
  MARROM: flecha acima do limite L/250. Troque o número no campo "Flecha máx.:
  L/" da segunda barra; vazio ou zero desliga. O valor é salvo no projeto.
  L é o vão entre apoios (ou entre pilares), mesmo que a viga tenha vários
  elementos; num balanço, o comprimento dele. Em Analisar > Imperfeições e
  opções dá para usar o dobro do balanço como vão (critério da NBR 6118).
  A flecha é medida em barras até 45° da horizontal; pilares não entram.
  São avisos com valores sem coeficientes de segurança, e não substituem a
  verificação de norma.

TIPOS DE ANÁLISE
  Linear                 1ª ordem, como nas versões anteriores.
  Segunda ordem          P-Delta: as forças normais atuam na posição deformada.
                         Recusa cargas iguais ou acima da crítica.
  Grandes deslocamentos  não linearidade geométrica: deslocamentos e giros
                         grandes, material elástico, cargas com direção fixa.
  Flambagem              até 6 modos: fator λ (carga crítica = λ x cargas
                         atuais), forma de cada modo e, por barra comprimida,
                         N crítico, comprimento de flambagem e K. Os diagramas
                         de esforços continuam sendo os lineares.
  Analisar > Imperfeições e opções: desaprumo 1/n, imperfeição com a forma do
  1º modo (mm) e número de incrementos de carga. Valem para a segunda ordem e
  para os grandes deslocamentos.
  A aba Resultados compara com a análise linear e, em estruturas com mais de um
  nível, mostra o deslocamento de cada pavimento, o relativo e h/Δ.
  Nas análises não lineares os resultados não se somam: calcule com todas as
  cargas de uma combinação ao mesmo tempo, já multiplicadas pelos coeficientes.

DIAGRAMAS
  DEC (2): cortante, positivo acima da viga (lado +y de cada barra).
  DMF (3): momento, desenhado no lado tracionado.
  DEN (4): esforço normal, tração positiva.
  Elástica (5): estrutura deformada, ampliada; valores são as flechas em mm.
  Em grandes deslocamentos visíveis, o desenho é em escala real.
  Flambagem (7): forma do modo escolhido, sem escala.
  Em pórticos vistos de longe, valores sem espaço são omitidos: aproxime com a
  roda do mouse.
  Rotações (6): rotação das seções em mrad.
  Estrutura (1): volta a editar. Máximo e mínimo aparecem em negrito.
  "Escala do diagrama" muda só o desenho, não os valores.

LIMITES DESTA VERSÃO
  Estruturas no plano X-Y (vigas e pórticos planos), análise estática,
  material elástico (Euler-Bernoulli). Não entram: deformação por cortante,
  peso próprio, plasticidade, flambagem fora do plano ou lateral com torção,
  dinâmica e terceira dimensão. Molas são só de rotação, lineares.
  Não há dimensionamento nem verificação normativa. Confira os resultados antes
  de usá-los em um projeto real.

  Ao comparar com o Ftool, desative lá a deformação por cortante.
