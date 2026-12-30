# Conferência com exemplos publicados

Exemplos resolvidos por outros, lado a lado com o SIGMA. Os números do programa saem dos testes `Published.*`
(`tests/unit/published_test.cpp`), que rodam em toda compilação: se uma mudança afastar um resultado daqui, o teste reprova.
Nada foi ajustado para bater. As fontes citam edições diferentes da NBR 6118 (2003 a 2023); nas contas abaixo elas não mudaram.

Fontes: [B1] Bastos, UNESP, Flexão normal simples, http://wwwp.feb.unesp.br/pbastos/concreto1/FlexaoSimples.pdf;
[B2] Bastos, Lajes de concreto, 2015 (cópia da PUC Goiás), https://professor.pucgoias.edu.br/SiteDocente/admin/arquivosUpload/3922/material/Paulo%20Bastos_Lajes%20de%20Concreto_2015.pdf;
[B3] Bastos, Torção em vigas, 2024, https://wwwp.feb.unesp.br/pbastos/concreto2/Torcao.pdf;
[B4] Bastos, Pilares, https://wwwp.feb.unesp.br/pbastos/concreto2/Pilares.pdf.

## Vigas, flexão (área de aço em cm²)

| Exemplo | Fonte | Publicado | SIGMA | Diferença |
|---|---|---|---|---|
| 20 × 50, C20, Md 140 kN·m | B1 | 8,10 | 8,10 | 0% |
| 20 × 60, C25, Md 176 kN·m | B1 | 8,24 | 8,15 | −1,1% |
| 22 × 60, C25, Md 210 kN·m | B1 | 9,95 | 9,96 | 0% |
| 20 × 50 com 8 cm²: momento que resiste (kN·m) | B1 | 96,5 | 96,5 | 0% |
| Dupla, 20 × 50: tração | B1 | 13,41 | 13,41 | 0% |
| Dupla, 20 × 50: compressão | B1 | 2,10 | 2,10 | 0% |
| Dupla, 14 × 60: tração | B1 | 13,17 | 13,22 | +0,4% |
| Dupla, 14 × 60: compressão | B1 | 2,03 | 1,82 | −10% (1) |
| T, linha neutra na mesa | B1 | 11,23 | 11,24 | 0% |
| T, linha neutra na alma | B1 | 12,20 | 12,24 | +0,3% |
| Nervura 10 × 29 | B1 | 1,64 | 1,66 | +1,3% |
| T de 2,00 m: momento que resiste (kN·m) | B1 | 604,3 | 608,4 | +0,7% |
| T de 1,20 m: momento que resiste (kN·m) | B1 | 278,8 | 277,3 | −0,5% |
| Balanço 20 × 50 | B3 | 3,55 | 3,61 | +1,6% |
| 35 × 50 | B3 | 7,03 | 6,89 | −2,0% |
| 19 × 40, apoio | B3 | 2,89 | 2,92 | +1,1% |
| 19 × 60, apoio P2, vão e apoio P6 | B3 | 6,63; 5,71; 7,83 | 6,50; 5,80; 7,80 | −1,9%; +1,5%; −0,4% |

As diferenças de até 2% vêm das tabelas K da fonte, com dois algarismos. Onde a fonte faz a conta pela fórmula, o número é o mesmo.

(1) A fonte usa Kc = 1,9 onde a fórmula dá 1,86. Isso baixa o momento que o concreto leva de 219,4 para 214,9 kN·m, e a sobra vai toda para o
aço comprimido. No exemplo anterior a fonte faz as duas contas: 2,10 pela fórmula e 1,96 pela tabela.

## Vigas, cortante, torção e ancoragem

| Exemplo | Fonte | Publicado | SIGMA |
|---|---|---|---|
| VRd2, 19 × 40 C30 e 19 × 60 C35 (kN) | B3 | 348,8 e 617,1 | 348,3 e 617,7 |
| Vc (kN) | B3 | 59,5 e 102,1 | 59,4 e 102,5 |
| Força que o estribo mínimo resiste (kN) | B3 | 90,3 e 156,4 | 90,4 e 155,9 |
| Estribo mínimo, 19 × 60 (cm²/m) | B3 | 2,44 | 2,44 |
| Estribo mínimo, 19 × 40 (cm²/m) | B3 | 1,95 | 2,20 (2) |
| Torção, 19 × 40: Ae (cm²) e TRd2 (kN·cm) | B3 | 356,3 e 2150 | 356,3 e 2164 |
| Torção, 19 × 40: estribo (cm²/m) | B3 | 4,63 | 4,63 |
| Ancoragem básica do φ12,5 em cima, C25 (cm) | B3 | 67 | 67,3 |

(2) A fonte se contradiz: 1,95 é o mínimo do C25, e a viga é de C30. Os 90,3 kN dela só saem com 2,20.

## Pilares, 50 × 20, C30 (área de aço em cm²)

| Exemplo | Md (kN·m) | Publicado | SIGMA | Diferença em ω |
|---|---|---|---|---|
| 1, curvatura | 53,2 | 10,84 | 9,84 | −0,02 |
| 1, rigidez | 44,5 | 6,40 | 5,58 | −0,02 |
| 2, curvatura | 99,4 | 31,03 | 31,94 | +0,02 |
| 2, rigidez | 91,8 | 27,09 | 28,47 | +0,03 |
| 3, curvatura | 68,4 | 29,56 | 28,50 | −0,02 |
| 3, rigidez | 62,4 | 27,09 | 25,80 | −0,03 |

Fonte B4. O aço de lá é lido em ábaco, entrando com ν e μ arredondados: 0,01 em ω já vale 0,5 cm². As diferenças vão para os dois lados. O primeiro
exemplo foi conferido também pelo equilíbrio à mão, no próprio teste.

## Lajes maciças, momentos e flecha (coeficientes, em % de p·ℓx²; flecha em % de p·ℓx⁴ / 12EI)

Fonte B2, pavimento de dez lajes. A terceira solução é nossa, por diferenças finitas, com outro método e outro programa.

| Laje | | Mx | My | M'x | M'y | Flecha |
|---|---|---|---|---|---|---|
| L2 (dois lados engastados, 1,03) | tabela | 2,94 | 2,68 | 7,43 | 7,18 | 2,72 |
| | SIGMA | 3,24 | 3,09 | 7,19 | 7,05 | 2,71 |
| | diferenças finitas | 3,24 | 3,06 | 7,26 | 7,09 | 2,71 |
| L5 (quatro engastados, 1,00) | tabela | 2,02 | 2,02 | 5,15 | 5,15 | 1,49 |
| | SIGMA | 2,15 | 2,15 | 5,09 | 5,09 | 1,47 |
| | diferenças finitas | 2,11 | 2,11 | 5,13 | 5,13 | 1,46 |
| L7 (três engastados, 1,26) | tabela | 3,23 | 2,64 | 8,81 | 7,36 | 3,00 |
| | SIGMA | 3,64 | 2,89 | 7,76 | 7,26 | 3,09 |
| | diferenças finitas | 3,61 | 2,86 | 7,79 | 7,30 | 3,07 |

- No vão, o SIGMA dá de 6% a 18% mais que a tabela. A tabela traz o momento perto do centro; o maior fica fora dele. As duas soluções numéricas concordam.
- O M'x da L7 (8,81) foge das duas soluções numéricas (7,76 e 7,79). As outras lajes concordam com a tabela em 3,5%: parece erro de leitura naquela linha.
- As demais lajes (L3, L8 e L10) estão no teste.
- O pavimento inteiro no SIGMA dá outros números: ele calcula as lajes juntas, com a continuidade real, e não cada uma engastada.

## Lajes, armadura, cortante e flecha

| Exemplo | Fonte | Publicado | SIGMA |
|---|---|---|---|
| L2 e L3 sobre o apoio (cm²/m) | B2 | 5,07 e 5,30 | 5,02 e 5,22 |
| Marquise em balanço (cm²/m) | B3 | 2,34 | 2,33 |
| Laje nervurada, por nervura, em X e em Y (cm²) | B2 | 1,06 e 0,83 | 1,03 e 0,84 |
| Cortante sem estribos, L1 e L4 (kN/m) | B2 | 58,9 e 42,7 | 58,9 e 42,7 |
| Balanço fissurado: linha neutra (cm) e inércia (cm⁴) | B2 | 2,46 e 2169 | 2,46 e 2169 |
| Rigidez equivalente de Branson (kN·cm²) | B2 | 12.365.173 | 12.365.173 |
| Flecha final / imediata | B2 | 2,34 | 2,32 |

## Já conferidos em versões anteriores

Sapata isolada, de divisa e associada, blocos de 2, 3 e 4 estacas, momentos de pilares de borda e de canto, seção circular, punção, vento, muro de
arrimo, reservatório e consolo: em `referencias.md` e nos testes com "Published" no nome.

## Sem exemplo publicado que sirva

- Abertura de fissura: o único trabalho achado tem tensões no aço acima do escoamento. Fica a conta à mão dos testes.
- Escada comum: conferida com as duas da creche (`referencias.md`) e por outro método, não com um exemplo de curso.
- Sapata corrida e radier sob vários pilares: só contra soluções fechadas.
