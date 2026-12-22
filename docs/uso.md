Análise de Vigas 0.9.0

Para abrir: extraia o ZIP inteiro e dê duplo clique em AnaliseDeVigas.exe.
Se o Windows mostrar o aviso do SmartScreen: "Mais informações" >
"Executar assim mesmo". Só faça isso se o arquivo veio do repositório do projeto.

PASSO A PASSO
  1. Nó (N): clique para criar os nós.
  2. Elemento (E): clique em dois nós.
  3. Selecione os elementos e escolha material e seção no painel da direita.
  4. Apoio (A), Rótula (R), Força (P), Momento (M), Distribuída (Q).
  5. Calcular (F5). Depois, DEC (2) e DMF (3).

DESENHAR E EDITAR
  S                 selecionar (Shift+clique adiciona ou remove)
  Esc               limpa a seleção
  Delete            exclui o que está selecionado
  Ctrl+Z / Ctrl+Y   desfazer / refazer
  Painel da direita: digite X para criar ou mover um nó. Vírgula ou ponto decimal.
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

APOIOS, RÓTULAS E CARGAS
  Apoio (A): marque no painel o que ele trava (X, Y, rotação) e clique em um nó.
  Só Y: apoio móvel. X e Y: articulado. As três: engaste. Rotação com uma
  direção: mancal. Só X: móvel de lado. Só rotação: quadrado.
  Rótula (R): clique em um nó entre dois elementos; de novo para retirar.
  Força e Momento: informe valor e sentido na barra e clique na viga.
  Distribuída: clique no início e no fim.
  Carga em vermelho ficou fora da viga após uma mudança de geometria.

CÁLCULO
  Calcular (F5) exige material e seção em todos os elementos e uma estrutura
  estável. Reações em verde no desenho; a aba Resultados traz reações, extremos
  de cortante e momento e deslocamentos nos nós.
  Qualquer alteração no modelo descarta o resultado.

DIAGRAMAS
  DEC (2): cortante, positivo acima da viga.
  DMF (3): momento, desenhado no lado tracionado.
  Estrutura (1): volta a editar. Máximo e mínimo aparecem em negrito.
  "Escala do diagrama" muda só o desenho, não os valores.

LIMITES DESTA VERSÃO
  Somente vigas horizontais, análise linear e estática (Euler-Bernoulli).
  Não entram: peso próprio, deformação por cortante e forças horizontais (a
  trava em X não altera o resultado). Não há dimensionamento nem verificação
  normativa. Confira os resultados antes de usá-los em um projeto real.
