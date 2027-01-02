SIGMA 0.67.0

Para abrir: extraia o ZIP inteiro e dê duplo clique em SIGMA.exe.
Se o Windows mostrar o aviso do SmartScreen: "Mais informações" >
"Executar assim mesmo". Só faça isso se o arquivo veio do repositório do projeto.

A TELA
  Barra de cima em etapas: Modelar, Cargas, Calcular, Resultados, Dimensionar,
  Entregar. Cada aba mostra só os botões daquela etapa. Ao escolher uma ferramenta
  ou um diagrama pelo teclado, a aba certa se abre sozinha. As teclas de sempre
  valem em qualquer aba. Passe o mouse sobre um botão para ver o atalho dele.
  Sempre à mão: Vista 3D (T), Enquadrar (F), Calcular (F5), Propriedades (F4),
  Desfazer, Refazer e a busca. Uma terceira barra aparece só quando a ferramenta
  ou o diagrama tem opções (valor da carga, escala, modo de flambagem).
  Snap e grade ficam embaixo, à direita.

  Considerações do cálculo (aba Calcular, ou a aba ao lado de Propriedades): numa
  tela só, o que o cálculo leva em conta neste projeto: recalque do solo, peso
  próprio, combinações, sobrecarga alternada, laje como diafragma, malha das
  lajes, armadura de borda, largura dos pilares, ligações, torção, tipo de
  análise, flecha limite, imperfeições, temperatura e retração, e laje lisa contra
  o vento.
  - "Recalque do solo nas sapatas": desligado, o prédio é calculado com apoios que
    não cedem, e o campo kv das sapatas isoladas fica apagado. O kv já informado
    continua guardado. Ligado, o kv vira mola no cálculo, como antes. Projeto novo
    começa desligado; projeto salvo com kv abre ligado, com os mesmos resultados.
  - "Prédio e fundação juntos": o mesmo para o radier e a sapata corrida. Desligado,
    eles são calculados à parte, com o kv deles, e o prédio não sente o recalque.
    Desligado de fábrica, também nos projetos antigos. Ver SAPATA CORRIDA E RADIER.

  Busca (Ctrl+F): digite o nome de uma peça (V12, P3, L2, N7) para ir até ela, ou
  o nome de um comando (parede, vento, memorial) para abri-lo.

  Tabela (aba Resultados > Tabela): vigas, pilares, outras barras, lajes,
  fundações e reações, com os maiores esforços, a flecha, o aço e a situação.
  Clique no título de uma coluna para ordenar e numa linha para ir até a peça.
  Peças com o mesmo detalhamento ficam numa linha só.

  Projetos recentes: Arquivo > Abrir recentes. O programa lembra o tamanho da
  janela, os painéis e a última aba. "Exibir > Restaurar os painéis" volta ao
  arranjo de fábrica.
  Painel solto: um clique duplo no título solta o painel, e ele pode cobrir o pé do
  desenho. Quando isso acontece, aparece uma faixa no alto com "Encaixar".

  Recuperação: com alterações não salvas, o programa guarda uma cópia a cada
  minuto, no seu computador. Se fechar sem querer (queda de energia, travamento),
  ao abrir de novo ele oferece "Recuperar", "Descartar" ou "Deixar para depois".
  Recuperar não grava por cima do seu arquivo: só Salvar faz isso. A cópia não
  substitui o Salvar: o que foi feito no último minuto pode não estar nela.

PASSO A PASSO
  1. Nó (N): clique para criar os nós (no desenho 2D: X na horizontal, Z na
     vertical).
  2. Elemento (E): clique em dois nós.
  3. Selecione os elementos e escolha material e seção no painel da direita.
  4. Apoio (A), Rótula (R), Força (P), Momento (M), Distribuída (Q).
     Cada carga tem uma natureza (permanente, acidental ou vento), escolhida na
     terceira barra ao desenhar ou no painel da direita, em "Natureza".
     Aba Cargas, botões "Paredes" e "Vento": o programa calcula essas cargas.
  5. Na aba Calcular, escolha o tipo de análise e tecle F5. Depois, DEC (2),
     DMF (3), DEN (4), Elástica (5), Rotações (6) e Flambagem (7).
  6. Viga ou pilar de concreto: selecione as barras e tecle D para detalhar.
  7. Lajes: tecle L para criá-las nos vãos fechados pelas vigas, ou C para desenhar
     uma de outro contorno (em L, em balanço, com abertura).
  8. Escadas e elevadores: tecle U. Muros de arrimo, reservatórios e consolos: Ctrl+U.
  9. Arquivo > Exportar memorial de cálculo (PDF) ou resultados (CSV).
  As barras horizontais chamam-se V (vigas), as verticais P (pilares) e as
  inclinadas E.

HOTKEYS (Ajuda > Hotkeys, ou F1)
  Todos os comandos do programa, em abas: Arquivo, Desenho, Edição, Vistas, Cargas, Cálculo, Resultados, Dimensionamento,
  Entrega e Ajuda. Em cada aba, primeiro os que têm tecla e embaixo os que não têm, em ordem alfabética.
  - TROCAR OU CRIAR: escolha o comando, clique no campo embaixo, aperte a tecla (ou a combinação com Ctrl, Shift ou Alt) e Gravar.
    Se ela já for de outro comando, a janela diz qual e pergunta antes de passar; o outro fica sem ela.
  - TIRAR E VOLTAR: "Tirar a tecla" deixa o comando sem nenhuma; "Tecla original" volta um; "Voltar todas ao original", todos.
  - BUSCA: procura em todas as abas, pelo nome ou pela tecla.
  - As trocas valem na hora, em todos os projetos, e ficam neste computador; não vão dentro do projeto.
  - FIXAS: X, Y, Z, Tab, Enter, Esc, 0, 9, vírgula, ponto e menos são do desenho. Alt com uma letra abre os menus.
  - Botões e caixas da tela também estão lá: vistas, diagramas do 3D, seção real por tipo, cada snap e as opções do cálculo.
  - Este manual, algumas dicas e as mensagens citam as teclas originais.

PAINÉIS E TECLAS DAS VISTAS
  - Fechou o painel da direita? Botão "Propriedades (F4)" na barra de cima, tecla F4 ou
    menu Exibir. É nele que se mudam seção, material, apoio e cargas do que está
    selecionado. O de mensagens e resultados volta pelo menu Exibir.
  - As teclas 1 a 8 trocam a vista (Estrutura, DEC, DMF, DEN...) também no 3D, com a
    ferramenta Selecionar (S). Com Nó, Elemento ou Laje livre, os números continuam
    entrando como coordenadas.
  - Nas janelas de detalhamento, o desenho tem barra de rolagem quando não cabe: role para
    baixo para ver o diagrama de momentos, e para o lado em vigas compridas.

DESENHAR E EDITAR
  S                 selecionar: clique em barra, nó, apoio ou carga
                    (Shift+clique adiciona ou remove)
  Arrastando        janela de seleção a partir de um ponto vazio. Da esquerda
                    para a direita: só o que está inteiro dentro. Da direita
                    para a esquerda (tracejado verde): tudo o que a janela toca.
  Ctrl+C / Ctrl+V   copiar e colar (abaixo)
  Esc               limpa a seleção
  Delete            exclui o que está selecionado
  Ctrl+Z / Ctrl+Y   desfazer / refazer
  Painel da direita: digite X, Y e Z para criar ou mover um nó. Vírgula ou
  ponto decimal. Z é a cota; Y é a profundidade (0 no desenho 2D).
  Snap e espaçamento da grade ficam embaixo, à direita.

SNAP (onde o cursor gruda)
  Botão "Snap", no rodapé: o clique (ou F3) liga e desliga todos os pontos. A seta ao
  lado abre a lista, com uma caixa para cada um, "Ligar tudo" e "Desligar tudo". Vale
  no 2D e no 3D, para todos os projetos, e o programa lembra a escolha.
  Cada um tem um símbolo, e o nome aparece ao lado do cursor:
  - Nó (quadrado).
  - Meio da barra (triângulo): entre os dois nós dela.
  - Interseção (X): duas barras que se cruzam sem nó. Clicar ali cria o nó e une as
    duas: cada uma é dividida, e elas passam a trabalhar juntas. Barras que só se
    cruzam na tela, uma atrás da outra, não contam. Vale também para o cruzamento de
    linhas da planta em DXF.
  - Centro (círculo): do pilar, na planta de um piso; dos círculos e dos pilares
    retangulares da planta em DXF.
  - Perpendicular (canto reto): ao desenhar uma barra, o ponto da outra em que as duas
    ficam a 90°.
  - Alinhado com um nó (cruz com linha tracejada): a mesma coordenada X, Y ou Z de um
    nó. Se a grade está mais perto do mouse, vale a grade.
  - Sobre a barra (ampulheta): qualquer ponto dela, de passo em passo da grade.
  - Ponta de linha da planta em DXF (losango).
  - Grade: longe de tudo, o cursor anda de passo em passo. F3 não mexe nela; "Desligar
    tudo", sim. Com tudo desligado, o ponto cai exatamente onde o mouse está.
  No desenho 2D, uma barra pode começar ou terminar no meio, na interseção ou na
  perpendicular de outra, e não só num nó.

COPIAR E COLAR
  Selecione o que quer copiar e tecle Ctrl+C. Ctrl+V mostra a cópia em azul
  tracejado, ainda sem gravar nada: mova o mouse e confirme com o clique
  esquerdo ou Enter. Esc cancela.
  A cópia anda em UM eixo só, escolhido pelo movimento do mouse (sobe/desce,
  direita/esquerda ou, no 3D, frente/trás). Na barra que aparece no alto:
  - "Eixo": trave X, Y ou Z, ou escolha "Livre" para mover em qualquer direção.
    No desenho, as teclas X, Y e Z travam; no 2D a vertical é Z (ou Y).
  - "Distância": digite o valor exato (negativo: sentido contrário). Sem
    distância digitada, vale o ponto do mouse, preso à grade e aos nós.
  - "Cópias": várias cópias com o mesmo passo (por exemplo, 3 pavimentos).
  - "Levar cargas" e "Levar apoios".
  Vão junto material, seção, liberações, rótulas, cargas e o detalhamento das
  vigas copiadas por inteiro. Onde a cópia cai sobre um nó que já existe, os
  dois se unem; barra repetida não é duplicada; apoio não é colado sobre nó que
  já fazia parte da estrutura (é o caso dos apoios ao copiar um pavimento).
  Ctrl+Z desfaz a colagem inteira.
  Duplicar um pavimento: Topo ou janela para selecionar, Ctrl+C, Ctrl+V, eixo Z
  e a altura do andar em "Distância".

ESPELHAR (Ctrl+E) E GIRAR CÓPIA (Ctrl+Shift+E)
  Os dois copiam o que está selecionado; o original continua no lugar. Espelhar está na
  aba Modelar e no menu Editar; Girar cópia, no menu Editar e na busca.
  Espelhar:
  1. Selecione os nós e as barras (janela, Shift ou Ctrl+A) e clique em Espelhar.
  2. Clique no ponto por onde passa o eixo do espelho. Os snaps ajudam.
  3. Leve o mouse para o lado em que quer a cópia: ela aparece tracejada. Clique ou
     Enter confirma, Esc cancela.
  - "Lado": deixe por conta do mouse, trave X, Y ou Z (também pelas teclas) ou escolha
    "Eixo inclinado", que usa um segundo ponto.
  - "Eixo em (m)": digite a coordenada do eixo em vez de clicar.
  Girar cópia: clique no centro do giro e gire com o mouse (de 15 em 15 graus, com a
  grade ligada) ou digite o ângulo; positivo é o anti-horário. "Cópias" repete o giro:
  3 cópias de 90° fecham os quatro lados.
  O que acontece com a cópia:
  - Vão junto seções, materiais, rótulas, molas, cargas, apoios, lajes, escadas, poços,
    detalhamento, ligações de aço (se todas as barras do nó foram copiadas) e sapatas e
    blocos de um pilar só. Muros, reservatórios e fundações de vários pilares não vão.
  - O que está em cima do eixo não se repete: nós, barras, apoios e cargas são os mesmos
    para os dois lados.
  - As cargas viram com a estrutura. A que fica inclinada em relação aos eixos é
    dividida em componentes. Carga sua no caso "Vento +X" passa ao caso "Vento −X".
  - O vento calculado pelo programa não vai: refaça-o para a estrutura inteira.
  - Perfil U, T e cantoneira viram também. Cantoneira de abas diferentes pode virar uma
    seção nova, com as abas trocadas. O perfil Z não tem versão invertida na lista: ele
    fica com a aba para o mesmo lado, e o programa avisa.
  - Lajes, escadas e poços só têm lados em X e Y: num eixo inclinado ficam de fora, com
    aviso. O mesmo para apoio que trava só algumas direções.
  - Se o eixo corta uma barra ao meio do caminho e a cópia cairia em cima dela, o
    programa recusa e diz qual é a barra.
  Ctrl+Z desfaz a cópia inteira. Colar passa a levar também ligações e sapatas.

SELECIONAR EM GRUPO
  Ctrl+A            todas as barras, nós e apoios
  Ctrl+Shift+V      só as vigas (barras horizontais)
  Ctrl+Shift+P      só os pilares (barras verticais)
  Útil para trocar material ou seção de várias barras de uma vez.

LIGAÇÕES SEMIRRÍGIDAS
  Selecione barras e digite a rigidez da mola à rotação no início ou no fim,
  em kN·m/rad. Vazio (ou zero): ligação rígida. Para rótula, use "Momento" nas
  liberações. A espiral no desenho marca a mola.
  No prédio todo: Analisar > Ligações viga-pilar. "Flexíveis" põe uma mola em cada
  ponta em que uma linha de vigas de concreto TERMINA num pilar: 4EI/l do pilar
  (largura limitada a 1,5 vez a da viga) dividida por 1, 2, 3 ou 4. O pilar recebe
  menos momento, o vão da viga recebe mais e o prédio desloca mais. Vigas que
  continuam do outro lado do pilar seguem contínuas, e a ligação que você definiu
  numa barra não muda. A NBR 6118 não fixa o divisor: a escolha é do projetista, e
  o desenho não mostra essas molas (os Resultados e o memorial dizem quantas são).

VISTA
  Roda do mouse                            zoom
  Botão direito ou do meio, arrastando     mover a vista
  F                                        enquadrar a estrutura

VISTA 3D (botão "Vista 3D" ou tecla T)
  O programa abre na vista que você escolheu por último (na primeira vez, 3D), também
  em projeto novo ou plano. A barra de coordenadas (X, Y, Z, L e ângulos) é só do 3D.
  Num projeto plano, os diagramas aparecem no desenho 2D; o botão "Estrutura" volta
  para o 3D, se era onde você estava. No 2D, o canto de baixo diz que é o desenho 2D.
  Z é a cota; X e Y formam a planta. Seu projeto 2D é o plano Y = 0.
  A vista 3D desenha, lança apoios e cargas e mostra o resultado do cálculo.
  A estrutura passa a ser calculada em 3D quando algum nó sai do plano Y = 0 ou
  quando há carga fora dele (força em Y, momento em torno de X ou de Z). Aí o
  desenho 2D não a mostra mais; desfazendo (Ctrl+Z) o que está fora do plano,
  ele volta.

  Botão direito, arrastando                girar
  Botão do meio (ou Shift+direito)         mover
  Roda / F                                 zoom / enquadrar
  Isométrica, Topo, Frente, Lateral        vistas prontas
  Cargas                                   mostra ou esconde as cargas

  Coordenadas (barra de baixo)
  - Os campos X, Y, Z acompanham o mouse. "travar" (ou as teclas X, Y, Z, ou
    digitar um valor) fixa a coordenada: com uma travada o mouse anda num
    plano; com duas, numa linha; com três, o ponto está definido.
  - Começa com Z travado em 0. Para desenhar no primeiro pavimento, digite a
    cota em Z (por exemplo 3).
  - Digite o valor, Tab passa ao próximo campo, Enter cria o nó ou o ponto da
    barra. Campo vazio destrava. Basta começar a digitar sobre o desenho.
  - X, Y, L e ângulos apenas digitados valem só para o próximo ponto. A cota Z
    digitada e o que estiver marcado em "travar" ficam até você destravar.
  - Relativo (@): X, Y e Z passam a contar a partir do início da barra ou do
    último nó. "@3" num campo faz o mesmo.
  Snap (botão no rodapé, ou F3; ver SNAP)
  - Com o mouse sobre um nó ou uma barra, o ponto é pego ali mesmo que a cota Z
    travada seja outra: quadrado verde "nó N7", ampulheta "sobre E3". Não é
    preciso mexer no campo Z para ligar um pavimento a outro.
  - A cota travada continua valendo para o ponto seguinte no vazio. As travas
    de X, Y, L e ângulos continuam mandando.
  - Desligado (F3), a cota travada vence e o mouse segue só a grade.

  Apoios e rótulas
  - Apoio (A) e clique em um nó. No painel, seis travas: X, Y, Z e os giros em
    torno de X, Y e Z. Botões: "Engaste (tudo)" (é o padrão em 3D),
    "Articulado (X, Y, Z)" e "Sem apoio".
  - Apoios lançados no desenho 2D travam só o que existe no plano (X, Z e giro
    em Y). Numa estrutura 3D, troque-os por engaste ou marque as outras travas;
    senão o programa avisa que a estrutura se move.
  - Rótula (R): clique no nó.

  Cargas
  - Força (P): vertical (Z), horizontal (X ou Y) ou perpendicular à barra.
  - Momento (M): em torno de X, de Y (o "de frente", como no 2D) ou de Z.
  - Distribuída (Q): um clique numa barra carrega a barra toda (se ela estiver
    selecionada, todas as selecionadas). Ou clique num nó e depois em outro
    nó ou ponto, para carregar o trecho entre eles.
  - Na ferramenta Selecionar, clique no valor ou no desenho da carga para
    selecioná-la; Delete exclui, o painel altera.

  Cálculo 3D (F5)
  - Linear, com flexão nos dois sentidos, força normal e torção. O peso próprio
    entra se a caixa estiver ligada.
  - Na vista: reações em verde (V mostra ou esconde). A deformada ampliada
    (tracejado roxo) só aparece em Elástica (5) ou na caixa "Deformada".
  - Painel: com um nó selecionado, as reações; com uma barra, máximos e mínimos
    de N, cortantes, torção e momentos.
  - Aba Resultados: reações (com a soma), esforços por barra e deslocamentos.
  - "Girar seção" (painel da barra): gira a seção em torno do próprio eixo, em
    graus. Sem girar, a altura da viga fica na vertical e a altura do pilar
    fica alinhada com X, como no 2D.

  Diagramas sobre a estrutura
  - Depois de calcular, marque N, V, T e/ou M na linha "Diagramas" (marcar já
    calcula). Os botões DEC (2), DMF (3) e DEN (4) mostram um de cada vez;
    Estrutura (1) tira todos, e também a deformada.
  - N em verde-azulado (positivo é tração), V em azul, T em marrom, M em
    magenta, no lado tracionado. Cheio: plano da altura da seção (Vy, Mz);
    tracejado: plano lateral (Vz, My).
  - Escritos os valores das pontas e dos picos de cada barra.
  - Passe o mouse sobre uma barra: os seis esforços e o deslocamento naquele
    ponto. Sem diagrama marcado, a leitura aparece na barra selecionada.
  - "Escala" aumenta ou reduz o desenho, sem mudar os valores. T e M marcados
    juntos usam a mesma escala.
  - Quando o plano de um diagrama fica de frente para a vista (por exemplo,
    momentos verticais vistos de cima), ele é rebatido para o papel.
  - Valores que cairiam uns sobre os outros se afastam, com um fio até o ponto.
    Sem lugar, ficam de fora e o programa conta quantos no canto: aproxime com
    a roda, marque menos diagramas, desligue "Cargas" ou clique na barra (a
    selecionada mostra tudo).
  - Com um diagrama na tela, as cargas ficam mais claras e a barra de
    coordenadas sai, para o desenho ter mais espaço.

  Sinais no 3D
  - Forças e reações: positivas no sentido do eixo (Z para cima).
  - Momentos em X e Z: regra da mão direita. Momento em Y: positivo no sentido
    anti-horário visto de frente, igual ao 2D (os números de um pórtico plano
    não mudam).
  - Esforços em cada barra, nos eixos dela: x do começo ao fim, y na direção da
    altura da seção. Mz é o momento principal (o do plano vertical numa viga),
    My o lateral e T a torção.

  Torção e materiais
  - A torção usa G = E / [2 (1 + ν)]. Coeficiente de Poisson vazio: 0,2.
  - Nas seções por medidas, a inércia lateral e a constante de torção J são
    calculadas. Na "Personalizada", informe as duas em Propriedades > Seções.

  Cores, avisos e detalhamento no 3D
  - "Cores" (ligada): cada barra é colorida pela tensão que o esforço
    causa, em comparação com a barra mais solicitada: azul < 20%, ciano 20 a
    40%, verde 40 a 60%, laranja 60 a 80%, vermelho > 80%. Usa o momento (ou o
    primeiro diagrama marcado). Os diagramas são preenchidos com a mesma escala.
    É uma comparação entre barras: vermelho aqui não quer dizer que não passa.
  - Vigas e pilares detalhados usam outra escala, a do aproveitamento (atuante
    sobre permitido): verde < 60%, verde-amarelado 60 a 80%, amarelo 80 a 100%,
    vermelho > 100% ou não atende. A legenda na tela mostra as duas.
  - Tensão acima da resistência (roxo) e flecha acima do limite (marrom):
    faixa no alto e, sem diagramas na tela, contorno na barra (a cor de tensão
    continua por dentro) e caixas com o permitido e o atuante. Com a escala
    desligada, a barra inteira leva a cor do aviso. A tensão soma N, Mz e My nos cantos da seção. A
    flecha é o maior afastamento da barra em relação à corda entre os apoios,
    em qualquer direção. Uma viga apoiada em outra viga (que chega a pilares
    dos dois lados) é tratada como apoiada nesse ponto.
  - Detalhamento: selecione a viga e tecle D. A viga detalhada passa a ser
    colorida pelo aproveitamento (como no DEC e DMF do 2D).

  Análises além da linear (3D)
  - Segunda ordem (P-Delta) e Flambagem (7) funcionam como no 2D (abaixo, em
    TIPOS DE ANÁLISE). Na flambagem 3D, cada modo pode sair em qualquer direção
    (inclusive torção do andar). Grandes deslocamentos só existem no 2D.
  - γz (NBR 6118, 15.5.3) nas direções X e Y aparece na aba Resultados quando há
    carga horizontal; γz até 1,1 indica nós fixos. A norma só o admite com 4
    andares ou mais (abaixo disso, é indicação). O coeficiente das cargas usado
    nele fica em Analisar > Imperfeições e opções (1,4); com as combinações
    ligadas, vale o maior γz das últimas, no alto da aba Resultados.
  - "Não linearidade física" (mesma janela): reduz o EI do concreto (0,8 nos
    pilares, 0,4 nas demais), aproximação da NBR 6118, 15.7.3, para os efeitos
    globais de 2ª ordem. Não é cálculo com rótulas plásticas.
  - Desaprumo: escolha a direção (X ou Y).

  Frequências naturais (Analisar > Frequências naturais, F9)
  - Frequências, períodos, forma de cada modo (animada) e quanto da massa cada
    um mobiliza em X, Y e Z. O peso próprio das barras sempre conta como massa;
    das cargas, só as verticais para baixo, na porcentagem escolhida. As lajes
    contam com peso próprio, revestimento e sobrecarga.
  - Não há verificação automática de conforto (frequência mínima da NBR 6118,
    23.3): compare o resultado com a sua excitação.


  Barras (ferramenta Elemento)
  - Clique (ou digite) o início e depois o fim. A próxima barra parte do fim
    da anterior. Esc (ou clique direito sem arrastar) encerra.
  - L (comprimento), Ângulo (em planta, a partir do eixo X) e Inclin. (em
    relação à horizontal; 90° é um pilar) também podem ser travados.
  - Só L travado: o mouse gira a barra em volta do início, de 15 em 15 graus
    com o snap ligado.
  - Ao travar uma inclinação, o Z = 0 inicial é solto para a barra subir.

  Vistas por plano (lista "Mostrar")
  - Planta na cota Z: só o que está naquela cota; os pilares que passam por
    ela aparecem como quadrados. Novos nós caem na cota.
  - Elevação no plano Y ou X: só o que está contido naquele plano.
  - Só a seleção: isola o que estiver selecionado.
  - O filtro é apenas da vista: nada é excluído.

ESQUELETO E GRUPOS
  Esqueleto (K): só barras, nós e apoios, em 2D e 3D, mesmo depois de calcular.
  Somem deformada, diagramas, cargas, reações, cores, lajes e avisos. K de novo
  volta ao que estava; pedir um diagrama também sai do esqueleto.

  Vigas, Pilares, Lajes, Sapatas, Escadas (botão "Exibir" acima do desenho 3D, em
  "Peças", e no menu Exibir): ligam e desligam o tipo inteiro.

  Grupos (aba ao lado de Propriedades, ou Ctrl+G). A lista tem quatro partes:
  - Meus grupos: os que você cria. Selecione as peças, clique em "Novo grupo" e
    digite o nome. Uma peça pode estar em vários ao mesmo tempo ("Vigas externas"
    e "Bloco A").
  - Por tipo, Por pavimento e Por seção: o programa monta sozinho e mantém em dia.
    Trocou a seção de uma viga, ela muda de lugar na lista. O nome da seção vem das
    medidas de verdade (V20x40, P20x40), não do nome digitado na biblioteca.
  Como usar:
  - Desmarcar uma linha tira do desenho o que é dela, com os nós, apoios, cargas,
    reações e diagramas. Peça que está em dois grupos some se um deles for
    desmarcado. "Ver só isto" tira todo o resto; "Ver tudo" volta.
  - Com Ctrl, escolha linhas de partes diferentes para cruzar: V20x40 + Piso 3,00
    são as vigas 20 × 40 daquele piso. Duas linhas da mesma parte somam. "Selecionar"
    marca essas peças no desenho, e daí você troca seção, carga ou material de uma vez.
  - "Pôr seleção aqui" e "Tirar seleção daqui" mudam um grupo seu; a peça continua
    nos outros. No painel da direita, em "Grupos", dá para marcar os da peça.
  - O cálculo usa SEMPRE a estrutura toda. Uma faixa acima do desenho conta o que
    está oculto e tem o atalho "Mostrar tudo". O que está oculto não é selecionado
    nem apagado sem aviso, e o memorial traz sempre tudo.
  - Dividir, copiar e colar mantêm os grupos. Excluir um grupo não exclui nada da
    estrutura. Os grupos ficam no projeto; o que está oculto, não.

PILARES DO TÉRREO AO TOPO (botão "Pilares" na aba Modelar)
  Uma janela para o pilar inteiro, do apoio ao último piso, sem depender do pavimento-tipo.
  Escolha um ou mais pilares na lista (Ctrl, Shift ou Ctrl+A) ou no desenho; o que você
  fizer vale para todos os escolhidos, num passo só de desfazer.
  - Seção: a tabela tem um trecho por linha, do topo para baixo. Ao trocar a seção de um
    trecho, os de cima que eram iguais a ele acompanham, até o próximo que tiver seção
    própria. Exemplo: 40x60 embaixo; 30x60 no 1º pavimento vale até o 5º; 30x40 no 6º vale
    até o topo. Mudando depois o 1º para 25x60, mudam do 1º ao 5º, e o 6º fica como está.
  - "= a de baixo" faz o trecho voltar a seguir o de baixo.
  - "Os trechos de cima acompanham" desmarcado: a troca vale só para aquele trecho.
  - "Vincular" liga os trechos que já são iguais ao de baixo, sem mudar seção nenhuma. A
    partir daí, trocar a seção no painel Propriedades também leva os de cima junto.
    "Soltar" desfaz.
  - Coluna "Repare": seção maior que a de baixo (a sobra fica sem apoio) e quanto o eixo
    anda onde a seção muda, com o momento que isso cria (N·e). Esse momento já entra no
    cálculo do prédio todo.

  Alinhamento onde a seção muda: nove botões, vistos em planta (centro, quatro faces e
  quatro cantos). Vale para o pilar inteiro. Pelo centro, um pilar de 20 sobre um de 30
  fica com 5 cm de sobra de cada lado; por uma face, os 10 cm vão para o outro lado.
  - O programa olha as lajes em volta e diz onde o pilar parece estar: interno, fachada,
    canto, quina interna (prédio em L) ou junto ao elevador. A sugestão (contorno laranja) é a face
    de fora no mesmo plano na fachada, o canto de fora no canto, a face do poço junto ao
    elevador e o centro nos internos. "Usar a sugestão" aplica a cada pilar a dele.
  - É sugestão: nada muda sozinho. "?" na lista e "Confira" na janela avisam do que pode
    enganar: sacada, recuo entre pavimentos, vão sem laje, pilar aberto dos dois lados.
  - No desenho, a linha laranja é a face alinhada; a pontilhada roxa, a sugerida, quando
    é outra.
  - O filtro em cima da lista mostra só os de fachada, de canto etc. e já os seleciona.
  - Pilar em L ou girado em relação ao trecho de baixo fica pelo centro.
  - Pilar que muda de lugar de um piso para outro precisa de viga de transição: o programa
    não faz isso com o alinhamento.

PAVIMENTO-TIPO (botão "Pavimento-tipo" na aba Modelar)
  Diz ao programa que alguns pisos são iguais. Escolha o piso-modelo, marque os que se
  repetem e clique em "Repetir nos pisos marcados". A última coluna mostra, antes, o que
  entra, sai ou muda em cada um para ficar igual; se houver mudança, ele pergunta.
  - Daí em diante, mexer numa viga, numa laje ou numa carga de um deles (seção, posição,
    carga, viga nova, exclusão, dados do detalhamento) muda todos, num passo só de desfazer.
  - Ficam de fora: pilares, apoios, escadas, elevadores e as cargas de vento.
  - "Soltar os marcados": o piso fica como está e para de acompanhar.
  - Mesma armadura em todos: cada viga é dimensionada para os esforços da mesma viga em
    todos os pisos do tipo, e sai a do pior. Na obra e na prancha é um desenho só. Gasta um
    pouco mais de aço; desmarque para cada piso ter a sua. Onde o pilar muda de tamanho,
    a ancoragem na ponta da viga pode ser diferente, e a prancha separa.
  - "Sugerir seções": se a mesma viga receber seções diferentes em dois pisos, fica a maior. O estudo
    de custo já escolhe uma seção só para os pisos iguais.
  - Excluir tudo de um piso não esvazia os outros: ele sai do tipo.
  - Em "Piso-modelo" aparecem todas as cotas com vigas ou lajes, inclusive patamares.

PLANTA DO ARQUITETO NO FUNDO (Arquivo > Planta de fundo, ou "Planta" na aba Modelar)
  Põe um DXF atrás do desenho 3D, em cinza, para lançar a estrutura por cima. É só
  referência: não entra no cálculo, no memorial nem nas pranchas.
  1. "Abrir DXF". Se o arquivo for DWG, abra no programa de desenho e salve como DXF
     (texto, não binário): o SIGMA não lê DWG.
  2. Piso: a cota em que a planta aparece. "Todos os pisos" mostra em qualquer planta.
     Cada piso pode ter a sua; a segunda planta já entra no mesmo lugar da primeira.
  3. Escala: o programa usa a unidade do arquivo quando ela faz sentido e, se não fizer,
     supõe uma e avisa. CONFIRA SEMPRE: "Clicar em dois pontos", clique em dois pontos de
     distância conhecida (uma cota, um vão), digite a distância real e "Aplicar".
  4. Posição: "Clicar num ponto" (o canto de um pilar, por exemplo), digite onde ele fica
     em X e Y e "Levar". "Girar 90°" gira em torno desse ponto.
  5. Camadas: desligue o que atrapalha (móveis, cotas, hachuras). As que estão desligadas
     no arquivo já entram desligadas.
  Ao desenhar nós, barras e lajes no piso da planta, o cursor gruda nas pontas, nos
  cruzamentos e no centro dos pilares retangulares dela. Isso segue o botão "Snap" e a lista dele.
  Nós e barras da sua estrutura continuam valendo mais que a planta.
  - O projeto guarda o caminho do DXF, não uma cópia. Deixe os dois na mesma pasta e
    leve-os juntos. Se não achar o arquivo, o projeto abre normalmente e avisa;
    "Trocar arquivo" aponta o novo, na mesma posição e escala. Serve também quando o
    arquiteto manda uma revisão.
  - Lê linhas, polilinhas, arcos, círculos, elipses, curvas, blocos, cotas e textos. Não lê
    hachuras, imagens nem referências externas (XREF): se a planta usa XREF, no programa de
    desenho escolha "Vincular" (Bind) antes de salvar. Linha tracejada aparece contínua.
  - A planta aparece na vista 3D. No desenho 2D (elevação) ela não aparece.

VER COM A SEÇÃO REAL (3D)
  Tecla W ou botão "Seção real" acima da vista 3D. Desenha as peças com
  volume, nas medidas da seção, em vez de só o eixo.
  - No botão "Exibir", em "Com a seção real", cada tipo liga e desliga sozinho: Vigas, Pilares (e barras inclinadas), Lajes,
    Sapatas e Escadas. As lajes tampam o que está embaixo: desligue-as para ver as vigas.
  - Isso é diferente de "Peças", no mesmo botão, que tira o tipo do desenho.
  - Clicar em qualquer face seleciona a peça. O que está atrás de outra não é
    selecionado. Os nós somem na ferramenta Selecionar e voltam nas de desenho.
  - As cores continuam: solicitação, aproveitamento das peças detalhadas e avisos.
  - Na planta (Mostrar > Planta na cota Z), os pilares aparecem cortados, com a seção.
  - Vigas e lajes têm o topo na cota dos nós, como o piso. É só o desenho: o cálculo usa
    os eixos. Barra sem medidas (seção personalizada ou por definir) fica só com o eixo.
  - O memorial em PDF ganhou uma figura assim.
  - Em estruturas grandes, só os textos somem enquanto a vista gira, anda ou aproxima, e voltam ao
    parar. Diagramas, cargas, reações, deformada e seções continuam à vista. Se o computador não
    acompanhar, os quadros em movimento saem um pouco menos nítidos; o parado, não. Na planta, os quadrados e os nomes dos pilares ficam.

RESUMO DO CÁLCULO
  Depois do F5, uma linha acima das abas de baixo diz quanto tempo levou, quantas barras e combinações entraram, quantas
  peças foram verificadas, quantas coisas não passam e o que ficou de fora. Vermelho: algo não passa. Laranja: há barra sem
  verificação ou algo por fazer. Verde: tudo verificado, e passa.
  Um clique abre "O que falta". Isso não aprova o projeto: a conferência é do engenheiro responsável.

O QUE FALTA PARA APROVAR (F8, ou a aba "O que falta")
  Uma lista só, da estrutura toda, com três situações:
  - Não passa: o que o programa verificou e reprovou.
  - Falta fazer: barras sem material ou sem detalhamento, apoios sem sapata, falta calcular.
  - Atenção: não reprova, mas pode mudar o resultado (γz acima de 1,1 na análise
    linear, combinações desligadas).
  Cada linha diz o que houve e o que fazer. "Ir até a peça" (ou dois cliques) seleciona,
  enquadra e mostra de novo o que estiver oculto. "Abrir a janela dela" leva ao
  detalhamento, às lajes, sapatas ou escadas. A lista se refaz a cada mudança.
  LISTA VAZIA NÃO É PROJETO APROVADO: ela só cobre o que o programa verifica. Veja em
  "O que o detalhamento faz e não faz" o que fica de fora.

ARQUIVOS
  Menu Arquivo: salvar e abrir projetos (.viga).
  - "Exportar memorial de cálculo (PDF)": critérios, materiais, geometria,
    cargas, figuras com os diagramas, resultados, detalhamento de vigas,
    pilares, lajes e sapatas e o quantitativo. Se faltar cálculo, ele calcula antes.
    As figuras saem a 380 pontos por polegada; o texto é vetorial.
  - "Exportar pranchas de armação (DXF ou PDF)": planta de locação, vigas (elevação, barras N1, N2...,
    cortes e estribos), pilares por lance, lajes por piso (armadura de baixo e de cima),
    sapatas e blocos (planta, corte e arranques dos pilares), relação e resumo do aço. Folhas A3, A2 ou A1, conforme o
    tamanho; peças iguais saem num desenho só, com a quantidade. O DXF abre no AutoCAD,
    QCAD, LibreCAD e outros: 1 unidade = 1 cm, para plotar em 1:50 (cortes, estribos e
    sapatas em 1:25, com as medidas reais escritas). O PDF sai no tamanho da folha.
    Só entra o que atende; a mensagem no fim diz o que ficou de fora. Não traz formas
    nem emendas desenhadas. "Detalhes dos nós" traz as pontas das
    vigas nos apoios, e os pilares, as passagens entre lances. Confira antes de mandar para a obra.
    A PLANTA DE LOCAÇÃO é a primeira folha: pilares do primeiro lance, fundações e estacas, com
    eixos, cotas entre eles e acumuladas, e quadros com as coordenadas, a carga de serviço em
    cada pilar e o centro de cada fundação. A origem é o cruzamento do eixo 1 com o eixo A. Sai em
    1:50, 1:100 ou 1:200, conforme o tamanho do prédio. Os eixos passam no centro dos pilares:
    confira com a arquitetura e com os limites do terreno.
  - "Exportar lista de materiais e custos (Excel ou PDF)": o custo do geral para o detalhe. Veja
    LISTA DE MATERIAIS E CUSTOS.
  - "Exportar resultados para planilha (CSV)": reações, deslocamentos, esforços
    a cada 0,5 m, armaduras e quantitativo, separados por ";" e com vírgula
    decimal (abre direto no Excel em português).
  Projeto gravado antes da 0.40.0: ao calcular, uma janela lista as peças em que as regras de
  armação mudaram, e por quê (também em Analisar > O que mudou na armação). Nada do desenho muda.
  Projetos com lajes ou pilares detalhados são gravados no formato 6.0: versões
  anteriores à 0.21.0 não os abrem.
  EXEMPLOS (Arquivo > Abrir exemplo): a escola, os dois museus, prédios, galpões e as vigas de referência que vêm na pasta
  "exemplos", ao lado do programa. O exemplo abre como cópia sem nome: você mexe à vontade, e salvar pede outro lugar.

IMPORTAR DO ROBOT (Arquivo > Importar do Robot)
  Abre um projeto do Robot (.rtd, ou a cópia .rtb) como projeto novo do SIGMA. O arquivo do Robot não é alterado,
  e o Robot não precisa estar instalado.
  - Vêm: nós (com o mesmo número), barras, seções, materiais, apoios engastados e o peso próprio.
  - Depois de importar, uma janela lista o que veio e o que você precisa conferir.
  - Os nomes das barras mudam (P1, V1...). A aba Mensagens mostra a barra do Robot de cada uma. Uma barra que
    passa por vários nós vira um trecho entre cada par de nós.
  - Ainda não vêm: as outras cargas, combinações, lajes e paredes, rótulas nas pontas, excentricidades e o giro da
    seção. O programa avisa quando o arquivo tem algum deles.
  - Apoios que não são engaste entram pelo nome (rotulado, articulado) ou como engaste, sempre com aviso.
  - Seção em forma de perfil vem com a área e as inércias, sem o desenho: calcula, mas não detalha.
  Para comparar os dois programas, use as mesmas cargas e olhe a combinação "Característico" (sem coeficientes).

MATERIAIS E SEÇÕES
  Menu Propriedades: criar, alterar e excluir materiais (E) e seções (A, I).
  Elementos novos começam com material e seção "Não definido".
  Nas seções, escolha o tipo e digite as medidas: A e I são calculados.
  "Personalizada" permite digitar A e I de um catálogo.
  "Copiar para a biblioteca global" guarda o item para outros projetos; os
  projetos sempre trabalham com cópias.
  Os itens marcados "(exemplo)" são ilustrativos: confira os valores.
  Concretos C20 a C50, aços e seções usuais (retangulares de 14x30 a 40x80 e
  quadradas de 20 a 60 cm) já aparecem nas listas de Material e Seção do painel,
  depois dos itens do projeto. Ao escolher, o item entra no projeto; não é preciso
  salvar nada antes. "14 cm" é o menor lado de pilar que a NBR 6118 aceita.
  "Prontos" (em Materiais) adiciona aço (200 GPa), alumínio (70 GPa) ou
  concreto C20 a C50 (módulo secante Ecs da NBR 6118, agregado de granito).
  Cada material pode ter resistência à tração e à compressão (MPa). Vazio: o
  programa não verifica a tensão. Os prontos já vêm com: aço A36 (250), aço
  A572 grau 50 (345), concreto (compressão fck; tração fct,m = 0,3 fck^(2/3),
  sem armadura). O alumínio vem sem resistência, pois depende da liga.
  Projetos salvos antes da 0.13.0 têm materiais sem resistência: preencha em
  Propriedades > Materiais.
  As listas de materiais, seções e grupos vêm em ordem alfabética, com os números pelo
  valor. No painel, o que já está no projeto aparece primeiro e, depois do traço, o que
  vem pronto.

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
  Força horizontal exige um apoio que trave X (ou Y, em 3D). Se não houver carga horizontal,
  um apoio travando X não é necessário (o programa avisa).
  Qualquer alteração no modelo descarta o resultado.
  V mostra ou esconde as reações no desenho, sem perder o cálculo.

ESCALA DE CORES ANTES DO DETALHAMENTO
  No DEC (2), DMF (3) e DEN (4), a área do diagrama das barras ainda sem
  detalhamento vem HACHURADA e colorida pela tensão (M/W, V/A ou N/A) em
  comparação com a barra mais solicitada: azul < 20%, ciano 20 a 40%, verde 40
  a 60%, laranja 60 a 80%, vermelho > 80%. A barra recebe a cor do seu pior
  ponto. Serve para ver de cara onde está o maior esforço; não é verificação:
  vermelho quer dizer "a mais solicitada", não "reprovada". Se alguma seção não
  tiver as medidas, a comparação é pelo próprio esforço (a legenda diz).

TELA MAIS LIMPA E RÁPIDA
  Botões "Valores" e "Avisos" na aba Resultados (ou no menu Exibir):
  - Valores desligado: os diagramas ficam só com as formas e as cores, sem
    números. É o que mais alivia em estruturas grandes.
  - Avisos desligado: some o que não passou (faixas, barras destacadas e caixas);
    uma linha discreta lembra que há avisos.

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
  L/" da aba Calcular (ou em Considerações); vazio ou zero desliga. O valor é salvo no projeto.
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
  cargas de uma combinação ao mesmo tempo. Com as combinações ligadas, o programa
  já faz isso, com os coeficientes.

AÇÕES E COMBINAÇÕES (F7)
  Projetos novos já vêm com as combinações ligadas. Projetos feitos antes da
  0.22.0 abrem com elas desligadas, para não mudar o que você já conferiu:
  confira a natureza das cargas e ligue em Analisar > Ações e combinações.
  - Natureza das cargas: G permanente, Q acidental, W vento, com um caso para
    cada sentido (+X, −X, +Y, −Y). Dois sentidos do vento nunca atuam juntos.
    Peso próprio, paredes e revestimento das lajes são G; a sobrecarga das lajes
    é Q. Na tela: G na cor de sempre, Q em roxo, W em verde-azulado.
  - Na janela: o uso do prédio preenche ψ0, ψ1 e ψ2 (NBR 6118, tabela 11.2), e
    todos os coeficientes podem ser mudados. A lista mostra as combinações.
  - Últimas (ELU, NBR 8681): 1,4 G ou 1,0 G (quando a permanente alivia) com
    1,4 da variável principal e 1,4·ψ0 das outras.
  - De serviço (ELS): quase permanente, frequentes e raras.
  - Cada combinação é calculada inteira, também em segunda ordem.
  Dimensionamento: vigas, pilares e lajes atendem à pior das últimas em cada
  ponto; a janela do detalhamento diz qual combinação manda. O γf de cada
  detalhamento deixa de valer (fica cinza).
  "Combinação na tela", logo acima do desenho: escolhe o que aparece.
  - "Característico: G + Q": sem coeficientes e sem vento (é o que abre).
  - "Envoltória ELU": o maior e o menor valor entre as últimas, em duas curvas.
  - Uma combinação: diagramas, reações, deslocamentos e só as cargas dela.
  Trocar o que se mostra não muda avisos nem dimensionamento.
  Aba Resultados: envoltória por barra e das reações (com o número da combinação
  que manda), maior γz, e o deslocamento do vento na combinação frequente contra
  H/1700 no topo e Hi/850 entre pavimentos (NBR 6118, tabela 13.3).
  Com todos os pilares de aço valem os limites da NBR 8800, com o vento inteiro: H/300 no
  topo dos pilares de um galpão; H/400 no topo e Hi/500 entre pisos em prédio de mais andares.
  Avisos: a tensão usa a pior das combinações raras. A flecha usa a quase
  permanente nas barras de concreto e a pior das raras nas demais.
  Alternância da sobrecarga: marque a caixa na janela. Entram combinações com Q em
  vãos alternados (xadrez entre vãos e pisos) e em vãos vizinhos, em X e em Y,
  pelos eixos dos pilares. A NBR 6118 (14.6.6.3) dispensa quando a sobrecarga é de
  até 5 kN/m² e no máximo metade da carga total; acima disso, os Resultados avisam.
  Vale para vigas, pilares e sapatas; as lajes são calculadas com tudo carregado.
  Não entram: ações excepcionais e de construção.

TEMPERATURA E RETRAÇÃO (Considerações do cálculo > Cargas)
  O piso encurta (retração e frio) e alonga (calor), e puxa ou empurra os pilares, mais nos das
  pontas. Até 30 m sem junta o costume é desprezar; acima disso, os Resultados avisam. Desligada de
  fábrica. Só funciona com as combinações ligadas.
  - Temperatura: a mesma em toda a estrutura, ±10 °C no início. A NBR 6118 (11.4.2.1) pede de 10 a
    15 °C em peças de até 50 cm e de 5 a 10 °C em peças maciças de mais de 70 cm.
  - Retração: 15 × 10⁻⁵, como uma queda de 15 °C, só nas peças de concreto e nas lajes.
  - Cada combinação última se repete duas vezes, sem mexer nas que já existiam: com o prédio encurtando
    (0,72 T− + 1,2 R) e alongando (0,72 T+). Entram também nas frequentes, para as fissuras, e nas raras.
  - Com as lajes travando os pisos, elas é que ficam tracionadas. Onde a tração passa de 5% do que o
    concreto da laje resiste, ela ganha barras corridas nessa direção, além das que já tem: em cima ou,
    se for muita, metade em cada face, com traspasse sobre as vigas. Entram na lista de aço e nas
    pranchas. Abaixo disso, só o aviso na laje. A fissura por essa tração não é verificada, e o
    estudo de custo não conta esse aço.
  - Com a rigidez cheia do concreto, os momentos saem maiores do que na obra, onde ele fissura e se
    acomoda. "Concreto fissurado (rigidez reduzida)" aproxima isso.
  Não faz: diferença de temperatura entre as faces, incêndio, retração de uma laje nova contra a de
  baixo, fases da obra, e a junta em si (abertura, pilar duplo ou consolo).

VENTO (Analisar > Vento, NBR 6123:2023)
  Informe a velocidade básica V0 (mapa da norma), o terreno, o uso e o relevo. A
  janela mostra S2, a pressão e a força em cada nível antes de aplicar.
  - Vk = V0·S1·S2·S3 e q = 0,613·Vk². S2 é o da cota de cada nível, e a força é
    q x coeficiente x fachada que descarrega no nível.
  - Coeficiente automático: soma dos coeficientes de forma das duas fachadas
    (barlavento e sotavento), da tabela da norma. Vale para planta retangular com
    altura até 6 vezes o menor lado e lados até 4 para 1. Se preferir o gráfico
    de Ca (Figura 4 da norma), digite o valor lido em "Coeficiente Ca".
  - A fachada de cada nível vai até a meia altura dos andares vizinhos, com a largura
    que o prédio tem em cada um. Viga de patamar e nó no meio de pilar não contam
    como nível.
  - Corrigido na 0.28.1: da 0.22.0 à 0.28.0, esses níveis intermediários recebiam uma
    faixa de fachada estreita e o vento total saía menor que o devido. Em arquivo com
    patamares ou nós no meio dos pilares, abra Analisar > Vento e aplique de novo.
  - A força se divide entre as filas de pilares pela fachada de cada uma e entra
    nos nós da frente (pressão) e de trás (sucção).
  - As dimensões do prédio são tiradas dos eixos da estrutura. No pórtico plano,
    informe a faixa de fachada que descarrega nele e a largura total.
  - As forças são cargas comuns: dá para ver, editar e apagar. Aplicar de novo
    troca só as criadas pelo programa. Se a estrutura mudar, aplique de novo.
  - Os sentidos − são o espelho dos +: só aparecem no desenho ao mostrar uma
    combinação deles.
  Não entram: excentricidade da força (torção do prédio), vizinhança, efeitos
  dinâmicos, platibanda e cobertura.

VENTO EM GALPÃO (mesma janela, Construção: "Galpão: pressão nas paredes e no telhado")
  Para planta retangular com telhado plano, de duas águas iguais ou de uma água só, sem lajes. A janela já abre nesse modo quando
  o desenho tem cara de galpão. O exemplo exemplos/galpao_de_aco.viga já vem com ele.
  - O desenho mostra os coeficientes de cada parede e de cada trecho do telhado: vermelho puxa para fora, azul
    empurra para dentro. Embaixo, a força total de cada caso. "Para cima" positivo quer dizer que o vento levanta.
  - Aberturas: definem a pressão dentro do galpão. Com portão grande, diga de que lado ele fica e quantas vezes ele
    é maior que as outras aberturas juntas; o caso com o portão fechado entra também. Na dúvida, digite os dois cpi.
  - Cada sentido vira dois casos quando há duas pressões internas. O segundo aparece com o número 2 pequeno (W+X₂).
    Dois ventos nunca entram juntos numa combinação.
  - No telhado, quem recebe a carga são as terças, se elas cobrem a água inteira; se não, as vigas dos pórticos. Nas
    laterais e nos oitões, as longarinas, se cobrirem a parede inteira; se não, os pilares. O triângulo do oitão vai para o
    topo dos pilares ou, com tesoura na ponta, para os montantes dela.
  - "Terças das bordas com a sucção de pico": perto dos oitões, dos beirais e da cumeeira a sucção é bem maior. A
    terça leva essa carga, e o pórtico não.
  - Pórtico plano: informe a faixa que descarrega nele e o comprimento do galpão, em "Largura total da fachada".
  - Mudou a geometria: aplique de novo. "O que falta" avisa quando o vento ficou velho, e também quando um galpão de
    aço está sem vento no telhado.
  - CONTRAVENTO DO TELHADO: o galpão precisa de X também na cobertura, de um beiral ao outro. Só com o das paredes, as vigas
    dos pórticos tombam juntas de lado, porque as terças apenas ligam uma na outra; o programa acusa carga crítica menor que 1.
  - Pilares fora do desenho: em "Parede abaixo do desenho", digite a altura do chão até o ponto mais baixo do modelo. Ela conta na
    pressão do vento; essa parte da parede não descarrega na estrutura.
  - Oitão com tesoura: cada montante leva a faixa ao lado dele, e a parede abaixo da tesoura vai para os pilares que chegam ao chão.
  - Terça de aço: flecha até vão/180 (NBR 8800), se o limite do projeto for o de fábrica (vão/250). Digitou outro
    limite, vale o seu.
  - BEIRAL: por baixo dele age o mesmo coeficiente da parede ao lado, somado ao de cima.
  - UMA ÁGUA: a tabela vai até 30° e até altura de 2 vezes o menor lado. No vento atravessado, o primeiro caso de cada sentido usa os
    coeficientes do vento a 45°, que sugam mais, com a maior pressão interna; o segundo, os do vento de frente, com a menor.
  - Projeto de versão anterior à 0.60.0 com beiral, ou com terças cortadas por mão-francesa ou contravento: as cargas gravadas ficam como
    estão, "O que falta" avisa que o cálculo de hoje dá outras, e aplicar o vento de novo atualiza.
  Não entram: águas desiguais, arco e shed, galpões geminados, lanternim, platibanda, marquise, atrito do vento ao longo do galpão, vizinhança, telhas e parafusos delas.

DIAFRAGMA RÍGIDO (Analisar > Lajes como diafragma rígido)
  Ligado, os nós de cada piso com lajes se movem juntos no plano horizontal, como
  um corpo rígido: a laje reparte o vento entre os pórticos conforme a rigidez, e o
  piso gira se a planta for assimétrica. Vale em toda análise 3D, na P-Delta, na
  flambagem e nas frequências. Projetos novos já vêm com ele; os antigos continuam
  como estavam, até você ligar.
  - Lajes vizinhas formam um só diafragma. Um nó preso por apoio fica de fora.
  - As vigas sob as lajes ficam sem força normal, que passa pela laje.
  - Desligado (ou sem lajes), as vigas repartem o vento sozinhas.
  - Não use em pisos com aberturas grandes ou muito alongados. A abertura de uma laje não
    muda o diafragma.

PAREDES (Analisar > Paredes sobre vigas, NBR 6120:2019)
  Selecione as vigas e escolha a alvenaria e o revestimento (tabela 2 da norma),
  ou digite o peso. Altura vazia: do topo da viga ao fundo da viga do nível de
  cima, com a altura da seção desta viga. Na cobertura, informe a altura.
  "Desconto" reduz a carga por portas e janelas. Aplicar de novo na mesma viga
  troca a parede anterior.

PESO PRÓPRIO
  Caixa "Peso próprio" na terceira barra, ao lado das vistas. Ligada, soma a cada barra o peso
  específico do material vezes a área da seção, como carga vertical.
  Projetos novos vêm com a caixa ligada; projetos antigos abrem com ela
  desligada, para não mudar resultados já conferidos.
  O peso específico fica em Propriedades > Materiais (kN/m³). Materiais de
  projetos antigos não têm o valor: preencha, senão a barra fica sem peso (o
  programa avisa).

DETALHAR TUDO DE UMA VEZ (F6)
  Depois do F5, aperte F6 (ou Analisar > Detalhar tudo): todas as vigas e todos os
  pilares de concreto ficam detalhados com os esforços atuais, na opção que o
  programa escolhe sozinho (a mesma que a janela de detalhamento já traz marcada).
  Sem resultados, o F6 calcula antes. Ctrl+Z desfaz tudo de uma vez.
  - Só é preciso apertar uma vez: daí em diante cada F5 já refaz a armadura de
    quem está detalhado. Aperte de novo quando desenhar vigas ou pilares novos.
  - Barra nova emendada numa viga ou num pilar já detalhado passa a fazer parte
    dele.
  - Bitola que você escolheu à mão é mantida. Só é trocada se reprovar e a
    automática passar; o resumo diz quantas.
  - Ficam de fora, com aviso: barra inclinada, sem seção, de material que não seja
    concreto C20 a C50, e a peça que o programa não consegue detalhar (por
    exemplo, pilar com λ acima de 90).
  - Lajes, escadas e fundações já são calculadas sozinhas. As medidas das
    fundações não mudam com o F6.

DETALHAMENTO DE VIGAS DE CONCRETO (tecla D)
  Selecione as barras de uma viga (horizontal, reta, contínua, mesma seção
  retangular, quadrada, T ou T invertido), no 2D ou no 3D, e tecle D, ou use o
  botão no painel da direita.
  Com uma barra só de uma viga já detalhada, abre a viga inteira.
  Na janela:
  - à esquerda, fck, fyk, cobrimento, γf, γc, γs e agregado, e as opções de
    bitola de baixo, de cima e dos estribos (clique numa linha para usar; a
    linha "Auto" devolve a escolha ao programa; "não" indica bitola que não
    serve, e o motivo aparece ao parar o mouse em cima);
  - também à esquerda, "Barras" (escalonadas ou corridas, de ponta a ponta) e
    "Estribos" (espaçamento por trecho ou um só na viga toda). O relatório
    mostra o peso das duas formas;
  - no meio, a viga em elevação, com as barras escalonadas por posição (N1,
    N2...), os trechos de estribos e o momento atuante e resistente;
  - à direita, a seção no ponto clicado na elevação: barras, área de aço,
    estribos e momento e cortante atuantes e permitidos. Barra vazada no
    desenho: ainda em ancoragem, não conta na resistência;
  - embaixo, a relação de aço, o peso e as observações.
  Como as barras são arrumadas:
  - Uma camada só, se couber com os espaçamentos da norma. Em cima sobra também um vão
    para a agulha do vibrador ("Vibrador (mm)", 35 de fábrica; 0 não verifica).
  - A 2ª camada começa pelas pernas do estribo, onde há em que amarrar: cinco barras saem
    3 + 2. Só saem 4 + 1 quando 3 + 2 não dá altura útil, e aí a barra solta vai numa perna.
  - Até duas bitolas por face, vizinhas na tabela e com as grossas nos cantos ("Duas
    bitolas"): só quando poupam 5% do aço longitudinal da viga ou uma camada. "Não misturar"
    desliga; escolhendo a bitola na tabela, "2ª bitola" põe a outra à mão.
  - Em cima, sobre os apoios, as barras da negativa ficam nos cantos do estribo; no resto do
    vão entram porta-estribos de 8 mm, emendados com elas (20 cm, ou o traspasse inteiro onde
    ainda há tração). Trechos sem negativa com menos de 1 m ficam com as mesmas barras.
  - Fora as que correm a viga toda, no máximo três comprimentos por face.
  Ancoragem nas pontas (NBR 6118, 18.3.2.4 e 9.4.2): quando a viga termina num pilar ou em
  outra viga, as barras vão até o cobrimento da face de fora do apoio e o programa confere, com
  a largura real:
  - embaixo, o gancho para a força al/d·Vd (ou 1/3 a 1/4 da armadura do vão). Com 7 cm ou mais
    de concreto ao lado do gancho, basta o mínimo (raio + 5,5φ, 6 cm). Se não couber, mais
    barras vão até ali; depois, até 3 grampos (barras em U deitadas);
  - em cima, o gancho para o momento da ponta; se não couber, dobra comprida de 35φ;
  - se nada resolve, a viga reprova e diz quanto falta.
  Em apoio sem peça (o símbolo do 2D, por exemplo) a largura não é conhecida: fica o aviso.
  Botão "Nós...": o desenho de cada apoio, em corte e em planta, com as barras da viga, os
  ganchos, as barras do pilar e as das vigas que chegam de lado. Na aba "Todas as barras em 3D", o
  nó inteiro: arraste para girar. As barras da viga que não passam entre as do pilar aparecem na aba
  "O que falta", como atenção.
  Barras de vigas que se cruzam: em cima, as da menos carregada passam por baixo. Embaixo, em vigas de
  mesma altura, a viga que se apoia na outra passa por cima dela; num pilar, passa por cima a de menor
  momento positivo. O cálculo usa a altura menor. Se a 2ª camada de uma não couber entre as camadas da
  outra, o programa refaz a viga; se não resolver, "O que falta" diz onde e quanto.
  Barras da laje: as de cima cruzam a viga na altura do estribo dela. Se a laje tem cobrimento maior ou
  barra grossa, as da viga descem o que faltar, na viga toda.
  "Laje trabalha como mesa (viga T)": em viga retangular com laje em cima. A laje ajuda na compressão e na
  flecha, na largura da NBR 6118, 14.6.2.2. Vem desligada. Ligada, o programa compara com a seção retangular
  e fica com a mais leve que atende, porque a armadura mínima da seção T é maior. Para todas as vigas de uma
  vez: Considerações do cálculo > "Laje como mesa das vigas (T)". Os esforços do prédio não mudam. A
  armadura da laje que cruza a viga é conferida em "O que falta".
  "Topo abaixo do piso": viga rebaixada (ou invertida, com número negativo). Entra na armadura
  de suspensão e nos desenhos; o cálculo dos esforços não muda. Na invertida, a laje chega embaixo, e os
  estribos também a penduram no topo, além do cortante.
  Largura dos pilares nas vigas (menu Analisar, desligada de fábrica): o encontro de viga e
  pilar vira trecho rígido (14.6.2.1) e a armadura de cima usa o momento na face do pilar, nunca
  menos que 0,65 do momento no eixo. Vale para o prédio todo e muda os esforços de todas as peças.
  Sem armadura que atenda, o trecho fica vermelho e o motivo aparece embaixo.
  Armadura dupla ("Se precisar" ou "Não usar"): onde o momento passa do que a
  armadura simples aguenta (x/d = 0,45), entra aço também no lado comprimido, com
  estribos a no máximo 12φ e de bitola φ/4 ou mais. Vale também com momento lateral
  ou força normal: as barras escolhidas passam pela verificação conjunta. Costuma
  sair mais cara que uma viga mais alta, e a flecha pode reprovar antes.
  Armadura de suspensão (NBR 6118, 18.3.6): onde outra viga se apoia nesta (nó sem
  pilar nem apoio), entram estribos a mais, em roxo na elevação: As = Rd·(h1/h2)/fywd,
  com h1 do topo desta viga ao fundo da apoiada e h2 a altura desta, em h/2 para cada lado.
  Os níveis vêm de "Topo abaixo do piso" de cada uma. Se o fundo da apoiada passa do fundo
  desta, o programa avisa. Só em estruturas 3D, onde ele vê o cruzamento.
  "Salvar detalhamento" grava no projeto (Ctrl+Z desfaz). Fechar sem salvar
  não muda nada. Se a viga mudar, o detalhamento é refeito no próximo cálculo.
  As cargas informadas são as características: o programa aplica os coeficientes
  das combinações (F7). Com as combinações desligadas, todas as cargas atuam
  juntas e são multiplicadas pelo γf do detalhamento.

  Detalhamento (8): mostra todas as vigas. Verde atende, vermelho não atende,
  amarelo ainda sem cálculo, cinza sem detalhamento. Cada viga mostra momento,
  cortante e flecha em porcentagem do permitido. Clicar em uma barra detalhada
  seleciona a viga inteira.

  Seções T e T invertido (em Propriedades > Seções: altura h, mesa bf, alma bw
  e altura da mesa hf). Na janela do detalhamento, duas opções a mais:
  - "Largura colaborante (NBR 6118)": limita a mesa que ajuda na compressão a
    10% da distância entre momentos nulos para cada lado da alma (ligada).
  - "Barras tracionadas também na mesa": onde a mesa está tracionada, parte das
    barras vai para fora da alma, com menos camadas (desligada).
  O programa calcula a ligação entre a mesa e a alma (barras retas transversais
  na mesa e uma barra em cada ponta dela). No T invertido, se houver laje ou
  peça apoiada na aba, a armadura de suspensão da aba NÃO é calculada.

  Torção (vigas no 3D): quando há torção, os estribos recebem o aço da torção
  no ramo externo, entram barras nas laterais (no máximo 35 cm entre elas) e
  uma parcela nas faces de cima e de baixo; a janela mostra T atuante e
  permitido, e a biela é verificada com o cortante (VSd/VRd2 + TSd/TRd2 ≤ 1).
  Nas seções T, toda a torção fica no retângulo da alma, a favor da segurança.
  Torção de compatibilidade é a que aparece só porque as vigas são ligadas: se a
  viga fissurar e girar, ela some e a carga vai por outro caminho. Quando uma viga não
  passa por torção, a janela mostra "Reduzir a torção..." (também em Analisar). O
  programa recalcula com a rigidez à torção quase nula, só com as cargas verticais:
  - se a torção some em todas as vigas, oferece dois caminhos, com um clique: usar 15%
    da rigidez (NBR 6118, 14.6.6.2: vigas fissuradas; ainda sobra alguma torção para
    dimensionar) ou desprezar a torção (17.5.1.2; o cálculo usa 1%). Para desprezar, a
    norma exige que a viga consiga se adaptar, e o programa não confere a condição dos
    trechos curtos (até 2h: VSd até 0,7 VRd2). Confira os dois itens na norma;
  - se alguma viga continua com mais da metade da torção, ela depende dela para o
    equilíbrio (sacada, marquise): o programa diz qual é e não muda nada.
  Analisar > Rigidez à torção continua lá, para digitar outro valor. A redução vale
  para o prédio todo e muda os momentos das vigas: refaça a conferência.

  Força normal e momento lateral: quando a força normal passa de 10% de Ac·fcd
  (ou há momento lateral relevante), a viga é verificada em flexão composta, com
  as barras reais da seção, e a armadura cresce o necessário; comprimida, leva
  momento mínimo e 2ª ordem. Viga comprimida com λ > 90 não é aprovada.

  DEC e DMF de vigas detalhadas: a área é colorida pelo aproveitamento (verde
  até 60%, verde-amarelado de 60 a 80%, amarelo de 80 a 100%, vermelho acima
  de 100%), a linha tracejada é o permitido, na escala do diagrama
  mostrado (de cálculo na envoltória e nas ELU; dividido por γ nos demais), e as
  caixas mostram "atuante / permitido" sempre de cálculo, da pior combinação.

DETALHAMENTO DE PILARES DE CONCRETO (tecla D)
  Selecione um pilar (uma barra basta: vem inteiro, da base ao topo) com seção
  retangular, quadrada, circular ou em L, 14 cm ou mais, e tecle D. Há seções prontas de
  cada tipo em Propriedades > Seções. O giro da seção fica no painel da direita.
  - O pilar é dividido em lances entre os pavimentos; cada lance tem a sua
    armadura, estribos, ganchos suplementares e traspasse.
  - Esforços: flexo-compressão reta e oblíqua com momento mínimo e 2ª ordem
    local (pilar-padrão com curvatura aproximada, NBR 6118, 15.8.3.3.2).
    Comprimento de flambagem: a distância entre pavimentos (em balanço, o
    dobro). Só viga ou apoio trava o pilar: se a seção muda no meio do andar, vale o
    andar inteiro nos dois trechos; topo solto deixa o último andar em balanço. Vale até
    λ = 90.
  - Seção que muda: em "Mudança de b" e "Mudança de h", escolha centralizada (de fábrica) ou
    com uma face no mesmo prumo. Com a face alinhada, os eixos se afastam e o cálculo do
    prédio passa a ter o momento desse desvio; ao salvar, tudo é recalculado.
  - Topo do último lance: a ancoragem é conferida com a altura da viga ou da laje de cima. Se o gancho de 12φ
    não basta, as barras terminam com dobra de 35φ, deitada na peça de cima; se nem ela cabe, o pilar reprova.
  - Passagem de um lance ao de cima (botão "Passagens..."): cada barra de baixo segue reta, se
    cabe na seção de cima; desvia, inclinada no máximo 1:6 e até 7,5 cm; ou para no piso, com
    gancho. As que faltam em cima entram como arranques. O pé do lance de cima sempre recebe
    pelo menos a armadura dele. Onde a seção muda, os estribos ficam a 0,6 do espaçamento.
  - Casos verificados: nas pontas, o momento de lá, nunca abaixo do mínimo numa direção;
    no meio, αb vezes o maior momento das pontas, também nunca abaixo do mínimo, mais a 2ª
    ordem; e a envoltória mínima fora dos eixos ("mínimo", 11.3.3.4.3). Até a 0.32.0 o meio
    levava o momento inteiro da ponta e a envoltória só era vista nos eixos: pilares com
    momentos de sinais trocados ficaram mais leves, e os quadrados com carga centrada, um
    pouco mais armados. Refaça a conferência dos projetos antigos.
  - Circular: vale o momento resultante; no mínimo 6 barras em anel e estribo circular.
  - Em L (medidas: aba vertical, aba horizontal, espessura): o sentido dos momentos conta,
    porque a seção não é simétrica; a esbeltez usa a menor inércia. Um estribo por aba. O nó
    fica no centro de gravidade do L, e não no eixo das abas: a viga que chega pela aba
    entra descentrada no desenho.
  - Pilar-parede (um lado maior que 5 vezes o outro): além do pilar inteiro, faixas verticais
    de até 3 vezes a espessura (e 1 m) são verificadas como pilares isolados, com a maior
    tensão de cada trecho, quando λi ≥ 35 (15.9.3). Aço transversal de pelo menos 25% do
    longitudinal por metro de face. Supõe a parede presa nas lajes em cima e embaixo.
  - As opções de bitola e de barras por face ficam à esquerda; a automática
    escolhe a mais leve que passa em cada lance.
  - A tabela mostra cada lance; embaixo, a seção, o diagrama de interação
    N × M e os casos verificados.
  Não faz: L com aba maior que 5 vezes a espessura (parede composta, como poço de elevador),
  barras concentradas nas pontas da parede, arranques, fogo, fck acima de
  50 MPa. Os efeitos globais de 2ª ordem vêm do cálculo da estrutura: com
  γz > 1,1, use a análise P-Delta.

LAJES TRELIÇADAS E NERVURADAS (tecla L, campo "Tipo")
  Treliçada: vigotas com treliça, enchimento e capa, numa direção. Nervurada: moldada no
  local, em uma ou duas direções. Trocar o tipo preenche as medidas usuais; "Medidas
  prontas" traz as comuns (H12, H16, H20...). Tudo pode ser mudado.
  - Altura total, capa, largura da nervura e distância entre eixos, em cm.
  - Direção: no menor vão, paralela a X ou a Y, ou nas duas (só moldada).
  - Enchimento: EPS (0,15 kN/m³), lajota (5 kN/m³) ou nenhum. Entra no peso próprio.
  - Treliça: automática pela altura ou escolhida (TR 8644 a TR 30858, pesos e fios do
    catálogo da ArcelorMittal). Os dois fios de baixo contam na armadura.
  - Contar com a continuidade: ligada, há momento negativo sobre as vigas entre lajes e menos
    aço embaixo. Desligada (usual nas treliçadas), cada vão se resolve sozinho e em cima vai
    só uma armadura contra fissuras, para 15% do momento biapoiado (EN 15037-1).
  - Faixa maciça: trecho sem enchimento junto das vigas. Se o cortante ou o momento negativo
    não couberem na nervura, a mensagem diz de quantos centímetros ela precisa.
  - Contraflecha: conta até l/350.
  Cálculo: cada nervura é uma seção T com a capa. Numa direção, a carga vai só às vigas que
  as nervuras cruzam; nas duas, a laje é uma grelha, sem a rigidez à torção das nervuras.
  Funciona nos dois métodos (charneiras e malha), e a Laje livre (C) também desenha lajes
  destes tipos: em L, com abertura ou em balanço (o balanço precisa da continuidade).
  - Confere: capa de 4 cm e 1/15 do vão livre, nervura de 5 cm, distância entre eixos,
    cortante sem estribos na nervura e flecha com fissuração da seção T e fluência.
  - Põe a tela da capa (0,6 cm²/m e 3 barras por metro, pelo menos) e, a partir de 4 m de vão,
    nervuras de travamento de 10 cm com 2 φ 8, no máximo a cada 2 m.
  - O quantitativo lista a treliça em metros e o enchimento em m³, com preço próprio.
  - Vista 3D com seção real (W): as nervuras aparecem por baixo.
  Não faz: escoramento e fase de montagem, estribos na nervura, vigota protendida, furos na
  capa e apoio direto no pilar. As diagonais da treliça não contam no cortante. Confira os itens 13.2.4.2 e
  14.7.7 da NBR 6118 e a NBR 14859 na norma.

LAJES MACIÇAS (tecla L)
  Aqui se criam as lajes que são um retângulo nivelado com vigas nos quatro lados. As
  outras estão em LAJES DE CONTORNO LIVRE, logo abaixo.
  - "Criar em todos os vãos livres": uma laje em cada vão sem laje. Com barras ou
    nós selecionados antes de abrir, cria só nos vãos deles.
  - Dados: material (fck), espessura, revestimento, sobrecarga, ψ2, cobrimento e
    bitola (automática ou fixa). "Aplicar às marcadas" altera as lajes
    selecionadas na tabela; "Excluir marcadas" apaga. Ctrl+Z desfaz.
  - Editar a carga de uma laje: clique nela no desenho 3D (Shift junta outras) e
    mude Sobrecarga, Revestimento, Espessura ou Concreto no painel da direita.
    Depois, calcule de novo (F5). Também dá para fazer na janela (L).
  - Cargas: o peso próprio (se a caixa "Peso próprio" estiver ligada), o
    revestimento e a sobrecarga vão para as vigas pelas charneiras plásticas
    (NBR 6118, 14.7.6.1) quando a estrutura é calculada (F5). Não lance essas
    cargas de novo nas vigas.
  - Momentos: cálculo de placa por elementos finitos sobre apoios rígidos; vãos
    vizinhos são contínuos (apoio comum com momento negativo).
  - Armaduras: momentos de Wood-Armer, mínimos da norma, barras de cima sobre os
    apoios contínuos com distribuição, malha nos cantos; cortante sem estribos e
    flecha com fissuração (Branson) e fluência, limite l/250.
  - Na janela: tabela, planta colorida (situação, flecha, Mx, My, Mxy) e o
    cálculo completo da laje escolhida.
  - Copiar um pavimento (Ctrl+C) leva as lajes junto.
  - Setas: uma para cada lado em que a laje se apoia, no desenho 3D e na planta da janela.
  - "Apoio": "Em todas as vigas" é o normal. "Biapoiada" vence um vão só (o menor, o em X ou o em Y) e
    entrega metade da carga a cada uma das duas vigas que as setas indicam, sem contar com as lajes
    vizinhas. Só muda a laje em que você escolher, na janela (L) ou no painel da direita. Leva ρmin no vão
    e, na outra direção, 20% da principal, no mínimo 0,9 cm²/m; em cima dos apoios, um quarto do momento
    do vão entre lajes. Se os lados forem parecidos, a laje real também leva carga às outras duas vigas,
    e o programa lembra disso.
  - Onde outra viga termina no meio do apoio, o momento calculado crescia sem limite num ponto só. Desde a
    0.40.0 vale a média numa faixa, de 1/4 do vão nas seções folgadas até 3h ou 1/10 do vão nas muito
    carregadas, e nunca menos de 60% da média em 2h. Nos outros apoios nada mudou.
  Limites deste método: as vigas são consideradas indeformáveis, e a flecha delas se soma
  à da laje; a carga é aplicada em todos os vãos ao mesmo tempo; sem paredes sobre a laje.
  - "Armadura em cima nas bordas": o mínimo da norma onde a laje se liga à viga e não há outra
    do outro lado (0,15 do menor vão). Projetos novos já vêm com ela; os antigos continuam
    como estavam, até você marcar. Na malha ela sempre vai.

LAJES DE CONTORNO LIVRE E CÁLCULO POR MALHA
  Desenhar (tecla C, botão "Laje livre"; abre a vista 3D):
  - Dois cliques em cantos opostos fazem um retângulo. Para um L, T ou U, clique canto a
    canto e feche no primeiro, ou com Enter. Esc volta um canto. Também dá para digitar X
    e Y. Os lados seguem X ou Y, e todos os cantos ficam na mesma cota.
  - Lado sem viga é borda livre. Laje que passa da viga é balanço.
  - Contorno desenhado dentro de uma laje que já existe abre um vão nela. "Fechar as
    aberturas", no painel da direita, desfaz.
  - A laje nasce com os dados da última. Mude no painel: sobrecarga, revestimento,
    espessura e "Carga na borda livre" (guarda-corpo ou mureta, em kN/m).
  - Vãos em L, T ou U fechados por vigas: na janela das lajes (L), marque "Também nos vãos
    em L, T ou U" e crie todos de uma vez.
  Cálculo: o piso que tem uma laje dessas passa a ser calculado por malha, inteiro. Os
  outros continuam nas charneiras. "Todas as lajes por malha" (menu Analisar, ou na janela
  das lajes) usa a malha em todos os pisos.
  - A malha é uma placa contínua, com elementos de até 50 cm, ligada às vigas e aos pilares.
    As vigas cedem e giram com a rigidez delas: viga flexível recebe menos carga, e a
    laje e as vigas rígidas recebem mais. Nas charneiras, cada viga recebe a área dela,
    ceda ou não.
  - As vigas recebem carga distribuída e torção; os pilares, a parte que vai direto a eles.
  - Armaduras: embaixo em faixas que seguem o contorno; em cima sobre cada viga, inclusive
    nas bordas; malha nos cantos; reforço em volta das aberturas (repõe as barras cortadas).
  - Junto de pilares e encontros de vigas a placa tem picos. O momento vale pela média em
    meio vão da viga, e o cortante, no contorno a 2d do pilar.
  - Balanço com menos de 19 cm: momentos e cortante multiplicados por γn = 1,95 − 0,05h
    (NBR 6118, 13.2.4.1), com 10 cm no mínimo. Confira o item na norma.
  - Flecha: a da laje, com as vigas sem descer; limite l/250, com l igual ao dobro da maior
    distância até um apoio (num balanço, o dobro dele).
  Não faz: lados inclinados ou curvos, carga concentrada ou parede sobre a laje.

LAJE LISA: APOIADA DIRETO NO PILAR
  Uma laje maciça que toca o topo de um pilar sem viga se apoia nele. Vale para o piso inteiro sem
  vigas ou só para alguns pilares.
  - Na janela das lajes (L), "Criar laje lisa sobre os pilares" faz uma laje por piso, da borda de
    um lado à do outro. "Borda além do eixo" diz quanto ela passa dos pilares de fora; vazio, vai
    até a face deles. Mínimo de 16 cm (NBR 6118, 13.2.4.1).
  - Momentos: malha, com as barras de cima em três faixas por direção (pilar mais 3d de cada lado, resto da faixa
    do pilar e faixa do meio). Se a faixa do pilar passa de x/d = 0,45, o que sobra vai para a
    vizinha.
  - Punção (NBR 6118, 19.5): tensões no contorno do pilar e a 2d dele, com o momento que o pilar
    passa. Pilares de borda e de canto têm o contorno reduzido; aberturas a menos de 8d descontam
    o trecho delas. Com laje além do pilar de borda (d/2 ou mais), também vale o contorno que vai reto até
    ela, como no Eurocode 2.
  - Onde o concreto não basta, entram conectores tipo pino em linhas em volta do pilar, até o
    contorno dispensá-los. Eles saem no quantitativo por unidade, fora da lista de corte.
  - Barras de baixo atravessam cada pilar, para a laje não cair se a punção falhar (colapso
    progressivo): fyd·As ≥ 1,5·FSd.
  - Pranchas: barras de cima separadas por direção e um detalhe de punção para cada tipo de pilar.
  A laje passa a prender o pilar no piso, no cálculo da flambagem dele.
  - Contra o vento: de fábrica, a laje não ajuda, e contam só as vigas e os pilares. Ligue "Laje lisa
    ajuda contra o vento" nas Considerações do cálculo para ela trabalhar como a viga de um pórtico
    (NBR 6118, 14.7.8). Vale para os pilares sem viga, dois ou mais por piso.
  - A rigidez sai da placa inteira, com cada pilar como um bloco rígido do tamanho dele, e entra com
    0,3 EI (15.7.3), já fissurada.
  - Ela só age contra o que não é carga vertical: sem vento, nada muda. Com vento, os pilares levam
    menos momento, o prédio anda menos, e a LAJE recebe esses momentos: o aço sobre os pilares, o de
    baixo e a punção passam a somá-los, com a carga vertical inteira ao mesmo tempo, a favor da segurança.
  - O aço depende do vento: calcule (F5) antes de olhar a laje.
  Não faz: capitel, laje treliçada ou nervurada direto no pilar, pilar que nasce na laje.

BARRAS DE AÇO (Ctrl+B, ou D numa barra de aço)
  Vale para toda barra com material de aço (A36, A572 grau 50 ou outro com fy de 200 a 700 MPa) e seção de
  perfil: I, H, U, W, tubo ou cantoneira. É verificada pela NBR 8800:2024 a cada cálculo (F5), com todas as
  combinações últimas. Exemplo pronto: exemplos/galpao_de_aco.viga.
  - Perfis prontos no fim da lista de Seção: 85 W e HP laminados e 26 cantoneiras de abas iguais. Os W e HP levam o raio
    entre a alma e as mesas; as cantoneiras são de cantos vivos. U e tubo: digite as medidas em Seções.
  - A lista mostra o uso de cada barra: o esforço dividido pela resistência, na verificação mais apertada. Até
    100% atende. Embaixo, o cálculo da barra marcada, passo a passo.
  - Trechos em linha, com o mesmo perfil e sem rótula entre eles, são uma barra só.
  O QUE É VERIFICADO: tração (seção bruta e líquida), compressão (flambagem por flexão, torção e flexo-torção, e
  local da alma e das mesas), flexão nos dois eixos (tombamento lateral, mesa e alma), cortante, torção em
  tubos, normal com flexão, esbeltez (200 na compressão) e a flecha, com o limite do projeto.
  TRAVAMENTO. O programa mede no desenho a distância entre os nós que seguram a barra em cada direção: apoio,
  outra barra que chega nessa direção, ou piso de laje. Ponta solta conta em dobro. Laje em cima de toda a viga
  prende a mesa de cima; onde o momento comprime a de baixo, vale a distância entre nós. Dá para digitar outros
  valores (Lx, Ly, Lb) ou marcar a mesa como presa em toda a extensão.
  - Modelo plano: fora do plano, a barra é considerada presa só nas pontas e nos apoios. Digite a distância das
    terças ou das vigas transversais, se houver.
  - A flambagem entre os nós usa K = 1. Isso vale com γz até 1,1 ou com a análise P-Delta.
  CONTRAVENTO EM X: marque "só tração" nas duas diagonais. A força passa a ser o dobro da calculada, porque a
  diagonal comprimida não conta, e o limite de esbeltez é 300. As peças do quadro em volta dele (pilares, terças e banzos) levam a
  compressão que a diagonal frouxa deixa de levar, e a base e a sapata recebem a horizontal inteira da esticada.
  CANTONEIRA comprimida: por padrão, presa por uma aba só, com o comprimento equivalente da norma.
  TRAÇÃO: 75% da seção conta como área líquida efetiva. Mude se souber; na ligação com gusset, a janela das
  ligações confere a seção com os furos de verdade.
  SUGERIR: o perfil mais leve do catálogo que atende, mantendo iguais as barras que hoje são iguais, um para
  cada barra ou um só para todas as marcadas. A estrutura é recalculada a cada volta, e nada muda até aplicar.
  U laminado e tubo: escolhe entre os que já estão no projeto. Chapa dobrada: entre os do catálogo, sem trocar de forma.
  FATORES: a NBR 8800 usa 1,5 nas cargas acidentais; as Combinações (F7) vêm com 1,4, do concreto. Se houver
  barra de aço, "O que falta" lembra. Sem combinações, todas as cargas são multiplicadas por 1,5.
  Na vista 3D, as barras de aço levam a cor do uso, como as de concreto detalhadas.
  FLAMBAGEM DO CONJUNTO: a conta de cada barra supõe os nós travados. Com as combinações ligadas, o programa também procura a carga
  em que a estrutura inteira flamba, em cada combinação última. Se ela está a menos de 3 vezes a carga de cálculo, as barras que
  mandam são verificadas de novo com essa carga, e o resultado diz a quanto equivale o comprimento solto. Contravento que só trabalha à
  tração não conta quando comprimido. Só em 3D.
  NÃO ENTRAM: vigas de alma esbelta, empenamento na
  torção de perfis abertos, fogo e fadiga.

MONTAR COBERTURA COM TESOURAS (Analisar, ou o botão Cobertura em Modelar)
  Você dá as medidas gerais e o programa entrega a cobertura calculada: tesouras de chapa dobrada, terças, mãos-francesas,
  contraventos, cargas, vento, perfis e ligações. Tudo fica editável depois, e um Ctrl+Z desfaz a montagem inteira.
  - FORMA: duas águas com o banzo de baixo reto, duas águas com os banzos paralelos, plana, ou uma água com o banzo de baixo reto.
    Na uma água, o lado baixo fica em −X (para o outro lado, espelhe, apague a original e refaça o vento). O montante do lado alto leva sozinho o vento da parede na
    altura da tesoura, se a parede não tiver longarinas: aí, com 10% de inclinação, ela serve até uns 14 m de vão. Com o fechamento em
    longarinas ele fica livre desse vento.
  - BEIRAL ALÉM DOS PILARES: o banzo de cima segue até a ponta, com uma escora que desce ao pé da tesoura, e uma terça na ponta.
    Com pilares de aço, o beiral é uma peça à parte, parafusada na mesa de fora do pilar: cada lado do pilar tem a sua chapa de topo.
  - BEIRAL ALÉM DOS OITÕES: as terças seguem em balanço além da última tesoura, até 1,5 m e até 30% da distância entre tesouras.
  - PILARES DE OITÃO: com pilares de concreto, quantos ficam sob a tesoura de cada ponta. Usam a mesma seção, girada para o vento do
    oitão, e cada um leva a faixa de parede ao lado dele. A última tesoura apoia neles, e a conta inclui isso. O programa sugere o
    número para faixas de até 6 m.
  - PORTÃO NO OITÃO: numa ponta ou nas duas, no meio da parede. Os pilares dos dois lados vão para os nós da tesoura mais próximos que
    deixam a largura pedida, e uma longarina serve de verga. Com ele fechado, o vento no portão vai meio a meio para esses pilares. Se
    ele puder ficar aberto num vendaval, escolha também "Portão grande" em Aberturas: a pressão por dentro sobe muito.
  - FECHAMENTO: longarinas nas quatro paredes, por fora dos pilares de concreto, com a altura do perfil contra o vento. A distância
    entre elas é o vão da telha da parede (veja o catálogo dela); embaixo, a telha se prende ao piso ou a uma mureta. Longarina com mais
    de 4 m leva uma corrente no meio, que a pendura na de cima, até a terça da linha dos pilares ou a tesoura. Essa terça também leva o
    vento do alto da parede, e por isso pode sair com perfil diferente das outras.
  - A longarina não trava o pilar, de concreto ou de aço: ele é calculado com a altura toda. No de aço, se você ligar as longarinas a um
    contravento e puser mão-francesa na mesa de dentro, digite o comprimento sem travamento da barra.
  - PILARES DE AÇO: o galpão sai todo em aço. Os dois banzos da tesoura chegam à mesa do pilar com chapa de topo aparafusada, e o
    conjunto faz pórtico no vão. Ao longo do galpão, quem segura são contraventos em X nas paredes, do pé ao topo, nos mesmos vãos do X
    do telhado. Cada pilar nasce num pedestal de concreto, 20 cm acima do chão, com placa de base e chumbadores; o pedestal cresce se os
    chumbadores não couberem. Os de oitão têm perfil próprio, giram para o vento e recebem a tesoura por cima.
  - PÉ DOS PILARES DE AÇO: rotulado dá sapatas menores e pilares mais pesados, porque o vento desloca mais o topo; engastado, o
    contrário. O programa engrossa o pilar até o topo andar no máximo a altura dividida por 300 e a chapa da tesoura caber nele, e aumenta a sapata que escorregaria.
    Vigas baldrame só para isso não compensam: nos galpões medidos, de 10 e 12 m de vão, elas gastam mais concreto do que poupam nas
    sapatas, ou empatam. Use-as (Analisar > Vigas baldrame) quando houver parede para apoiar.
  - ESCORA NO MEIO DOS PILARES DE AÇO (desligada): um perfil deitado de pilar a pilar, a meia altura, nas paredes dos lados, preso na alma
    dos pilares e no cruzamento dos contraventos. Corta pela metade o comprimento em que o pilar flamba para o lado fraco. Não segura o
    tombamento, que continua com a altura toda, nem diminui o que o topo anda com o vento. Nos galpões medidos, de 4 a 9 m de altura, o
    peso total subiu de 2% a 10% com ela: quem manda no pilar ali é o vento e a chapa da tesoura. Use quando o pilar flambar para o lado
    fraco, e compare o peso com e sem. A escora leva também 1% da compressão de cada pilar que ela segura.
    Um parafuso por cantoneira prende os contraventos nela, perto do cruzamento, igual aos da ponta da escora: a verificação dele está
    na ligação da escora com o pilar.
  - DIVISÕES: uma terça em cada nó de cima. O programa sugere pelo vão, até você mudar.
  - APOIO: só os apoios, se os pilares são de outro projeto (a altura do chão conta no vento mesmo assim), pilares de concreto
    engastados embaixo, que já saem armados se o projeto estava vazio, ou pilares de aço.
  - SAPATAS: com pilares, o programa cria e dimensiona uma sapata isolada em cada um, para a tensão admissível do
    solo e a profundidade que você digitar. O apoio fica no topo da sapata: o trecho enterrado do pilar, ou do pedestal, entra no
    cálculo e leva à sapata o momento da força do vento. A base fica na profundidade pedida ou um pouco abaixo. O valor do solo vem da sondagem: 200 kPa é só o preenchimento inicial. Se alguma não
    couber, ele diz quantas faltaram. Desmarque a caixa para tratar as fundações à parte.
  - VENTO: V0, terreno e aberturas. Para os outros dados, ajuste em Analisar > Vento e aplique de novo.
  - PERFIS: o programa tenta alturas de banzo da usual para o vão em diante e fica com a mais leve que passa. Em geral leva de
    segundos a um minuto; num galpão grande e fechado pode passar disso. Ele usa todos os núcleos do processador, e por isso o
    computador pode ficar mais lento enquanto monta; "Parar" não muda nada no projeto.
  - Num projeto que já tem peças, a cobertura entra ao lado delas, no canto que você digitar. O vento de galpão só reconhece o
    prédio se a planta for um galpão: se ele recusar, desligue o vento e trate-o à parte.
  - O exemplo exemplos/galpao_fechado_com_portao.viga saiu dali: 12 × 15 m, com longarinas, portão de 4 m e sapatas.
  - O exemplo exemplos/galpao_todo_em_aco.viga também: 10 × 15 m, com pilares de aço de pé rotulado. O exemplos/galpao_escoras_e_beiral.viga
    tem as escoras e o beiral.
  - Não entram: lanternim, arco, platibanda e tesoura que acaba em ponta no apoio. As telhas, os
    parafusos delas e a folha do portão são do fabricante.

FABRICAÇÃO DAS TESOURAS E LISTA DE CORTES (nas Pranchas, na aba Corte do aço e na planilha de materiais)
  Depois de calcular, as barras de aço que passam vão para a serralheria. Vale para as tesouras do montador e para as que você
  desenhar do mesmo jeito (banzos em U com as diagonais soldadas dentro).
  - PRANCHA: a elevação de cada tesoura em 1:25 (1:50 acima de 16 m), com o número de cada peça, as cotas, as emendas e o nome
    das ligações dos nós, e a tabela com perfil, comprimento, quantidade e massa. Tesouras iguais, até nas soldas, saem uma vez
    só ("TS1 (4×)"). Uma solda diferente já dá outra marca.
  - COMPRIMENTOS: os das tesouras são os de corte. As diagonais são cortadas no esquadro, já com o recuo dentro do banzo; o banzo
    passa do último nó o suficiente para receber a barra; na cumeeira, o corte é na bissetriz, com o ângulo na tabela. No pilar de
    aço, a ponta é cortada rente à chapa de topo. As terças
    e as longarinas descontam os 10 mm entre as pontas. Mãos-francesas, contraventos, correntes e barras comuns vão de nó a nó: desconte a ligação. O pilar
    de aço sai inteiro, mesmo com longarinas presas nele.
  - AFASTAMENTO: no nó, as barras se afastam para caber a solda. O desenho da ligação traz a cota do nó ao meio de cada filete.
  - EMENDAS: o banzo maior que a barra comercial sai em pedaços, com a emenda fora dos nós e em divisões diferentes nos dois
    banzos. É solda de topo com penetração total em toda a seção; o programa não a calcula.
  - PLANO DE CORTE: quantas barras comprar de cada perfil e como cortar cada uma, com 3 mm por corte. A barra é de 6 m (chapa
    dobrada, tubos e cantoneiras) ou 12 m (laminados e o que não cabe em 6 m). Mude em Analisar > Preços e barra comercial.
  - O custo dos perfis continua pela massa da estrutura, sem a sobra.

CHAPA DOBRADA (U enrijecido "Ue", Z enrijecido "Ze", U simples, cartola "Cr" e tubo, NBR 14762)
  O perfil usual das terças e das tesouras leves. Estão no fim da lista de seções ("Ue 200 x 75 x 20 x 2,65", "Ze 200 x 75 x 20 x
  2,00", "U dobrado 100 x 50 x 3,00", "Cr 100 x 50 x 20 x 2,00", "Tubo dobrado 100 x 50 x 3,00"); para outra medida, Seções e a forma
  de chapa dobrada. Exemplos prontos: exemplos/galpao_tercas_dobradas.viga e exemplos/cobertura_com_tesouras.viga.
  - Os cantos entram arredondados, com raio interno igual à espessura.
  - O QUE É VERIFICADO, pelo método da resistência direta: tração, compressão, flexão nos dois eixos, cortante, momento
    com cortante, normal com flexão, esbeltez e flecha. A chapa fina falha de três jeitos: a barra inteira tomba, a chapa
    ondula (flambagem local) ou a mesa gira com o enrijecedor (distorção). O programa calcula os três para cada seção, sem tabela.
  - Flecha: se a chapa ondula em serviço, a inércia é reduzida, e o cálculo diz quanto.
  - TERÇA COM TELHA. Em Barras de aço, marque "Terça com telha de aço aparafusada em cima". Com a carga para baixo, a telha
    prende a mesa comprimida. Com o vento para cima, a mesa de baixo fica comprimida e solta: vale o melhor entre o tombamento
    e 0,40 do momento da seção no Ue, 0,50 no Ze (0,60 e 0,70 em terça contínua). Essa ajuda só vale até 255 mm de altura, nas proporções ensaiadas;
    fora delas, o cálculo diz por quê.
  - Linha de corrente (tirante entre as terças): desenhe-a chegando num nó no meio da terça. Ela corta o comprimento livre, e
    costuma ser o que mais alivia a terça.
  - PERFIL Z. Os eixos dele são inclinados: solto, ele anda de lado ao fletir e resiste cerca de metade. Com a telha
    aparafusada (marque a caixa) ou com laje em cima, vale a seção cheia; sem isso, o programa usa o módulo menor e avisa.
  - Limites: alma com h/t até 200 e mesa com b/t até 60.
  - A ligação é o "Suporte de terça", em Ligações metálicas. "O que falta" lembra se ele não foi feito.
  - CARTOLA: a mesa em cima e as abas embaixo. A altura, a mesa e a aba são por fora. TUBO: fechado, sem distorção nem tombamento.
  - TESOURA OU TRELIÇA. Desenhe os banzos em U com a abertura virada para as diagonais (giro 90° no de cima, −90° no de baixo) e as
    diagonais e montantes em U com rótula nas pontas, giro 90° ou −90°. As diagonais entram no banzo: a altura delas é a de dentro
    dele, com até 7 mm de folga (U de 100 x 3,75: diagonais de 86 a 92). "Sugerir" só oferece o que entra.
    O banzo de baixo fica comprimido com o vento para cima: trave-o de lado, por exemplo com mãos-francesas até as terças.
    "Montar cobertura com tesouras" faz tudo isso sozinho. O exemplo cobertura_com_tesouras.viga saiu dali: 4 tesouras de 12 m.
  - NÃO ENTRAM: furos na alma fora do suporte, o trespasse das terças (uma encaixada na outra no apoio), a torção da carga fora do
    centro de cisalhamento, a base de pilar em chapa dobrada, e ligação soldada em tubo ou em cartola.

VIGA MISTA (Ctrl+B, quadro "Viga mista: a laje ajuda o aço")
  A laje de concreto, presa ao aço por conectores, trabalha junto com a viga. Vale para perfil I ou W na horizontal, com
  laje maciça em cima dela toda. Exemplo pronto: exemplos/piso_misto.viga.
  - Marque as vigas na lista, ligue "Ligar à laje de cima com conectores" e "Aplicar". Nada é ligado sozinho.
  - Fôrma de aço (steel deck): digite a altura da nervura (até 75 mm) e a distância entre elas. Só o concreto acima da
    nervura trabalha. O peso e o volume continuam os da laje cheia, um pouco a mais que o real. A fôrma em si não é
    calculada: use a tabela do fabricante.
  - Conectores: vazio, o programa acha o menor número que atende. Com nervuras, um a cada tantas nervuras.
  - Contraflecha: a viga sai da fábrica curvada para cima, e a flecha do concreto fresco some.
  - Escorada até o concreto curar: o aço não carrega nada sozinho.
  O QUE É VERIFICADO: a obra, com o aço sozinho levando 1,3 vez o concreto fresco e 1 kN/m² de gente e
  equipamento; o momento com a laje, no estado-limite último; o número mínimo de conectores; a flecha somada (concreto fresco no aço,
  o resto na viga mista, com a fluência), até vão/350; a tensão do aço em serviço; e o corte da laje ao longo da viga.
  ARMADURA DE COSTURA: barras na laje, atravessadas à viga, que levam a força dos conectores para o concreto. Saem na
  prancha VIGAS MISTAS, em corte e em planta, e na lista de aço. Na viga de borda, sem espaço para ancorar, viram grampos em volta dos
  conectores. A ajuda da armadura da própria laje não é descontada.
  - "Sugerir" já conta com a laje, e em geral dá um perfil mais leve.
  - Se reprovar na "Fase de obra", o problema é antes de o concreto endurecer: trave a mesa de cima, escore ou use fôrma
    de aço, que já prende a mesa quando as nervuras cruzam a viga.
  - Momento negativo: conta só com o aço. Viga contínua sobre pilares não ganha armadura negativa na laje.
  - A frequência do piso é uma estimativa pela flecha, para lembrar do conforto. Abaixo de 4 Hz, aparece o aviso.
  - No quantitativo, os conectores saem por unidade. Não há preço de referência para eles: digite o seu.
  NÃO ENTRAM: laje treliçada ou nervurada, pilar misto, perfil com alma esbelta, fogo e fadiga.

LIGAÇÕES METÁLICAS (Ctrl+L)
  Parafusos, soldas, chapas e chumbadores nas pontas das barras de aço, pela NBR 8800:2024, com os esforços de
  todas as combinações últimas. O exemplo exemplos/galpao_de_aco.viga já vem com as 86 ligações dele, e o
  exemplos/galpao_tercas_dobradas.viga, com os suportes das terças. O exemplos/cobertura_com_tesouras.viga tem 140.
  - "Criar as que faltam" põe uma ligação em cada ponta de barra de aço que ainda não tem, escolhe o tipo pelo
    modelo e procura as medidas mais leves que atendem. Pontas iguais recebem a mesma ligação. Ctrl+Z desfaz.
  - Uma de cada vez: escolha o tipo, o nó e a barra, "Sugerir medidas" e "Criar nova". O que você digita aparece
    na hora como prévia, com o desenho e o cálculo; só entra no projeto em "Criar nova" ou "Aplicar".
  - "Aplicar" muda todas as marcadas na lista. As medidas valem para todas; o nó e a barra são os de cada uma.
  - Se nenhuma medida usual atende, a prévia mostra a que chega mais perto e o cálculo diz qual peça não aguenta.
    Mesa ou alma do pilar que falha costuma pedir pilar mais pesado, enrijecedor ou chapa de reforço.
  OS TIPOS:
  - Viga pela alma, com duas cantoneiras parafusadas ou com uma chapa soldada no apoio. É rótula: a ponta da barra
    precisa estar com o momento liberado. Viga apoiada em viga recebe o recorte da mesa.
  - Chapa de topo, com momento: a viga na mesa do pilar, ou as duas vigas na cumeeira. Confere a chapa e os
    parafusos com o efeito de alavanca, as soldas, a mesa e a alma do pilar, com enrijecedor e reforço da alma.
    Aceita viga inclinada até 30°.
  - Base de pilar: placa, chumbadores, solda, pressão no concreto, arrancamento do cone e força horizontal (atrito,
    barra de cisalhamento ou chumbadores). Rotulada, com os chumbadores entre as mesas, ou engastada, com eles fora.
    BORDA DO CONCRETO: a força horizontal dos chumbadores ou da barra de cisalhamento pode arrancar uma lasca do pedestal. O programa
    confere isso em cada borda. Se o concreto não basta, a opção "A armadura do bloco leva o arrancamento e a borda" passa a força para
    os estribos: o pedestal do modelo ganha três deles nos 15 cm de cima, na bitola que for preciso, no desenho e na lista de aço. Se a
    base não está em cima de um pilar do modelo, a janela diz quanto estribo pôr.
    BARRA DE CISALHAMENTO EM CRUZ: se há força na altura e na largura do perfil (por exemplo, com contravento na parede), entram duas
    chapas cruzadas, porque uma só não segura a força que corre ao longo dela. Com dois chumbadores no eixo, a chapa atravessada sai do
    meio, para não bater neles.
  - Emenda de viga com chapas nas mesas e na alma.
  - Nó com chapa gusset: as diagonais em cantoneira ou U que chegam ao nó, num plano só. Se chegam diagonais da parede e do
    telhado no mesmo nó, crie um gusset para cada plano: escreva o nome de uma diagonal em "Barra que chega".
  - Suporte de terça: chapa em pé, soldada na mesa da viga, com a alma da terça de chapa dobrada parafusada nela. Um por
    nó, para uma terça, para duas que acabam ali ou para uma contínua. Confere os parafusos, os furos na chapa fina
    (esmagamento, rasgamento e seção líquida, NBR 14762), a chapa, a solda e a mesa da viga no arrancamento.
    "Terça sentada na mesa da viga": a carga para baixo passa direto, e a alma da terça é conferida ao esmagamento.
    Serve também em cima do banzo de uma tesoura de chapa dobrada: aí confere a parede do banzo junto à solda.
    No 3D, a terça passa a ser desenhada em cima da viga, com a mão-francesa que chega nela. O cálculo da estrutura continua com os
    eixos no mesmo nó.
  - Nó de treliça soldado, em banzo U: diagonais e montantes em U dentro do banzo, com filete na borda das duas mesas dele e, se
    pedir, ao longo de cada borda da barra. Uma ligação por nó, com todas as barras. Confere a solda em chapa fina, a barra presa só
    pelas mesas e o banzo entre uma barra e outra. Se as barras se cruzariam na borda do banzo, o programa afasta uma da outra, conta
    o momento desse afastamento e mostra quanto foi. Às vezes, virar a abertura de uma diagonal (giro mais 180°) resolve: a janela diz.
    Banzo que acaba no nó (cumeeira, apoio) pede solda de topo com o vizinho; ela não é calculada.
  - Suporte de longarina em pilar de concreto: uma chapa chumbada na face de fora do pilar, com a chapinha em que a longarina é
    parafusada. Os chumbadores ficam acima e abaixo dela, 2 ou 4. A folga de 30 mm deixa lugar para a porca; nos pilares mais rasos da
    parede ela é maior, para as longarinas ficarem alinhadas por fora. São verificados os parafusos, a chapa fina, a solda, as duas
    chapas, os chumbadores (tração, corte e os dois juntos), o cone de concreto e a borda do pilar.
  - Correntes: não têm ligação calculada, porque a força é só o peso da parede. O usual é um parafuso de 1/2" ou uma ponta
    rosqueada na alma de cada longarina.
  - Apoio de tesoura, com chumbadores: chapa sob a ponta do banzo de baixo, soldada nele e chumbada no pilar de concreto. Os
    chumbadores vão dos dois lados do banzo ou, em pilar estreito, em linha com ele: um atrás da ponta e outro dentro do U.
    Confere o concreto, a chapa, a solda, os chumbadores, o arrancamento e a força horizontal. Se o concreto não segura o
    arrancamento ou a borda sozinho, a armadura do pilar leva: o programa diz quanto aço é preciso e aperta os estribos do topo. No 3D, o pilar acaba embaixo da chapa.
  PARAFUSOS: A307, A325, A490 e ISO 8.8, com a rosca no plano de corte e furo padrão. Chapas A36 ou grau 50, solda E60 ou E70.
  FORÇA MÍNIMA: a norma pede pelo menos 45 kN de cálculo, menos em terças, longarinas e travejamentos, e metade da resistência da
  barra nos nós de treliça soldados. Nas terças
  o programa já desmarca; nas outras, a caixa fica na janela.
  Onde aparecem: vista 3D com a seção real (clique leva ao nó), pranchas em DXF e PDF, memorial, CSV,
  Quantitativo (parafusos por unidade, chapas e solda em kg) e "O que falta".
  - Não há preço de referência para parafuso, chapa e solda: digite os seus em Preços.
  - Mudou a carga ou o perfil: calcule (F5), e as ligações são conferidas de novo com as mesmas medidas.
  - Analisar > Refazer ligações que não atendem: procura medidas novas só para as que falham, e para as iguais a elas. As outras não
    mudam, e Ctrl+Z desfaz. Use também em projeto feito antes da 0.67.0: a conta da borda do concreto é nova, e algumas bases e apoios
    de tesoura que passavam podem aparecer em "O que falta".
  - O quantitativo conta as barras de nó a nó. Nas ligações em que o pilar precisa passar do nó, a janela diz quanto.
  LIMITES. Ligação não muda os esforços: a chapa de topo conta como rígida e a ligação pela alma como rótula.
  Não entram: parafuso em ligação por atrito, base com momento nos dois eixos, flexão da parede de tubo onde o gusset
  é soldado, chapa de topo na alma do pilar, mísula, solda de campo, fadiga e a flexão do chumbador na argamassa.
  A sapata embaixo é conferida à parte, na janela das sapatas.

MUROS DE ARRIMO, RESERVATÓRIOS E CONSOLOS (Ctrl+U)
  Uma janela com três abas. À esquerda os dados, à direita a lista das peças, o desenho
  da armação e o cálculo. O que você digita aparece na hora como prévia; só entra no
  projeto em "Criar nova" ou "Aplicar à escolhida" (Ctrl+Z desfaz).
  - "Sugerir medidas": procura as espessuras e larguras mais baratas que atendem aos dados
    digitados. Mostra a prévia, não grava. Confira antes de usar.
  - Posição: um nó de referência, se quiser que a peça ande junto com ele, mais o
    afastamento. Sem nó, vale a coordenada digitada.
  - As peças aparecem na vista 3D (T), com o volume delas ("Seção real") ou só o contorno.
    Clique escolhe, Delete exclui, e o painel abre a janela. Exibir > "Mostrar muros,
    reservatórios e consolos" esconde e mostra.
  - Entram no memorial, no CSV, nas pranchas (com o número de cada barra nos cortes), no
    quantitativo, no corte do aço, na lista de materiais e em "O que falta". Peça que não
    atende não soma aço e não vai para as pranchas.
  - Não dependem do F5: um projeto pode ter só um muro. Copiar e colar barras não as leva.
  - Preço da fôrma: a tabela não tem um serviço próprio; vale o de fundação, marcado como
    aproximado. Troque na janela de preços.

  MURO DE ARRIMO (em L ou T invertido, em balanço)
  - Empuxo ativo de Rankine ou de Coulomb, ou em repouso; coesão, terreno inclinado,
    sobrecarga, água atrás do muro e carga no topo. A parte em que a coesão faria a terra
    puxar o muro conta como zero.
  - Tombamento e deslizamento com a sobrecarga pesando sobre o talão e sem ela: vale o pior.
    Tensão no solo pelo trapézio, ou pelo triângulo se a base descola; no mínimo 2/3 dela
    comprimida. Dente embaixo e terra na frente (passivo) são opcionais.
  - Parede, ponta e talão: flexão, cortante sem estribos, fissura e armadura mínima. Metade
    das barras da parede para onde a outra metade basta, já com a ancoragem.
  - Segurança de fábrica: 2,0 ao tombamento e 1,5 ao deslizamento. A NBR 11682 muda com o
    risco do local: confira e altere nos dados do solo.
  - Fora do cálculo: ruptura global do talude, recalque, sismo, contrafortes e tirantes.

  RESERVATÓRIO (elevado, apoiado no solo ou enterrado; uma ou duas células)
  - A caixa inteira é calculada de uma vez: fundo, paredes e tampa são placas ligadas nas
    arestas, então o momento de um lado passa para o outro. Entram também a tração que a
    água põe nas paredes vizinhas e no fundo.
  - Carregamentos: cheio, uma célula cheia, e vazio com a terra e o lençol em volta. Cada
    peça é armada pelo pior deles, nas duas faces.
  - Fissura máxima de fábrica: 0,20 mm. É ela, quase sempre, que manda no aço.
  - Elevado: as paredes são também vigas-parede entre os pilares, com a armadura delas. O
    peso, a água e a sobrecarga vão para os nós dos pilares que estiverem nos cantos (até
    30 cm do eixo das paredes). Sem pilar ali, o cálculo avisa e não segue. A água entra
    como carga acidental. Com duas células e pilares no meio, as paredes contínuas podem
    levar até 25% a mais para os do meio: o programa divide sem esse acréscimo.
  - Vento no elevado: digite a pressão vezes o coeficiente. A força vai para os pilares nos quatro
    sentidos, com o par que ela faz (um lado comprime, o outro alivia), e as combinações a somam com o
    reservatório cheio e vazio. O vento do prédio (Analisar > Vento) não inclui o reservatório.
  - Abertura de visita na tampa (60 cm de fábrica): as barras cortadas voltam em volta dela, mais uma
    inclinada em cada canto. Ponha-a perto de um canto da célula. Projeto da 0.47 abre sem ela.
  - No solo: tensão, molas sob o fundo e flutuação do reservatório vazio (mínimo 1,2, só com
    o peso dele).
  - Fora do cálculo: vento nas paredes (pequeno perto da água), retração presa, recalque desigual e
    impermeabilização.

  CONSOLO (curto, numa face do pilar)
  - Força até meia altura útil da face do pilar: atrito-cisalhamento. Daí até uma vez a
    altura útil: treliça de tirante e biela. Passou disso é viga em balanço, e o programa
    recusa. Vale sempre o maior tirante dos dois modelos.
  - Tirante em laços deitados, que ancoram na ponta sem depender de solda, costura, estribos em pé
    e a ancoragem dentro do pilar. "Pegar as medidas do pilar" copia a seção dele.
  - Força horizontal: 20% da vertical, se não houver outra. Com apoio soldado ou rígido ela é
    maior: desmarque a caixa e digite.
  - A carga e o momento dela vão para o pilar, na altura do topo do consolo. A força horizontal
    não vai: ela depende de como a viga está presa. Se for real, lance-a como carga no pilar.

ESCADAS E ELEVADORES (tecla U)
  Escada de laje maciça, armada no sentido do lance, com degraus retos: reta (com ou
  sem patamar), em L com patamar e em U com patamar.
  - "Encaixar e criar": escolha o tipo, o vão entre vigas e o lado da partida. O
    programa propõe degraus (espelho de até 18 cm, piso de 28), larguras, patamar e a
    menor espessura que atende. "Repetir em todos os pisos" cria uma em cada piso.
  - O patamar das escadas em L e em U precisa de uma viga na cota dele. "Criar a viga
    do patamar, se faltar" desenha uma de pilar a pilar, com a seção da viga de
    chegada; o pilar é dividido ali. Confira a seção depois.
  - Tudo pode ser alterado: mude os campos e clique em "Aplicar às marcadas". As
    medidas são entre os EIXOS das vigas. Fora de um vão regular, informe o nó de
    referência e o afastamento, em Posição, e use "Criar outra com estes dados". Se a
    escada não encostar numa viga (folga de 2 cm), o programa diz qual está perto.
  - Escada em L: escolha o lance que vai até a viga do patamar; o outro se apoia no
    patamar. No encaixe, vale o que já tiver viga.
  - "Partida apoiada no solo": a reação de baixo não vai para nenhuma viga.
  - Cargas: peso da laje e dos degraus (com o Peso próprio ligado), revestimento e
    sobrecarga. Vão sozinhas para as vigas ao calcular (F5). Não as lance de novo.
  - No desenho da janela: roda do mouse aproxima, arrastar move, duplo clique mostra
    tudo.
  Cálculo (NBR 6118:2023): faixas biapoiadas com o vão em planta, por metro de
  largura. Flexão, cortante sem estribos, flecha com fissuração e fluência (l/250),
  armadura mínima, distribuição e barras de cima nos apoios. Onde o lance chega ao
  patamar, as barras se cruzam, para a dobra não empurrar o cobrimento.
  Na L, o patamar conta inteiro na faixa principal e pela metade na outra, e a viga
  dele recebe mais 15%. Esses ajustes vêm da comparação com elementos finitos de
  placa em onze formatos. A soma das reações passa até 15% do peso da escada.
  Não faz: degraus em leque, escada helicoidal, em balanço ou com viga central, nem
  largura menor que 50 cm. A escada não trava os pisos. A laje vizinha não entra
  como engaste.
  Elevador (segunda aba):
  - Escolha o vão no piso que recebe as cargas do equipamento, com viga nos quatro
    lados. Dali para baixo é poço: "Criar em todos os vãos livres", nas lajes, deixa
    aberto, e uma laje que o tampe aparece como erro. No piso de cima pode haver laje.
  - Cargas (do FABRICANTE): máquina e quadro; cabina, contrapeso e cabos; passageiros.
    As que se movem são multiplicadas pelo coeficiente de impacto (valor inicial 2; se
    as reações do fabricante já o incluem, use 1). Ficam no meio das vigas escolhidas.
  - Não faz: paredes de concreto do poço (parede composta em U), cargas no fundo do poço nem a
    fundação dele. Se o equipamento se apoia todo no fundo, deixe as cargas em zero.

FUNDAÇÕES (tecla B)
  No campo "Tipo": sapata isolada, de divisa, associada ou corrida, bloco sobre estacas ou
  radier. As sapatas chamam-se S1, S2...; os blocos, B3, B4...; os radiers, R1. Todas usam as
  reações das mesmas combinações. Um pilar só pode ter uma fundação.

SAPATA ISOLADA
  Retangular, de altura constante ou com a face de cima inclinada, centrada num pilar vertical de
  seção Retangular, Quadrada ou Circular (entra o quadrado de mesma área), no nó do apoio.
  Sob pilar em L ainda não. O nó é o topo da sapata.
  - Informe a TENSÃO ADMISSÍVEL do solo (kPa): vem da sondagem e do projeto
    geotécnico. O valor inicial, 200 kPa, é só um exemplo.
  - "Criar em todos os apoios livres" (ou nos selecionados antes de abrir) calcula
    a estrutura e escolhe lados (de 5 em 5 cm, balanços iguais), altura e
    armadura. "Redimensionar marcadas" escolhe de novo com os dados da janela.
    "Aplicar às marcadas" usa as medidas digitadas, e o programa só verifica.
  - As medidas nunca mudam sozinhas. Se a estrutura mudar, calcule (F5): a sapata é
    verificada de novo e fica vermelha se deixar de atender.
  - Clique na sapata, no desenho, para ver e mudar as medidas no painel.
  - "Face de cima inclinada (menos concreto)": a altura diminui do pilar até a borda, como um tronco de
    pirâmide. Marque antes de criar, ou marque, selecione as sapatas na tabela e use "Redimensionar
    marcadas". O programa escolhe a altura da borda: pelo menos h/3, 15 cm e o que os ganchos das
    barras pedem, com rampa de até 30°, que costuma dispensar fôrma em cima, e uma mesa plana 5 cm
    além do pilar. Sapata pequena, sem espaço para a rampa, fica com altura constante, e o programa
    avisa. Só a isolada tem esta opção; divisa, associada e corrida continuam com altura constante.
  Solo (NBR 6122:2019): reações características, combinações raras e as últimas
  divididas por γf, com o peso da sapata e do aterro (no mínimo 5% da carga). A
  força horizontal gera momento na base. O solo não traciona: a tensão sai da área
  que fica comprimida, com excentricidade nas duas direções. Exige tensão máxima
  até a admissível, 2/3 da base comprimida (metade com as cargas de cálculo), lado
  de 60 cm e segurança de 1,5 ao deslizamento (tan δ; 0 não verifica).
  Concreto (NBR 6118:2023, 22.6), nas combinações últimas: altura de sapata rígida,
  h ≥ (A − ap)/3; ancoragem dos arranques do pilar na altura útil (a bitola é a do
  pilar detalhado, ou 12,5 mm); momento na seção S1, a 0,15 do lado do pilar para
  dentro da face; As = Md / (0,85·d·fyd), com barras de 10 a 25 mm a cada 10 a 20 cm,
  de face a face e com ganchos; compressão diagonal no contorno do pilar.
  Recalque: ligue "Recalque do solo nas sapatas" nas Considerações do cálculo e informe o
  coeficiente de reação do solo, kv (kN/m³), do relatório geotécnico. Com ele o apoio deixa de ser rígido: a vertical vira uma mola kv·A e,
  onde o apoio é engastado, os giros viram molas kv·I. Os esforços da estrutura são
  recalculados com isso, em toda análise. kv = 0 mantém o apoio que não cede.
  - "Estimar kv" usa kv = 120·σadm (Bowles), só para sentir o efeito.
  - O recalque mostrado é a carga do pilar / (kv·área), na pior combinação de serviço;
    o maior recalque diferencial, dividido pela distância, aparece nos Resultados.
    Referência usual: até 1/500 para não fissurar paredes.
  - Mudar as medidas muda as molas: o programa recalcula e, ao criar ou redimensionar,
    aumenta as que deixarem de atender.
  Arranques, em todas as fundações: com o pilar detalhado, sai uma barra de espera para cada barra
  dele, da mesma bitola, na mesma posição. Ela desce até a armadura de baixo, com um pé de 90° só
  para apoiar, e sobe o traspasse. Vão também os estribos de dentro da fundação, iguais aos do
  pilar. Entram na lista de aço, no plano de corte e na prancha; as medidas da fundação não mudam.
  Não faz: capacidade de carga do solo, lençol freático, adensamento ao longo do tempo e influência de uma sapata na outra. Copiar um trecho não
  leva as fundações.

SAPATA DE DIVISA
  Encosta no limite do terreno, e uma viga de equilíbrio (alavanca) leva a excentricidade
  até o pilar interno.
  - Escolha de que lado está a divisa. Sem apoio selecionado, vale para os pilares a menos
    de 50 cm do mais próximo dela. O pilar interno é o alinhado em X ou Y mais próximo.
  - R1 = N1·(L − e)/(L − excentricidade da sapata), com o momento e a força horizontal do
    pilar. O pilar interno é aliviado de R1 − N1: a fundação dele é verificada com e sem o
    alívio, e aparece erro se a viga o levantar.
  - A aba é armada em balanço a partir da viga, que é dimensionada como as outras vigas do
    programa (aba "Viga" da janela). O cortante vale no eixo do pilar, a favor da segurança.

SAPATA ASSOCIADA
  Uma sapata para dois pilares próximos, alinhados em X ou Y, com viga de rigidez.
  - Selecione os dois apoios antes de abrir, ou escolha os pilares na janela. Se um deles
    já tinha sapata, a associada toma o lugar dela.
  - O centro fica na resultante das cargas, e o comprimento é o de menor volume.
  - "O primeiro pilar está na divisa": a sapata não passa dele. Se ele for o mais carregado, a
    retangular não alcança o outro pilar, e o caminho é a viga de equilíbrio.
  Nas duas, o recalque não é calculado (apoio que não cede).

SAPATA CORRIDA E RADIER
  Sapata corrida: uma base comprida sob dois ou mais pilares alinhados em X ou em Y, com viga de
  rigidez. Sem apoio selecionado, sai uma para cada linha de pilares na direção escolhida.
  Radier: uma laje no solo sob todos os pilares (ou só os selecionados; pode ser um só). A
  fundação nova toma o lugar das que esses pilares já tinham.
  - Solo como molas (Winkler): a tensão em cada ponto é kv vezes o recalque, e onde a base
    subiria a mola some. Informe kv, do relatório geotécnico. Sem ele, o programa usa
    120·σadm e avisa: momentos e recalques dependem muito desse número.
  - "Borda além dos pilares" é a mínima. Ela cresce se o solo ou a punção pedirem, a menos que
    você marque "Não passar dessa borda".
  - "Carga no radier" (kN/m²) é o piso e o uso do térreo apoiados nele. "Parede no eixo" (kN/m)
    fica sobre a viga da corrida.
  - Resultado: maior tensão, recalque de cada pilar e o diferencial entre eles. Na janela, um mapa
    de tensões e um de recalques (radier) ou as curvas ao longo da sapata (corrida). A aba "Armadura"
    mostra os mesmos desenhos das pranchas; a roda do mouse amplia.
  Armadura do radier: malha embaixo e em cima, de ponta a ponta, com as pontas dobradas fechando a
  borda. Onde ela não basta, entra uma barra a mais em cada vão. Mínimos de 0,67·ρmín nas malhas e
  ρmín sob os pilares. Momentos na média de uma faixa de 3h.
  Punção do radier: como na laje lisa, com o alívio da pressão do solo dentro do contorno (menos o
  peso do radier). Com o alívio, contornos mais perto que 2d também são verificados, com a resistência aumentada em
  2d/a (Eurocode 2, 6.4.4). O programa escolhe bordas, espessura e aço de menor custo sem conectores.
  Se você digitar uma espessura menor, eles aparecem.
  Armadura da corrida: aba em balanço a partir da viga e a viga dimensionada como as outras.
  Arranques: a altura da base precisa ancorar as barras do pilar. Onde o concreto do pilar leva a força
  sozinho, bastam 0,8 do comprimento básico.
  Não faz: parede sem pilares, vigas ou alvenaria sobre o radier, radier em L, nervurado ou com espessura
  variável, estacas sob o radier, protensão, torção da viga da corrida e fissuração.
  Prédio e fundação juntos: ligue nas Considerações do cálculo. O radier e a sapata corrida entram
  inteiros no cálculo do prédio, com a rigidez deles e o kv. Onde o solo cede mais, o pilar descarrega
  nos vizinhos pelas vigas; as reações, as armaduras do prédio e a própria fundação saem dessa conta.
  - Vale em toda análise, no plano e em 3D, e nas frequências. Mudar o radier apaga os resultados: é
    preciso calcular de novo. Ao criar ou redimensionar, o programa recalcula até tudo atender.
  - Na ligação com o prédio, o solo também segura para baixo: se a base for descolar, o cálculo da
    fundação continua mostrando o descolamento, mas o prédio não o sente. O peso do próprio radier
    não entra no recalque do prédio, porque abaixa todos por igual.
  - Sapata de divisa, associada e bloco sobre estacas continuam sem ceder.

BLOCO SOBRE ESTACAS
  De 1 a 5 estacas iguais, pelo método das bielas de Blévot.
  - Informe diâmetro, CARGA ADMISSÍVEL e distância entre eixos (3 diâmetros nas moldadas no
    local, 2,5 nas pré-moldadas): vêm do projeto geotécnico. "Automático" usa o menor número
    de estacas que atende; com duas ou três, escolhe também o sentido.
  - Verifica a estaca mais carregada (com momentos e peso do bloco), estaca puxada, ângulo das
    bielas (45° a 55°), tensão nelas junto ao pilar e às estacas, ancoragem dos tirantes e dos
    arranques. As armaduras usam a carga da estaca mais carregada em todas.
  - Uma estaca não segura momento, e duas só no sentido delas. Ponha uma viga baldrame no
    outro sentido e solte o giro do apoio: o cálculo passa o momento para a viga.
  Não faz: a estaca em si (comprimento, atrito, armadura), força horizontal nas estacas,
  recalque, mais de 5 estacas, bloco para dois pilares.

DESCER OS APOIOS ATÉ AS SAPATAS (Analisar)
  O SIGMA considera que o nó do apoio é o topo da sapata. Nos galpões montados da 0.59.0 à 0.63.0, o apoio ficou no nível do chão e a
  sapata, mais funda: faltou o trecho enterrado do pilar, e com ele o momento que a força do vento faz até a sapata. "O que falta"
  avisa quando é o caso.
  - O comando acrescenta esse trecho, desce os apoios, refaz o vento (que começa no chão) e aumenta as sapatas que precisarem.
    Depois, refaça a armadura dos pilares (F6). Um Ctrl+Z desfaz tudo.
  - O aviso só reconhece galpão com o vento de galpão ligado. Nos outros projetos, confira você: o nó do apoio precisa estar no topo
    da sapata, e não no piso.

VIGAS BALDRAME (Analisar > Vigas baldrame)
  Liga cada fundação à vizinha alinhada em X e em Y, no nível dos apoios; com apoios
  selecionados, só entre eles. Informe a seção e, se houver, a parede em cima.
  - Entram como vigas comuns (V), já detalhadas com 4 cm de cobrimento. A carga delas chega às
    fundações: se alguma deixar de atender, a aba Mensagens avisa. Redimensione na janela (B).
  - Fundações ligadas têm o deslizamento verificado em conjunto. Isso também vale para vigas
    que você já tinha desenhado nesse nível: uma sapata que antes escorregava sozinha pode
    passar a atender. A viga leva então a força que a sapata não segura sozinha: as notas da sapata dizem quanto, e quanto aço
    somar na armadura corrida da viga, porque o detalhamento dela não inclui essa força.
  - Onde já há viga de equilíbrio ou de rigidez, nada é criado.

SUGERIR SEÇÕES E PADRONIZAR (Ctrl+D)
  Analisar > Sugerir seções e padronizar. Nada muda até você aplicar.
  - Vigas e pilares: experimenta seções usuais em cada peça, com os esforços do último
    cálculo, e dimensiona cada uma por completo (nas vigas, também flecha e fissuras).
    Mostra concreto, aço, fôrma e custo de agora e da mais barata que atende. Em
    "Sugerida" dá para escolher outra; "não atende" mostra o motivo ao passar o mouse.
  - Os preços são valores de partida: troque pelos da sua obra. Só a proporção entre
    concreto, aço e fôrma muda a escolha.
  - "Manter a largura" muda só a altura das vigas.
  - "Padronizar": no máximo 1 a 4 seções diferentes, com o menor custo total.
  - Sapatas: no máximo 1 a 4 tamanhos; cada tipo fica com as medidas da maior do grupo.
  - "Aplicar as marcadas" troca, recalcula e diz se alguma deixou de atender, porque
    seções novas mudam os esforços. Se disser, sugira de novo. Um Ctrl+Z desfaz tudo.
  Só concreto C20 a C50, de seção retangular ou quadrada: pilares circulares e em L ficam
  de fora da sugestão e são detalhados um a um (D). A sugestão não olha
  arquitetura, vento no topo nem γz: confira os Resultados depois de aplicar. Para isso
  existe o estudo do prédio inteiro, logo abaixo.

OTIMIZAR O CUSTO DO PRÉDIO (Ctrl+Shift+D)
  Analisar > Otimizar o custo do prédio. Trabalha numa cópia: o projeto só muda em
  "Aplicar ao projeto", e um Ctrl+Z desfaz tudo.
  - O que muda: altura das vigas (e largura, se você liberar), seção dos pilares, altura
    das lajes maciças e treliçadas, classe do concreto e medidas das fundações.
  - "Pilares menores nos andares de cima": depois da busca, testa em cada pilar uma seção menor
    a partir de cada piso, já com os arranques, as emendas e as barras que param ali. Só fica o
    que sai mais barato com o prédio recalculado. No máximo uma mudança por pilar, centralizada.
  - Treliçadas: alturas de catálogo (enchimento de 8, 12, 16, 20, 25 e 30 cm, mais a capa da
    laje); a treliça acompanha a altura. Informe o preço do enchimento por m³.
  - A cada troca o prédio inteiro é recalculado, porque seções novas mudam os esforços das
    outras peças. Uma solução só substitui a anterior se nada novo reprova e o custo cai.
    Entram todas as verificações do programa: vigas, pilares, lajes, escadas, fundações,
    vento (H/1700 e H/850) e γz (até 1,10 no cálculo de 1ª ordem e 1,30 com P-Delta).
  - Se o projeto já tem peças que não atendem, resolver isso vem antes de economizar.
  - "Altura máx. das vigas" começa na maior altura de hoje: portas, janelas e pé-direito
    continuam cabendo. "Laje mínima" evita laje fina demais para ruído e vibração.
  - "Seções de viga" e "de pilar": quantas seções diferentes você aceita na obra. Se o
    limite não couber (vigas de larguras diferentes, por exemplo), fica o menor possível.
  - Lajes de mesma espessura e mesmas cargas mudam juntas.
  - Preços: vêm preenchidos com os do projeto (Analisar > Preços e barra comercial) ou, no que
    você não informou, com os da tabela do estado escolhido (SINAPI). Uma linha diz a origem.
    A fôrma tem preço próprio para viga, pilar, laje e fundação. O que você mudar aqui vale só
    para o estudo e para a sugestão de seções, até fechar o programa.
  - "Busca fina": tempo máximo para testar trocas uma a uma depois da busca principal. "Parar
    e usar o que achou" vale a qualquer hora.
  Abas: Resumo (onde está o dinheiro, antes e depois), Peças (cada seção), Comparações (classe
  do concreto, custo por número de seções e preços 20% maiores e menores) e Andamento.
  "Salvar em PDF" grava o estudo.
  Antes de usar: lance o vento e ligue as combinações. Sem vento o estudo escolhe pilares
  pequenos demais, e avisa.
  Não muda: posição de pilares e vigas, largura e cobrimento por conta própria, lajes
  nervuradas moldadas na obra, escadas, pilares circulares e em L (verificados, mas mantidos),
  número de estacas. Não entram no custo: emendas do aço, perdas de corte, escoramento,
  escavação e estacas. A solução é a melhor entre as testadas, não uma prova de que não há
  outra mais barata.

O QUE O DETALHAMENTO FAZ E NÃO FAZ
  Vigas. Base: NBR 6118:2023, flexão simples e composta, cortante (modelo I),
  torção, armadura mínima, decalagem do diagrama, ancoragem, armadura de pele e
  ligação mesa-alma. A Emenda 1:2026 da norma
  NÃO foi incorporada (ela altera o cortante do modelo I e a armadura junto
  aos apoios, entre outros pontos).
  Serviço, nas vigas detalhadas:
  - Flecha (17.3.2): a da análise na combinação quase permanente, vezes Ic/Ieq
    (Branson, com as barras escolhidas, média dos trechos de momento positivo e
    negativo) e vezes 1 + αf (fluência, carga aplicada a 1 mês). O limite é o do
    campo "Flecha máx.". "Contraflecha" desconta até vão/350.
  - Fissuras (17.3.3): abertura nas combinações frequentes, contra 0,4 mm (classe
    I), 0,3 (II e III) ou 0,2 (IV). Se passar, o programa põe mais aço.
  - Sem detalhamento, a flecha de uma viga de concreto é a da seção bruta, MENOR
    que a real: não serve para aprovar a viga. Os Resultados avisam.
  - Projetos sem combinações usam o carregamento lançado inteiro nas duas contas.
  Não faz: fck acima de 50 MPa, posição das emendas, comprimento de apoio em peça de largura desconhecida, e flecha e
  fissuras de vigas em flexão composta.
  Nós, a partir da 0.37.0:
  - Onde as barras de cima de duas vigas se cruzam, as da menos carregada passam por baixo, e a
    altura útil dela é menor junto desse apoio. O desenho do nó diz qual passa por cima.
  - Se as barras não passam entre as do pilar, o programa tenta menos barras por camada. Só troca
    se tudo continuar atendendo com até 25% a mais de aço; senão, a lista de pendências avisa.
  - Cortante no nó: conferido pelo ACI 318 (sem exigência sísmica), porque a NBR 6118 não traz um
    critério. Se passar do limite, aparece como atenção, e a decisão é do engenheiro. Não confere
    nó de viga apoiada em viga, nem ligação em concreto pré-moldado.
  Desde a 0.53.0 entram também as barras de baixo que se cruzam, as da laje sobre a viga, a laje pendurada em
  viga invertida e o topo do pilar. Projetos antigos podem mudar um pouco: veja "O que mudou na armação". Não
  confere: o choque de uma dobra com as barras da viga perpendicular nem o nó de pórtico que abre (canto com
  momento que traciona por dentro).
  É um pré-dimensionamento: um engenheiro responsável deve conferir antes de
  qualquer execução.

QUANTITATIVO DE MATERIAIS
  Aba "Quantitativo de materiais", ao lado de Resultados (arraste a borda para
  ampliar).
  - Volume e massa por material (por exemplo, cada classe de concreto). Para
    separar C20 de C50, use um material para cada um nas barras.
  - Aço das armaduras: comprimento total e massa por bitola e a massa total,
    com estribos, porta-estribos, ganchos e o traspasse das emendas nas barras
    maiores que a comercial (12 m). Na janela da viga, esse traspasse aparece à parte.
  - Lajes: volume (área x espessura) e aço, somados aos totais.
  O aço vem só das vigas, pilares e lajes calculados que atendem. Barras sem
  detalhamento entram no volume, mas não no aço; a aba avisa.

PRÉ-ORÇAMENTO E PREÇOS (alto da aba Quantitativo; Analisar > Preços e barra comercial)
  O pré-orçamento já sai pronto, sem preencher nada: um quadro com lajes, vigas, pilares, fundações, escadas e
  alvenaria nas linhas, e concreto, aço, fôrma e alvenaria nas colunas.
  - De onde vêm os preços: SINAPI, da Caixa e do IBGE, novembro de 2026 (publicada em 11/12/2026, a mais nova em
    29/12/2026), com desoneração da folha. Cada linha mostra o código da tabela.
  - Estados: São Paulo e Rio de Janeiro. Em outro lugar, escolha o mais parecido e troque os preços que tiver, ou
    "Nenhuma" para usar só os seus. Os seus não mudam ao trocar de estado.
  - Em cinza, a referência; em preto, os seus. Digite por cima para mudar; apague para voltar à referência.
  - Concreto: usinado e bombeado, por m³, mais o lançamento. Aço: a barra, por kg, sobre as barras inteiras
    compradas, mais corte, dobra e montagem sobre o que fica na obra. Fôrma e alvenaria: por m², com material e mão
    de obra; a fôrma já conta o reaproveitamento.
  - "Aproximado": a tabela não tem o item exato, e o preço vem do mais parecido (bloco de concreto de 11,5 cm, φ32,
    algumas treliças).
  - Sem preço de referência: lajota cerâmica das treliçadas, conectores de punção, perfis de aço e alumínio. Ficam
    fora do total, com aviso, até você informar.
  - Não entram: lucro e despesas da construtora (BDI), frete, projeto, escavação, lastro, estacas, impermeabilização,
    revestimento, acabamento, e a montagem e o escoramento das lajes treliçadas.
  - Os preços não se atualizam sozinhos: uma tabela mais nova vem com uma versão nova do programa.
  - Projeto antigo que já tinha preços: continua só com eles, até você escolher um estado.

LISTA DE MATERIAIS E CUSTOS (Arquivo > Exportar lista de materiais e custos)
  Em Excel ou PDF, começando pelo total e abrindo aos poucos:
  1. Custo total, com tudo somado.
  2. Por elemento: lajes, vigas, pilares, fundações, escadas e alvenaria.
  3. Por material: concreto, aço, alvenaria e fôrma, e as classes de cada um (C25, CA-50...).
  4. Detalhe de cada elemento: concreto por classe (m³), aço por bitola (kg, metros e barras de 12 m),
     fôrma e alvenaria (m²), com o preço, a mão de obra e o custo de cada linha.
  5. Aço por bitola e por comprimento de corte.
  No Excel, clique nos sinais de + à esquerda para abrir cada grupo. Os preços ficam na aba "Preços", nas
  células amarelas: mude um, e a planilha inteira se atualiza. Isso não muda o preço no projeto: para isso,
  use Analisar > Preços e barra comercial, onde também estão a fôrma e a alvenaria (R$/m²).
  - Sem algum preço, o total sai sem ele, e a lista diz quantos faltam.
  - Peças que não atendem ou sem detalhamento ficam sem o aço, com aviso.
  - Alvenaria: as paredes de Analisar > Paredes sobre vigas, com o tipo, a altura e o desconto de vãos. As lançadas
    antes da 0.40.0 não guardaram o tipo: a área sai da carga, com o tipo escolhido na janela de preços.
    Cargas permanentes digitadas à mão sobre vigas podem ser paredes ou não: o pré-orçamento diz quantos m² dariam,
    e "Contar as cargas digitadas como alvenaria" soma ou tira.
  - Fôrma: área de contato. Nas vigas, fundo e as duas laterais inteiras, sem
    descontar a laje. As treliçadas não levam fôrma.
  - O que não entra: veja em Pré-orçamento e preços.

CORTE DO AÇO (aba ao lado do quantitativo)
  Quantas barras inteiras comprar de cada bitola e como cortar cada uma.
  - "Barras" e "Estribos e ganchos": quantidade de cada comprimento e onde vai
    (V1 N2 = posição N2 da viga V1).
  - "Como cortar": 3 | 2 × 4,1 + 3 × 1,1 | 0,5 quer dizer três barras cortadas assim,
    com 50 cm de sobra em cada. Barras e estribos da mesma bitola dividem as barras.
  - O programa procura a menor compra. Quando ela é comprovadamente a menor, diz "é o
    mínimo possível"; senão, diz quantas barras pode haver a mais.
  - Sobra em negrito: ainda serve para outro uso (50 cm ou mais; mude na janela de
    preços). A menor conta como perda.
  - A barra comercial é de 12 m, a usual no Brasil; dá para mudar.
  - O mesmo projeto dá sempre o mesmo plano, em qualquer computador. Até a 0.43, em prédio
    grande, ele podia variar um pouco de um cálculo para outro.
  - Barra maior que a comercial vira barras inteiras mais um resto, com traspasse de 2
    vezes a ancoragem básica. O lugar da emenda é decisão do projetista.
  Medidas arredondadas para o centímetro de cima, sem a espessura do corte. Até 5 mm o
  aço é CA-60, como se vende. A lista vai também para o memorial e para a planilha.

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
  Vigas, pórticos planos e espaciais (Euler-Bernoulli), lajes maciças,
  treliçadas e nervuradas com lados paralelos a X e Y, análise estática linear e de 2ª ordem, flambagem elástica e
  frequências naturais, escadas retas, em L e em U, muros de arrimo em balanço,
  reservatórios de seção retangular e consolos curtos. Não entram: deformação por cortante, rótulas plásticas,
  empenamento na torção e sismo. Molas
  são só de rotação, lineares.
  Verificações normativas: detalhamento de vigas e pilares, cálculo das lajes, barras de aço e ligações metálicas,
  com os limites descritos acima. Confira os resultados antes de usá-los em um
  projeto real.

  Ao comparar com o Ftool, desative lá a deformação por cortante.
