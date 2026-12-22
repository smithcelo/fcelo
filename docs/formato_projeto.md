# Formato de projeto (.viga), versão 1.0

JSON em UTF-8. Comprimentos em metros.

| Campo | Conteúdo |
| --- | --- |
| `format` | sempre `analise-de-vigas` |
| `formatVersion` | `maior.menor` |
| `settings.snapEnabled`, `settings.gridSpacing` | snap e grade |
| `nodes[]` | `id`, `x`, `y`, `z` (y = z = 0) |
| `elements[]` | `id`, `type` (`beam_eb`), `nodes` [inicial, final] |

Versão maior diferente é recusada. Campos desconhecidos na raiz, nos nós e nos
elementos são preservados ao regravar. Campos desconhecidos dentro de
`settings` também são mantidos. Um exemplo está em
`tests/integration/exemplo.viga`.
