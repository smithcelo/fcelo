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

- Eixos globais: +X para a direita, +Y para cima. Eixo local x da barra vai do
  primeiro ao segundo nó (orientado para a direita ou, se vertical, para cima);
  local y fica 90° no sentido anti-horário.
- Rotação e momento aplicado ou de reação: positivos no sentido anti-horário.
- Normal positivo: tração. dN/ds = −p (carga axial distribuída p).
- Cortante positivo: resultante à esquerda da seção aponta para +y local.
- Momento fletor positivo: traciona a fibra do lado −y local (inferior em vigas).
- dV/ds = q e dM/ds = V. Um momento aplicado anti-horário M0 faz o diagrama saltar −M0.
- DEC, DEN e rotações: positivos do lado +y local. DMF: no lado tracionado.

## Cálculo

- Método da rigidez direta, pórtico plano de Euler-Bernoulli, graus `u`, `v` e `θ`
  por nó; elemento 6×6 (EA/L e flexão).
- Liberações nas pontas (N, V, M) saem por condensação estática; os graus
  condensados são recuperados depois.
- Cargas no vão (uniformes, trapezoidais, pontuais) viram forças nodais
  equivalentes; N, V, M, rotação e deslocamentos são polinômios exatos por trecho
  (até grau 5 na flecha), sem subdividir elementos. Os extremos saem das raízes.
- Mecanismos são detectados pela geometria (núcleo das restrições de corpo
  rígido). Componentes sem trava em X e com força horizontal resultante nula
  recebem uma restrição virtual, com aviso.
- Carga excêntrica: força mais o momento de transporte.
