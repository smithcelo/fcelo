# Relatório de validação

Gerado pelos testes automatizados. Cada valor obtido é o calculado pelo programa nesta execução.

## Grandes deslocamentos: balanço com força na ponta, P·L²/EI = 1 (L = 10 m)

Modelo: `cantilever_large_displacement.viga`

- Geometria: nós em x = 0; 10 m
- Material: Aço (exemplo) (E = 200 GPa)
- Seção: Retangular 20x40 cm (exemplo) (I = 106666,6667 cm⁴)
- Apoios (travas): N1 (X, Y, rotação)
- Cargas: -2133,333333 kN em 10 m; (positivo: para cima ou anti-horário)
- Fórmulas: Elástica exata (Mattiasson, 1981): flecha = 0,30172·L; encurtamento = 0,05643·L
- Tolerância relativa: 0.003

| Grandeza | Esperado | Obtido | Unidade | Situação |
|---|---|---|---|---|
| Deslocamento vertical em N2 | -3017,2 | -3017,771499 | mm | confere |
| Deslocamento horizontal em N2 | -564,3 | -563,6368567 | mm | confere |

## Balanço com força na ponta (P = 20 kN, L = 3 m)

Modelo: `cantilever_point_load.viga`

- Geometria: nós em x = 0; 3 m
- Material: Aço (exemplo) (E = 200 GPa)
- Seção: Retangular 20x40 cm (exemplo) (I = 106666,6667 cm⁴)
- Apoios (travas): N1 (X, Y, rotação)
- Cargas: -20 kN em 3 m; (positivo: para cima ou anti-horário)
- Fórmulas: R = P; M = PL; f = PL³/3EI
- Tolerância relativa: 1e-06

| Grandeza | Esperado | Obtido | Unidade | Situação |
|---|---|---|---|---|
| Reação (força) em N1 | 20 | 20 | kN | confere |
| Reação (momento) em N1 | 60 | 60 | kN·m | confere |
| Momento (x = 0 m) | -60 | -60 | kN·m | confere |
| Deslocamento vertical em N2 | -0,84375 | -0,84375 | mm | confere |

## Balanço com carga uniforme (q = 5 kN/m, L = 4 m)

Modelo: `cantilever_uniform_load.viga`

- Geometria: nós em x = 0; 4 m
- Material: Aço (exemplo) (E = 200 GPa)
- Seção: Retangular 20x40 cm (exemplo) (I = 106666,6667 cm⁴)
- Apoios (travas): N1 (X, Y, rotação)
- Cargas: -5 kN/m de 0 a 4 m; (positivo: para cima ou anti-horário)
- Fórmulas: R = qL; M = qL²/2; f = qL⁴/8EI
- Tolerância relativa: 1e-06

| Grandeza | Esperado | Obtido | Unidade | Situação |
|---|---|---|---|---|
| Reação (força) em N1 | 20 | 20 | kN | confere |
| Reação (momento) em N1 | 40 | 40 | kN·m | confere |
| Momento mínimo | -40 | -40 | kN·m | confere |
| Momento (x = 2 m) | -10 | -10 | kN·m | confere |
| Deslocamento vertical em N2 | -0,75 | -0,75 | mm | confere |

## Flambagem de pilar em balanço (L = 4 m, P = 1000 kN)

Modelo: `column_buckling.viga`

- Geometria: nós em (x | y) = 0 | 0; 0 | 4 m
- Material: Aço (exemplo) (E = 200 GPa)
- Seção: Retangular 20x40 cm (exemplo) (I = 106666,6667 cm⁴)
- Apoios (travas): N1 (X, Y, rotação)
- Cargas: -1000 kN em (0 | 4) m; (positivo: para cima, para a direita ou anti-horário)
- Fórmulas: λ = π²·EI / (4·L²·P)
- Tolerância relativa: 0.0001

| Grandeza | Esperado | Obtido | Unidade | Situação |
|---|---|---|---|---|
| Fator crítico λ | 32,898681 | 32,89868558 | — | confere |

## Segunda ordem em pilar em balanço (L = 6 m, P = 7000 kN, H = 50 kN)

Modelo: `column_p_delta.viga`

- Geometria: nós em (x | y) = 0 | 0; 0 | 6 m
- Material: Aço (exemplo) (E = 200 GPa)
- Seção: Retangular 20x40 cm (exemplo) (I = 106666,6667 cm⁴)
- Apoios (travas): N1 (X, Y, rotação)
- Cargas: -7000 kN em (0 | 6) m; 50 kN em (0 | 6) m, horizontal; (positivo: para cima, para a direita ou anti-horário)
- Fórmulas: δ = H/(P·k)·(tan kL − kL); M = H·tan(kL)/k; k = √(P/EI)
- Tolerância relativa: 0.001

| Grandeza | Esperado | Obtido | Unidade | Situação |
|---|---|---|---|---|
| Deslocamento horizontal em N2 | 32,16159 | 32,16158595 | mm | confere |
| Reação (momento) em N1 | 525,1311 | 525,1311016 | kN·m | confere |
| Reação (força) em N1 | 7000 | 7000 | kN | confere |

## Engaste, rótula a 2 m e apoio móvel a 6 m (q = 10 kN/m)

Modelo: `internal_hinge.viga`

- Geometria: nós em x = 0; 2; 6 m
- Material: Aço (exemplo) (E = 200 GPa)
- Seção: Retangular 20x40 cm (exemplo) (I = 106666,6667 cm⁴)
- Apoios (travas): N1 (X, Y, rotação) N3 (Y); rótula em N2
- Cargas: -10 kN/m de 0 a 6 m; (positivo: para cima ou anti-horário)
- Fórmulas: Trecho após a rótula biapoiado; o restante em balanço
- Tolerância relativa: 1e-06

| Grandeza | Esperado | Obtido | Unidade | Situação |
|---|---|---|---|---|
| Reação (força) em N1 | 40 | 40 | kN | confere |
| Reação (momento) em N1 | 60 | 60 | kN·m | confere |
| Reação (força) em N3 | 20 | 20 | kN | confere |
| Momento (x = 0 m) | -60 | -60 | kN·m | confere |
| Momento (x = 2 m) | 0 | 0 | kN·m | confere |
| Momento máximo | 20 | 20 | kN·m | confere |

## Dois vãos iguais com carga uniforme (q = 12 kN/m, L = 5 m)

Modelo: `multi_element_beam.viga`

- Geometria: nós em x = 0; 5; 10 m
- Material: Aço (exemplo) (E = 200 GPa)
- Seção: Retangular 20x40 cm (exemplo) (I = 106666,6667 cm⁴)
- Apoios (travas): N1 (X, Y) N2 (Y) N3 (Y)
- Cargas: -12 kN/m de 0 a 10 m; (positivo: para cima ou anti-horário)
- Fórmulas: 3qL/8, 5qL/4, 3qL/8; −qL²/8; 9qL²/128
- Tolerância relativa: 1e-06

| Grandeza | Esperado | Obtido | Unidade | Situação |
|---|---|---|---|---|
| Reação (força) em N1 | 22,5 | 22,5 | kN | confere |
| Reação (força) em N2 | 75 | 75 | kN | confere |
| Reação (força) em N3 | 22,5 | 22,5 | kN | confere |
| Momento mínimo | -37,5 | -37,5 | kN·m | confere |
| Momento máximo | 21,09375 | 21,09375 | kN·m | confere |

## Viga biapoiada com força no meio (P = 12 kN, L = 6 m)

Modelo: `simply_supported_point_load.viga`

- Geometria: nós em x = 0; 3; 6 m
- Material: Aço (exemplo) (E = 200 GPa)
- Seção: Retangular 20x40 cm (exemplo) (I = 106666,6667 cm⁴)
- Apoios (travas): N1 (X, Y) N3 (Y)
- Cargas: -12 kN em 3 m; (positivo: para cima ou anti-horário)
- Fórmulas: R = P/2; M = PL/4; f = PL³/48EI
- Tolerância relativa: 1e-06

| Grandeza | Esperado | Obtido | Unidade | Situação |
|---|---|---|---|---|
| Reação (força) em N1 | 6 | 6 | kN | confere |
| Reação (força) em N3 | 6 | 6 | kN | confere |
| Momento máximo | 18 | 18 | kN·m | confere |
| Cortante máximo | 6 | 6 | kN | confere |
| Cortante mínimo | -6 | -6 | kN | confere |
| Deslocamento vertical em N2 | -0,253125 | -0,253125 | mm | confere |

## Viga biapoiada com carga uniforme (q = 10 kN/m, L = 8 m)

Modelo: `simply_supported_uniform_load.viga`

- Geometria: nós em x = 0; 4; 8 m
- Material: Aço (exemplo) (E = 200 GPa)
- Seção: Retangular 20x40 cm (exemplo) (I = 106666,6667 cm⁴)
- Apoios (travas): N1 (X, Y) N3 (Y)
- Cargas: -10 kN/m de 0 a 8 m; (positivo: para cima ou anti-horário)
- Fórmulas: R = qL/2; M = qL²/8; f = 5qL⁴/384EI
- Tolerância relativa: 1e-06

| Grandeza | Esperado | Obtido | Unidade | Situação |
|---|---|---|---|---|
| Reação (força) em N1 | 40 | 40 | kN | confere |
| Reação (força) em N3 | 40 | 40 | kN | confere |
| Momento máximo | 80 | 80 | kN·m | confere |
| Momento (x = 2 m) | 60 | 60 | kN·m | confere |
| Deslocamento vertical em N2 | -2,5 | -2,5 | mm | confere |

## Comparações externas

Feitas à mão pelo usuário e registradas na auditoria (VAL-001).
