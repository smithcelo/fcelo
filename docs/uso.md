Análise de Vigas 0.8.0

Para abrir: extraia o ZIP inteiro e dê duplo clique em AnaliseDeVigas.exe.
Se o Windows mostrar o aviso do SmartScreen: "Mais informações" >
"Executar assim mesmo".

DESENHAR
  N             ferramenta Nó: clique para inserir
  E             ferramenta Elemento: clique em dois nós
  S             ferramenta Selecionar (Shift+clique adiciona ou remove)
  Esc           limpa a seleção
  Delete        exclui o que está selecionado
  Ctrl+Z / Ctrl+Y   desfazer / refazer

VISTA
  Roda do mouse         zoom
  Botão direito ou do meio, arrastando: mover a vista
  F                     enquadrar a estrutura

COORDENADAS
  Painel Propriedades: digite X para criar um nó ou mover o nó selecionado.
  Vírgula ou ponto decimal. O snap e o espaçamento ficam na barra superior.

ARQUIVOS
  Menu Arquivo: salvar e abrir projetos (.viga).

MATERIAIS E SEÇÕES
  Menu Propriedades: criar, alterar e excluir materiais (E) e seções (A, I).
  Selecione um ou vários elementos e escolha material e seção no painel.
  Elementos novos começam com material e seção "Não definido".
  Em Seções, escolha o tipo e digite as medidas: A e I são calculados.
  "Personalizada" permite digitar A e I de um catálogo.
  "Copiar para a biblioteca global" guarda o item para outros projetos; os
  projetos sempre trabalham com cópias.
  Os itens marcados "(exemplo)" são ilustrativos: confira os valores.

Esta versão ainda não tem apoios, cargas nem cálculo.

## Apoios, rótulas e cargas

- **Apoio (A):** marque no painel da direita o que o apoio trava (X, Y, rotação) e clique em um nó.
  O desenho segue as travas: só Y é o apoio móvel embaixo; só X é o mesmo, de lado;
  rotação com uma direção é um mancal; só rotação é um quadrado.
- **Rótula (R):** clique em um nó entre dois elementos; clique de novo para retirar.
- **Força (P)** e **Momento (M):** informe valor e sentido na barra e clique na viga.
- **Distribuída (Q):** clique no início e no fim.
- Selecione uma carga ou um apoio para editar no painel ou excluir com Del.
- Carga desenhada em vermelho ficou fora da viga após uma mudança de geometria.

## Cálculo

- **Calcular (F5):** exige material e seção em todos os elementos e uma estrutura estável.
- As reações aparecem em verde no desenho; a aba **Resultados** traz reações, valores
  extremos de cortante e momento e deslocamentos nos nós.
- Qualquer alteração no modelo descarta o resultado: calcule de novo.
- Não entram no cálculo: peso próprio, deformação por cortante e forças horizontais.
- A pasta `exemplos` tem vigas prontas para abrir e calcular.

## Diagramas

- **DEC (2)** mostra o cortante; **DMF (3)**, o momento; **Estrutura (1)** volta a editar.
- Cortante positivo fica acima da viga. O momento é desenhado no lado tracionado.
- O máximo e o mínimo aparecem em negrito e no alto do desenho.
- A barra **Escala do diagrama** altera só o desenho, não os valores.
