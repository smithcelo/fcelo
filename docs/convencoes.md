# Unidades e convenções

Ainda não há cálculo implementado. Estas são as regras que o código seguirá.

- Cálculo interno: m, N, N·m, Pa, m², m⁴. Conversão só na entrada e na tela.
- Deslocamento, força e carga distribuída: positivos para +Y (cima).
- Rotação e momento aplicado ou de reação: positivos no sentido anti-horário.
- Cortante positivo: resultante à esquerda da seção aponta para cima.
- Momento fletor positivo: traciona as fibras inferiores.
- dV/dx = q e dM/dx = V.
- DMF desenhado no lado tracionado (positivo para baixo).

## Cálculo (0.6.0)

- Método da rigidez direta, Euler-Bernoulli, graus `v` e `θ` por nó; rótula interna tem duas
  rotações e um só `v`.
- Cargas no vão viram forças nodais equivalentes (funções de forma de Hermite). Cortante e
  momento saem do equilíbrio das forças nas extremidades, sem subdividir elementos.
- Mecanismos são detectados pela geometria: cada trecho sem rótula é um corpo rígido
  `v = c0 + c1·x`; se apoios e rótulas não anulam todos os movimentos, não há resultado.
