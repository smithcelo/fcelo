# Formato de projeto (.viga), versão 3.2

JSON em UTF-8. Valores em SI (m, Pa, m², m⁴).

| Campo | Conteúdo |
| --- | --- |
| `format` | sempre `analise-de-vigas` |
| `formatVersion` | `maior.menor` |
| `settings.snapEnabled`, `settings.gridSpacing` | snap e grade |
| `settings.analysis` | `type` (`linear`, `p_delta`, `large_displacement`, `buckling`), `plumb` (desaprumo, m/m), `bow` (m), `steps`, `deflectionRatio` (o n de L/n; 0 = não verificar), `cantileverDouble`, `selfWeight` (ausente = falso) |
| `materials[]` | `id`, `name`, `e`, `unit` (unidade de exibição), `strengthTension`, `strengthCompression` (Pa; 0 = não informada), `unitWeight` (N/m³; 0 = não informado) |
| `sections[]` | `id`, `name`, `area`, `inertia`, `areaUnit`, `inertiaUnit`, `shape`, `dimensions` (m), `dimensionUnit` |
| `nodes[]` | `id`, `x`, `y`, `z` (y = z = 0) |
| `elements[]` | `id`, `type` (`beam_eb`), `nodes` [inicial, final], `material`, `section` (0 = não definido) |

Cada elemento também guarda `releaseStart`, `releaseEnd` (bits: normal 1,
cortante 2, momento 4) e `springStart`, `springEnd` (N·m/rad; 0 = rígida).
Versões anteriores à 0.11.0 não abrem arquivos 3.0.

Cada item de `supports` (`node`, `ux`, `uy`, `rz`) pode ter `facing` (`down`,
`left`, `up`, `right`): o lado escolhido com o giro. Sem o campo, a orientação é
automática. A versão 0.11.0 abre o arquivo e ignora o campo.

Versão maior que a do programa é recusada. Campos desconhecidos na raiz, nos nós e nos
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
`straightBars` e `uniformStirrups` (3.2; ausentes = falso): barras corridas e
espaçamento único de estribos. Só os dados e as escolhas são gravados; as barras são
recalculadas a cada análise. Versões anteriores à 0.14.0 abrem o arquivo, mas
ignoram o detalhamento e o peso próprio.

## Apoios, rótulas e cargas (1.3)

- `supports`: `{node, ux, uy, rz}` (verdadeiro = restrito).
- `hinges`: lista de identificadores de nós.
- `loads`: `{id, type, value, node, segments}`. `type`: `point_force` (N, + para cima),
  `point_moment` (N·m, + anti-horário) ou `distributed` (N/m, + para cima).
  Carga em nó usa `node`; as demais usam `segments` = `{element, a, b}`, em metros desde
  o nó inicial (pontual: a = b).
