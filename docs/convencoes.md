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

## Três dimensões

- Na tela: X e Y formam a planta e Z é a cota. No arquivo e no código, `y` é a
  vertical e `z` (`Node::depth`) é a profundidade.
- Forças e reações positivas no sentido do eixo. Momentos e giros em X e Z pela
  regra da mão direita; em Y, anti-horário visto de frente (igual ao 2D).
- Eixos da barra: x do começo ao fim (para a direita; senão para o fundo; senão
  para cima), y na direção da altura da seção (para cima; no pilar, para −X),
  z = x × y. `roll` gira y e z em torno de x. Mz usa a inércia principal, My a
  lateral, T usa G·J com G = E / [2 (1 + ν)].
- Elemento de 12 graus de liberdade, análise linear. Liberar o momento em uma
  ponta libera as duas flexões; a torção fica livre só se as duas pontas
  estiverem liberadas.

## Cálculo

- Método da rigidez direta, pórtico plano de Euler-Bernoulli, graus `u`, `v` e `θ`
  por nó; elemento 6×6 (EA/L e flexão).
- Liberações e molas nas pontas (N, V, M) usam graus de liberdade próprios da
  ponta da barra.
- Cargas no vão (uniformes, trapezoidais, pontuais) viram forças nodais
  equivalentes. Na análise linear, N, V, M, rotação e deslocamentos são
  polinômios exatos por trecho (até grau 5 na flecha), sem subdividir elementos.
- Nas demais análises cada barra é subdividida (16 trechos; menos em estruturas
  com mais de 20 barras, no mínimo 2) e os diagramas são ajustados por trecho.
- Segunda ordem: (K + Kg(N)) d = f, repetido até a força normal N se estabilizar.
- Flambagem: (K + λ·Kg) φ = 0 com o N da análise linear. Comprimento de
  flambagem de cada barra: π·√(EI / (λ·N)).
- Grandes deslocamentos: formulação corrotacional, incrementos de carga com
  Newton-Raphson e matriz tangente consistente.
- Imperfeições deslocam os nós antes do cálculo; o desaprumo φ move cada ponto
  de φ·(y − y da base) para a direita.
- Pavimentos: níveis em que há vigas; o deslocamento é a média dos nós do nível.
- Mecanismos são detectados pela geometria (núcleo das restrições de corpo
  rígido). Componentes sem trava em X e com força horizontal resultante nula
  recebem uma restrição virtual, com aviso.
- Carga excêntrica: força mais o momento de transporte.
