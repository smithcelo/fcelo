# Formato de projeto (.viga), versão 1.3

JSON em UTF-8. Valores em SI (m, Pa, m², m⁴).

| Campo | Conteúdo |
| --- | --- |
| `format` | sempre `analise-de-vigas` |
| `formatVersion` | `maior.menor` |
| `settings.snapEnabled`, `settings.gridSpacing` | snap e grade |
| `materials[]` | `id`, `name`, `e`, `unit` (unidade de exibição) |
| `sections[]` | `id`, `name`, `area`, `inertia`, `areaUnit`, `inertiaUnit`, `shape`, `dimensions` (m), `dimensionUnit` |
| `nodes[]` | `id`, `x`, `y`, `z` (y = z = 0) |
| `elements[]` | `id`, `type` (`beam_eb`), `nodes` [inicial, final], `material`, `section` (0 = não definido) |

Versão maior diferente é recusada. Campos desconhecidos na raiz, nos nós e nos
elementos são preservados ao regravar. Campos desconhecidos dentro de
`settings` também são mantidos. Um exemplo está em
`tests/integration/exemplo.viga`.

Arquivos 1.0 são abertos: recebem a biblioteca de exemplo e os elementos ficam
sem material e seção. A biblioteca global usa este mesmo formato e fica na pasta
de dados do usuário do Windows (`AppData`), em `biblioteca.viga`.

## Apoios, rótulas e cargas (1.3)

- `supports`: `{node, ux, uy, rz}` (verdadeiro = restrito).
- `hinges`: lista de identificadores de nós.
- `loads`: `{id, type, value, node, segments}`. `type`: `point_force` (N, + para cima),
  `point_moment` (N·m, + anti-horário) ou `distributed` (N/m, + para cima).
  Carga em nó usa `node`; as demais usam `segments` = `{element, a, b}`, em metros desde
  o nó inicial (pontual: a = b).
