Análise de Vigas 0.10.0

Para abrir: extraia o ZIP inteiro e dê duplo clique em AnaliseDeVigas.exe.
Se o Windows mostrar o aviso do SmartScreen: "Mais informações" >
"Executar assim mesmo". Só faça isso se o arquivo veio do repositório do projeto.

PASSO A PASSO
  1. Nó (N): clique para criar os nós (em qualquer ponto do plano X-Y).
  2. Elemento (E): clique em dois nós.
  3. Selecione os elementos e escolha material e seção no painel da direita.
  4. Apoio (A), Rótula (R), Força (P), Momento (M), Distribuída (Q).
  5. Calcular (F5). Depois, DEC (2), DMF (3), DEN (4), Elástica (5) e
     Rotações (6).

DESENHAR E EDITAR
  S                 selecionar (Shift+clique adiciona ou remove)
  Esc               limpa a seleção
  Delete            exclui o que está selecionado
  Ctrl+Z / Ctrl+Y   desfazer / refazer
  Painel da direita: digite X e Y para criar ou mover um nó. Vírgula ou ponto
  decimal.
  Snap e espaçamento da grade ficam na segunda barra.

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

APOIOS, RÓTULAS E CARGAS
  Apoio (A): marque no painel o que ele trava (X, Y, rotação) e clique em um nó.
  Só Y: apoio móvel. X e Y: articulado. As três: engaste. Rotação com uma
  direção: mancal. Só X: móvel de lado. Só rotação: quadrado.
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

DIAGRAMAS
  DEC (2): cortante, positivo acima da viga (lado +y de cada barra).
  DMF (3): momento, desenhado no lado tracionado.
  DEN (4): esforço normal, tração positiva.
  Elástica (5): estrutura deformada, ampliada; valores são as flechas em mm.
  Rotações (6): rotação das seções em mrad.
  Estrutura (1): volta a editar. Máximo e mínimo aparecem em negrito.
  "Escala do diagrama" muda só o desenho, não os valores.

LIMITES DESTA VERSÃO
  Estruturas no plano X-Y (vigas e pórticos planos), análise linear e estática
  de primeira ordem (Euler-Bernoulli). Não entram: flambagem, efeitos de
  segunda ordem, deformação por cortante, peso próprio e terceira dimensão.
  Não há dimensionamento nem verificação normativa. Confira os resultados antes
  de usá-los em um projeto real.

  Ao comparar com o Ftool, desative lá a deformação por cortante.
