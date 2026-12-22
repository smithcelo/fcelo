# Unidades e convenções

## Unidades

| Grandeza | No cálculo | Na tela |
|---|---|---|
| Comprimento | m | m (medidas de seção: mm, cm ou m) |
| Força | N | kN |
| Momento | N·m | kN·m |
| Carga distribuída | N/m | kN/m |
| Módulo de elasticidade (tensão) | Pa | GPa, MPa ou kPa |
| Área e inércia | m², m⁴ | mm², cm², m² e mm⁴, cm⁴, m⁴ |
| Rigidez à flexão EI | N·m² | kN·m² |
| Deslocamento e rotação | m, rad | mm, mrad |

Os fatores de conversão ficam só em `src/core/units/Number.h`.

## Sinais

- Deslocamento, força e carga distribuída: positivos para +Y (cima).
- Rotação e momento aplicado ou de reação: positivos no sentido anti-horário.
- Cortante positivo: resultante à esquerda da seção aponta para cima.
- Momento fletor positivo: traciona as fibras inferiores.
- dV/dx = q e dM/dx = V. Um momento aplicado anti-horário M0 faz o diagrama saltar −M0.
- DEC: positivo acima da viga. DMF: desenhado no lado tracionado (positivo para baixo).

## Cálculo

- Método da rigidez direta, Euler-Bernoulli, graus `v` e `θ` por nó; rótula interna tem duas
  rotações e um só `v`.
- Cargas no vão viram forças nodais equivalentes (funções de forma de Hermite). Cortante e
  momento saem do equilíbrio das forças nas extremidades, sem subdividir elementos.
- Mecanismos são detectados pela geometria: cada trecho sem rótula é um corpo rígido
  `v = c0 + c1·x`; se apoios e rótulas não anulam todos os movimentos, não há resultado.
- A trava em X é guardada, mas não há grau de liberdade axial nesta versão.
