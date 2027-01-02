# Formato de projeto (.viga), versões 3.2 (plano), 4.0 e 5.0 (3D), 6.0 (lajes e pilares), 7.0 (ações), 8.0 (escadas e elevadores), 9.0 (lajes de contorno livre e malha), 10.0 (treliçadas e nervuradas), 11.0 (mais de 12 barras por face de pilar), 12.0 (fundações de divisa, associadas e blocos), 13.0 (ligações viga-pilar), 19.0 (barras de aço), 20.0 (ligações metálicas), 21.0 (vento em galpão), 22.0 (vigas mistas), 23.0 (laje como mesa das vigas), 24.0 (chapa dobrada), 25.0 (perfil Z e suporte de terça), 26.0 (cartola, tubo dobrado e nó de treliça), 27.0 (apoio de tesoura) e 28.0 (suporte de longarina e portão)

JSON em UTF-8. Valores em SI (m, Pa, m², m⁴).

| Campo | Conteúdo |
| --- | --- |
| `format` | sempre `analise-de-vigas` |
| `formatVersion` | `maior.menor` |
| `settings.snapEnabled`, `settings.gridSpacing` | snap e grade |
| `settings.analysis` | `type` (`linear`, `p_delta`, `large_displacement`, `buckling`), `plumb` (desaprumo, m/m), `bow` (m), `steps`, `deflectionRatio` (o n de L/n; 0 = não verificar), `cantileverDouble`, `selfWeight` (ausente = falso), `torsionStiffness` (fração da rigidez à torção no 3D, 0 a 1; ausente = 1), `jointReduction` (ligações viga-pilar: 0 ou ausente = rígidas; de 1 a 100 = mola 4EI/l do pilar dividida por este número), `plumbAxis` (0 = X, 1 = Y), `physicalNonlinearity` (ausente = falso), `gammaF` (do γz; ausente = 1,4), `diaphragm` (lajes como diafragma rígido; ausente = falso) |
| `materials[]` | `id`, `name`, `e`, `unit` (unidade de exibição), `strengthTension`, `strengthCompression` (Pa; 0 = não informada), `unitWeight` (N/m³; 0 = não informado) |
| `sections[]` | `id`, `name`, `area`, `inertia`, `areaUnit`, `inertiaUnit`, `shape`, `dimensions` (m), `dimensionUnit` |
| `nodes[]` | `id`, `x`, `y` (vertical: a cota, "Z" na tela), `z` (profundidade, "Y" na tela; 0 nos projetos planos) |
| `elements[]` | `id`, `type` (`beam_eb`), `nodes` [inicial, final], `material`, `section` (0 = não definido) |

Cada elemento também guarda `releaseStart`, `releaseEnd` (bits: normal 1,
cortante 2, momento 4) e `springStart`, `springEnd` (N·m/rad; 0 = rígida).
Versões anteriores à 0.11.0 não abrem arquivos 3.0.

Cada item de `supports` (`node`, `ux`, `uy`, `rz`) pode ter `facing` (`down`,
`left`, `up`, `right`): o lado escolhido com o giro. Sem o campo, a orientação é
automática. A versão 0.11.0 abre o arquivo e ignora o campo.

## Três dimensões (4.0)

Um projeto com algum nó fora do plano (`z` diferente de 0 no arquivo) é gravado
como 4.0, para que versões anteriores o recusem em vez de achatá-lo. Sem nenhum
nó fora do plano, continua sendo gravado como 3.2. Num arquivo 3.x, `z` diferente
de 0 é recusado.

## Apoios e cargas em 3D (5.0)

Um projeto com apoio travando algo fora do plano, ou com carga fora dele, é
gravado como 5.0. Sem isso, continua sendo 3.2 ou 4.0.

| Campo | Conteúdo |
| --- | --- |
| `supports[].ud`, `.rx`, `.rv` | travas fora do plano: força na profundidade (Y na tela), giro em torno de X e giro em torno da vertical (Z na tela). `ux`, `uy` e `rz` continuam sendo X, vertical e giro visto de frente |
| `loads[].direction` = `depth` | força na profundidade |
| `loads[].axis` = `x` ou `z` | momento em torno de X ou da vertical (os eixos como aparecem na tela). Sem o campo: momento visto de frente |
| `groups[]` | grupos de barras: `id` (a partir de 1) e `name`. O grupo 0, Padrão, não é gravado |
| `elements[].moreGroups`, também em lajes, fundações, escadas e poços | (0.44.0) outros grupos da peça, além de `group`; só aparece quando há. Versões anteriores ignoram e mostram o primeiro |
| `elements[].follow` | (0.45.0) `true`: a seção e o giro deste trecho de pilar são os do trecho de baixo. `section` e `roll` já trazem o valor herdado, então versões anteriores abrem com o mesmo resultado |
| `floorTypes[]` | (0.45.0) pavimentos-tipo; só aparece quando há: `id`, `name`, `levels` (cotas, m), `sameSteel` (vigas com a armadura do pior piso). Versões anteriores ignoram e dimensionam cada piso com a sua |
| `settings.underlays[]` | (0.44.0) plantas de fundo; só aparece quando há. `file` (caminho), `relative` (caminho a partir da pasta do projeto), `level` (m; ausente = todos os pisos), `metres` (metros por unidade do desenho), `base` (ponto do desenho), `at` (onde ele fica no projeto, m), `angle` (rad), `hidden` (camadas desligadas), `shown` |
| `elements[].group` | grupo da barra; ausente = Padrão. Só para exibição, não entra no cálculo |
| `elements[].roll` | giro da seção em torno do eixo da barra, rad |
| `materials[].poisson` | coeficiente de Poisson (0 ou ausente = 0,2 na torção) |
| `sections[].inertiaWeak`, `.torsion` | inércia lateral (m⁴) e constante de torção J (m⁴), só na seção livre |

Versão maior que a que o programa conhece é recusada. Campos desconhecidos na raiz, nos nós e nos
elementos são preservados ao regravar. Campos desconhecidos dentro de
`settings` também são mantidos. Um exemplo está em
`tests/integration/exemplo.viga`.

Arquivos 1.0 são abertos: recebem a biblioteca de exemplo e os elementos ficam
sem material e seção. A biblioteca global usa este mesmo formato e fica na pasta
de dados do usuário do Windows (`AppData`), em `biblioteca.viga`.

Os campos de resistência e de flecha são da versão 0.13.0 do programa. Sem eles,
valem 0 (não verificar), 250 e `false`. Versões anteriores abrem o arquivo, mas
ao regravar podem perder esses campos.

## Detalhamento (3.1)

`details`: lista de `{id, elements, fck, fyk, fywk, cover, gammaF, gammaC,
gammaS, aggregate, phiBottom, phiTop, phiStirrup, straightBars,
uniformStirrups}`, em SI (Pa, m). Bitola 0 = escolha automática.
`effectiveFlange` (ausente = verdadeiro) e `flangeBars` (ausente = falso): opções
das seções T. Seções T: `shape` `t` ou `t_inverted`, `dimensions` = [h, bf, bw, hf];
versões anteriores à 0.20.0 não as desenham.
`straightBars` e `uniformStirrups` (3.2; ausentes = falso): barras corridas e
espaçamento único de estribos. `crackLimit` (m; ausente = 0,0003; 0 = não verificar)
e `camber` (contraflecha, m), da 0.25.0. `doubleSteel` (permite armadura dupla;
ausente = verdadeiro), da 0.26.0. Só os dados e as escolhas são gravados; as barras são
recalculadas a cada análise. Versões anteriores à 0.14.0 abrem o arquivo, mas
ignoram o detalhamento e o peso próprio.

## Lajes e pilares (6.0)

Um projeto com lajes ou com pilares detalhados é gravado como 6.0, para que
versões anteriores o recusem em vez de perder as cargas ou os dados.

- `footings[]` (0.24.0): `{id, node, material, a, b, h, depth, soil, soilWeight,
  friction, cover, phi, group, subgrade}`, em SI. `subgrade` (0.26.0) é o coeficiente
  de reação do solo (N/m³); 0 ou ausente = apoio que não cede, e a sapata não entra na
  análise. Uma por nó de apoio. Versões anteriores ignoram o campo e o preservam ao salvar.
- `slabs[]`: `{id, group (0 = padrão), nodes: [4 ids dos cantos], material, thickness (m),
  finishes (N/m²), live (N/m²), cover (m), psi2, phi (m; 0 = automática)}`.
  Só os dados são gravados; cargas nas vigas, esforços e armaduras são
  recalculados.
- Em `details[]`, pilares têm `column: true`, `barsB` e `barsH` (barras por face;
  0 = automático; no circular, `barsB` é o total; no L, as das faces de fora das abas).
  Com mais de 12 (pilar-parede ou anel), o projeto é gravado como 11.0. `phiBottom` é a bitola longitudinal.

## Apoios, rótulas e cargas (1.3)

- `supports`: `{node, ux, uy, rz}` (verdadeiro = restrito).
- `hinges`: lista de identificadores de nós.
- `loads`: `{id, type, value, node, segments}`. `type`: `point_force` (N, + para cima),
  `point_moment` (N·m, + anti-horário) ou `distributed` (N/m, + para cima).
  Carga em nó usa `node`; as demais usam `segments` = `{element, a, b}`, em metros desde
  o nó inicial (pontual: a = b).

## Ações, combinações e vento (7.0)

Um projeto com alguma carga acidental ou de vento é gravado como 7.0: versões
anteriores somariam os dois sentidos do vento.

- `loads[].action`: `live`, `wind_x_plus`, `wind_x_minus`, `wind_y_plus` ou
  `wind_y_minus`. Sem o campo: permanente.
- `loads[].origin`: `wall` ou `wind` nas cargas criadas pelo programa. Sem o
  campo: desenhada pelo usuário.
- `settings.analysis.combinations`: `{enabled, alternate (0.25.0; ausente = falso), gammaG, gammaGFavourable, gammaQ,
  gammaW, psi0, psi1, psi2, psi0Wind, psi1Wind, psi2Wind}`. Sem o campo, as
  combinações ficam desligadas.
- `settings.purchase` (0.27.0): `{stock (m; barra comercial), useful (m; sobra que se
  aproveita), materials: [{name, price}], steel: [{diameter (m), grade (MPa), price}]}`.
  `price` em R$/m³ para concretos e R$/kg para o resto. Só existe se algo foi informado.
  Desde a 0.41.0: `region` ("SP", "RJ" ou "" = sem tabela), `work: [{name, price}]` (lançamento, R$/m³),
  `steelWork` (montagem, R$/kg), `wallType` (tipo das paredes sem tipo) e `typedWalls` (cargas digitadas contam
  como parede). Só guarda o que difere da tabela. Sem `region`: "" se já havia preços próprios, "SP" se não havia.
- `settings.wind`: os últimos dados usados no vento: `{v0 (m/s), s1, category (1 a
  5), s3, drag: [X, Y] (0 = tabela), influence (m), facade (m), directions}`.

## Escadas e elevadores (8.0)

Um projeto com escada ou elevador é gravado como 8.0: versões anteriores calculariam sem
as cargas deles.

- `stairs[]`: `{id, group, node (nó de referência, na cota de saída), dx, dy (m; do nó ao
  canto direito do 1º lance, para quem sobe, no eixo da viga), direction (0 = +X, 1 = +Y,
  2 = −X, 3 = −Y), shape (0 = reta, 1 = L, 2 = U), left, rise (m), risers1, risers2
  (espelhos), tread, start, end, width1, width2, landing, gap (m), carrier (1 ou 2: lance
  que vai até a viga do patamar, na L), ground, material, thickness (m), finishes, live
  (N/m²), cover (m), psi2, phi (m; 0 = automática)}`.
- `elevators[]`: `{id, group, nodes: [4 cantos no piso das cargas], height (m para baixo;
  0 = até a cota mais baixa), machine, suspended, capacity (N), impact, bearing (0 =
  quatro vigas, 1 = as duas paralelas a X, 2 = as duas paralelas a Y)}`.

## Lajes de contorno livre e malha (9.0)

Um projeto com laje de contorno livre, abertura, carga de borda ou com a malha ligada é gravado
como 9.0: versões anteriores não teriam como calculá-lo. Os outros continuam nos formatos de
antes, e abrem com o mesmo resultado.

- `slabs[]`: além dos campos de sempre, `outline` ([[x, y], ...], m, a partir do nó de referência,
  que é o primeiro de `nodes`; os outros três são 0), `openings` (lista de contornos, na mesma
  origem) e `edgeLoad` (N/m, permanente, nas bordas livres). Sem `outline`, vale o retângulo dos
  quatro nós. Os lados são paralelos a X ou Y.
- `settings.analysis.slabMesh`: verdadeiro = malha em todos os pisos. Falso ou ausente = só nos
  pisos com alguma laje de contorno livre, abertura, ou carga de borda.

## Lajes treliçadas e nervuradas (10.0)

Um projeto com alguma delas é gravado como 10.0: versões anteriores as calculariam como maciças.

- `slabs[]`: `kind` ("joist" = treliçada, "ribbed" = nervurada; ausente = maciça) e `ribs`:
  `{width, spacing, topping (m), way (0 = menor vão, 1 = X, 2 = Y, 3 = duas), filler (N/m³),
  solid (m, faixa maciça), camber (m), continuous, truss (nome; vazio = automática)}`.
  `thickness` é a altura total.
- `settings.analysis.slabEdgeSteel`: armadura em cima nas bordas das lajes fora da malha.
  Ausente = não. Não muda a versão do formato.

## Fundações (12.0)

Um projeto com sapata de divisa ou associada, ou bloco sobre estacas, é gravado como 12.0: versões
anteriores as abririam como sapatas isoladas. Só com isoladas, o formato não muda.

- `footings[]`: `kind` (1 = divisa, 2 = associada, 3 = bloco; ausente = isolada), `partner` (nó do
  outro pilar), `gap` (m, face do pilar à divisa), `atLimit`, `shift` (m, do nó ao centro, no
  sentido do outro pilar), `beamWidth` e `beamHeight` (m); `piles` (1 a 5), `pileDiameter`,
  `pileSpacing`, `pileEmbed`, `pileMargin` (m), `pileLoad` (N) e `turned`. Nos blocos, `a` e `b`
  não são usados.

## Ligações (13.0)

Só passa a 13.0 o projeto que usa uma destas escolhas; os outros continuam no formato que tinham.

- `analysis.rigidJoints`: largura dos pilares no cálculo (falso).
- Em `details`, vigas: `mixed` (verdadeiro: o programa pode misturar duas bitolas), `phiBottom2` e
  `phiTop2` (segunda bitola escolhida, m), `vibrator` (0,035 m) e `drop` (topo abaixo do piso, m).
- Em `details`, pilares: `alignB` e `alignH`, −1, 0 ou 1: face alinhada onde a seção muda, no eixo z
  (largura b) e no eixo y (altura h) da barra de baixo.
- `detailingRules` (raiz): regras de armação com que o arquivo foi gravado; 36 na 0.36.0 e 37 a partir da
  0.37.0. Sem o campo, ou com número menor, o programa mostra a lista do que mudou depois do primeiro cálculo.
  38 na 0.38.0: pilar preso só pela laje. 40 na 0.40.0: momento da laje onde outra viga termina no apoio.

## Sapata corrida e radier (14.0)

Só passa a 14.0 o projeto que tem uma das duas.

- `footings[]`: `kind` 4 = corrida e 5 = radier; `others` (nós dos outros pilares, em ordem), `shift` e
  `shiftY` (m, do nó ao centro da base, em X e em Y), `added` (carga permanente a mais: N/m² no radier e
  N/m no eixo da corrida). `gap` é a borda mínima além dos pilares e, com `atLimit`, também a máxima.
  `beamWidth` e `beamHeight` só na corrida.

## Laje biapoiada e sapata inclinada (15.0)

Só passa a 15.0 o projeto que usa uma das duas: versões anteriores calculariam outra peça.

- `slabs[]`: `oneWay`, só nas maciças: 1 = vence o menor vão, 2 = o vão em X, 3 = o vão em Y. Ausente = apoiada em todas as vigas.
- `footings[]`: `sloped`, só na isolada: verdadeiro = face de cima inclinada. A altura da borda não é gravada: sai das medidas.
- `loads[]` com `origin` "wall": `wall`: {`name` (tipo da alvenaria), `height` (m), `openings` (fração de vãos)}. Serve só à lista de
  materiais, não muda o cálculo nem a versão do formato. Ausente nas paredes lançadas antes da 0.40.0.

## Solo ignorado (16.0)

- `settings.analysis.soil` (verdadeiro ou falso): se o kv das sapatas isoladas vira mola no cálculo.
  Ausente = verdadeiro quando alguma sapata isolada tem kv (como nos arquivos anteriores à 0.42.0), e falso
  quando nenhuma tem. O campo só é gravado quando diz o contrário disso.
- Só passa a 16.0 o projeto que tem kv em sapata isolada e o manda ignorar: versões anteriores o
  pendurariam em molas. O kv continua gravado.

## Prédio e fundação juntos, laje lisa contra o vento, temperatura e retração (17.0)

Só passa a 17.0 o projeto com alguma das três ligada: versões anteriores calculariam sem ela.

- `settings.analysis.soilShared`: o radier e a sapata corrida no cálculo do prédio. Ausente = falso.
- `settings.analysis.slabFrames`: laje lisa no pórtico. Ausente = falso.
- `settings.analysis.strain`: `enabled`, `rise` e `fall` (°C), `expansion` (por °C), `shrinkage` (m/m, positivo
  encurta), `gamma`, `psi0`, `psi1` e `psi2`. Ausente = desligada, com os valores de fábrica.

## Muros de arrimo, reservatórios e consolos (18.0)

Só passa a 18.0 o projeto que tem alguma dessas peças: versões anteriores as perderiam, e as cargas delas também.

- `works[]`: `id`, `kind` ("wall", "tank" ou "corbel"), `node` (nó de referência; 0 = nenhum), `dx`, `dy`, `dz` (m, do nó
  ou da origem), `direction` (0 = +X, 1 = +Y, 2 = −X, 3 = −Y), `material`, `cover` (m), `toBuilding` (a carga vai para o
  prédio) e `data`.
- `data`: os campos de `RetainingWall`, `Tank` ou `Corbel` em `src/core/works/Work.h`, com o mesmo nome, em unidades SI e
  ângulos em graus. Campo ausente = valor de fábrica, menos `hatch` (abertura da tampa, desde a 0.48.0): ausente = 0, sem abertura.
- Origem: no muro, o fundo da base, na ponta, no começo dele; no reservatório, o canto do fundo, no eixo das paredes; no
  consolo, o centro do pilar, no topo do consolo.

## Barras de aço (19.0)

Só passa a 19.0 o projeto com perfil laminado (forma "w") ou com dados de verificação digitados: versões anteriores não conhecem a forma.

- `sections[].shape` = "w": perfil W ou HP; `dimensions` = altura, largura da mesa, alma, mesa e raio (m).
- `elements[].steel`: `lx`, `ly` (comprimentos de flambagem em m; 0 = automático), `lb` (travamento da mesa em m; 0 = automático, negativo = presa em toda a
  extensão), `net` (área líquida efetiva sobre a bruta), `centred` (cantoneira com a força no centro) e `tie` (contravento só à tração). Ausente = tudo automático.

## Ligações metálicas (20.0)

Só passa a 20.0 o projeto com ligações: versões anteriores não as conhecem.

- `connections[]`: `id`, `kind` (`cleats` cantoneiras, `tab` chapa soldada, `endPlate`, `base`, `splice`, `gusset`), `node`, `bar` (a barra que chega; ausente
  ou 0 no gusset) e `data`, com um campo por medida, em SI. `grade`, `size`, `steel`, `electrode`, `anchorSteel` e `anchorSize` são posições nas listas de
  `src/core/joints/Parts.cpp`; `width`, `height`, `stiffener`, `doubler` e `lug` iguais a 0 querem dizer automático ou sem. Campo ausente vale o de fábrica.

## Vento em galpão (21.0)

Só passa a 21.0 o projeto com esse vento aplicado ou configurado.

- `settings.wind.shed`: `on`, `openings` (`all`, `two_x`, `two_y`, `dominant`, `sealed`, `given`), `face` (0 a 3: −X, +X, −Y, +Y), `ratio`, `internal` (os dois
  cpi digitados) e `peaks`.
- `loads[].action` ganha `wind_x_plus_2`, `wind_x_minus_2`, `wind_y_plus_2` e `wind_y_minus_2`: o mesmo sentido com a segunda pressão interna.
- `loads[].origin` = `wind_balance`: força no nó da terça que desconta, no pórtico, o pico de sucção das bordas.

## Vigas mistas (22.0)

Só passa a 22.0 o projeto com viga mista ligada.

- `elements[].steel.composite`: `on`, `stud` (diâmetro do pino, m), `studs` (total na viga; 0 = automático), `deck` (altura da nervura da fôrma, m; 0 = laje
  maciça), `pitch` (entre nervuras, m), `alongDeck` (nervuras paralelas à viga), `shored` (escorada) e `camber` (contraflecha, m). Campo ausente vale o de fábrica.

## Laje como mesa (23.0)

Só passa a 23.0 o projeto com a opção ligada em alguma viga: `details[].slabFlange` = true. `detailingRules` = 53 marca as regras de armação da 0.53.0.

## Chapa dobrada (24.0)

Só passa a 24.0 o projeto com perfil de chapa dobrada ou com terça presa à telha.

- `sections[].shape`: `ue` (altura, mesa, enrijecedor e espessura) ou `ud` (U simples: altura, mesa e espessura), em metros e por fora.
- `elements[].steel.sheeted`: true na terça com telha aparafusada na mesa de cima.
- `connections[].bar` num gusset: a diagonal que define o plano. Ausente ou 0, todas as diagonais do nó. Versões até a 0.53.0 ignoram o campo.

## Perfil Z e suporte de terça (25.0)

Só passa a 25.0 o projeto com perfil Z ou com suporte de terça.

- `sections[].shape`: `ze`, com as mesmas medidas do `ue`. A mesa de baixo vai para um lado, e a de cima, para o outro.
- `connections[].kind`: `purlin`. `bar` é uma das terças que chegam ao nó; a do outro lado entra sozinha. Em `data`, `rows` e `columns` são por terça, `width` = 0
  deixa a largura automática, `offset` é a folga entre a terça e a viga, e `seat` = true é a terça sentada na mesa.

## Cartola, tubo dobrado e nó de treliça (26.0)

Só passa a 26.0 o projeto com um desses perfis ou com nó de treliça soldado.

- `sections[].shape`: `cr` (altura, mesa, aba e espessura) ou `tf` (altura, largura e espessura), em metros e por fora.
- `connections[].kind`: `truss`, uma por nó, com `bar` = 0. Em `data`, `weld` é a perna do filete, `width` o comprimento dele ao longo de cada borda
  da barra, `offset` a folga mínima entre as barras na borda do banzo, e `minimum` = true exige metade da resistência da barra.

## Apoio de tesoura (27.0)

Só passa a 27.0 o projeto com apoio de tesoura ou com a altura da parede abaixo do modelo.

- `connections[].kind`: `bearing`, no mesmo nó do `truss`, com `bar` = 0. Usa os campos da base de pilar: `anchors`, `anchorSteel`, `anchorSize`, `offset` (à mesa
  do banzo), `gauge` (entre chumbadores, ao longo do banzo), `outside` = false para os dois em linha com o banzo, `blockX` (topo do pilar, atravessado) e `blockY` (ao longo).
- `settings.wind.shed.below`: do chão ao ponto mais baixo do modelo, em metros.
- `settings.purchase.profileStock` (0.59.0): barra comercial dos perfis de chapa dobrada, tubos e cantoneiras (m). Só é gravado se não for 6.

## Suporte de longarina e portão (28.0)

Só passa a 28.0 o projeto com um suporte de longarina ou com um portão no vento.

- `connections[].kind`: `girt`, com `bar` = uma das longarinas. Usa os campos do suporte de terça e, da chapa no pilar, `webPlate` (espessura), `anchors` (2 ou 4),
  `anchorSteel`, `anchorSize`, `gauge` (entre chumbadores, na altura), `leg` (na largura, com 4), `embedment` e `fck`. `offset` é a folga da chapa à longarina.
- `settings.wind.shed.gates[]`: `{wall (0 a 3: −X, +X, −Y, +Y), from, to (m; coordenada ao longo da parede), height (m; do chão à verga)}`.

## Tesoura em pilar de aço (29.0)

Só passa a 29.0 o projeto com uma destas ligações em `connections[].kind`:

- `portal`: banzo e diagonais de frente à mesa do pilar, com chapa de topo; `bar` = 0. Usa `grade`, `size`, `gauge`, `edge`, `offset` (do parafuso à barra mais próxima), `steel`, `plate`,
  `width` (0 = automática), `electrode` e `weld`.
- `cap`: tesoura sobre um pilar de aço, com duas chapas; `bar` = 0, no mesmo nó do `truss`. Usa `grade`, `size`, `edge`, `offset` (ao banzo ou à face do pilar, o que for mais largo), `steel`,
  `plate` (de cada chapa), `width` (atravessada ao banzo), `height` (ao longo), `electrode`, `weld` (banzo na chapa) e `webWeld` (chapa no pilar).
- `fin`: terça que acaba na alma do pilar; `bar` = a terça. Usa os campos do suporte de terça; `offset` é a folga da ponta à alma.

Longarina em pilar de aço usa `purlin`, e base sobre pedestal usa `base`, com `blockX` e `blockY` iguais aos lados do pedestal.

## Tesoura dos dois lados do pilar de aço (30.0)

Só passa a 30.0 o projeto com um `portal` de `bar` diferente de 0.

- `portal`: com tesoura ou beiral dos dois lados do pilar, há uma ligação para cada lado, e `bar` é uma das barras dele. Com um lado só, `bar` = 0, como na 29.0.

## Apoio abaixo do chão (31.0)

Só passa a 31.0 o projeto com `settings.wind.shed.below` negativo.

- `settings.wind.shed.below` negativo: o modelo começa essa distância abaixo do chão, no topo das sapatas. O trecho enterrado não recebe vento, e as alturas do vento contam do chão.
