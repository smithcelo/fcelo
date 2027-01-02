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

## Barras de aço, NBR 8800 (0.49.0)

Testes `SteelStrength.*` e `SteelCatalog.*` (`tests/unit/steel_test.cpp`). Fontes: [S1] UFMS, planilha para pilares de aço pela edição de 2024,
https://repositorio.ufms.br/retrieve/e3cda5af-bde1-4177-be62-a48f6882ac77/19218.pdf; [S2] UFU, planilhas para perfis laminados pela edição de 2024,
https://repositorio.ufu.br/handle/123456789/47194; [S3] tabela Gerdau de perfis W e HP,
https://fabricadoprojeto.com.br/en/tabelas-de-laminados-trefilados-e-itens-comerciais/tabela-de-perfil-w-h-hp; [S4] trabalhos de curso com exemplos de vigas.

| Exemplo | Fonte | Publicado | SIGMA | Diferença |
|---|---|---|---|---|
| Área, inércias e módulo plástico de 85 perfis W e HP | S3 | tabela | calculado das medidas | até 0,5% |
| W 150 × 37,1, A36, 3 m, travado em y: compressão (kN) | S1, S2 | 958,2 | 958,9 | +0,1% |
| W 150 × 37,1, A36, 3 m: compressão (kN) | S1, S2 | 786,5 | 787,2 | +0,1% |
| W 310 × 21, A36, 3 m: compressão (kN) | S1, S2 | 171,4 | 172,1 | +0,4% |
| W 610 × 82, A36: área efetiva (cm²) | S1, S2 | 96,87 | 96,94 | +0,1% |
| W 610 × 82, A36, 1 m: compressão (kN) | S1, S2 | 2.102,5 | 2.103,9 | +0,1% |
| HP 310 × 93, grau 50, 3,2 m: compressão (kN) | S4 | 3.248,8 | 3.249,7 | 0% |
| HP 310 × 93, grau 50: cortante (kN) | S4 | 747 | 747 | 0% |
| HP 310 × 93, grau 50: momento, mesa não compacta (kN·m) | S4 | 408,9 | 424,8 | +3,9% (4) |
| W 360 × 32,9, grau 50, travado: momento (kN·m) | S4 | 171,7 | 171,7 | 0% |
| W 360 × 32,9, grau 50: cortante (kN) | S4 | 380,9 | 380,9 | 0% |
| W 460 × 52, grau 50, travado: momento (kN·m) | S4 | 343,7 | 343,7 | 0% |
| VS 650 × 98, fy 300: Mpl (kN·m) | S4 | 951,6 | 951,6 | 0% |
| VS 650 × 98, fy 300: momento, mesa não compacta (kN·m) | S4 | 844,2 | 794,0 | −5,9% (5) |
| VS 650 × 98, fy 300: cortante (kN) | S4 | 691,6 | 714,8 | +3,4% (6) |

(4) Causa não identificada. O SIGMA interpola de Mpl (500,4 kN·m) a 0,7·fy·W (313,7 kN·m), com λ 11,76, λp 9,15 e λr 23,89, e a conta à mão dá os mesmos 424,8. O
valor publicado corresponderia a um λr perto de 18,8, que nenhuma expressão conhecida dá. É a única diferença contra a segurança.
(5) A fonte divide por kc onde a expressão multiplica (λr 43,6 em vez de 19,7). O SIGMA dá menos, a favor da segurança.
(6) kv = 5,34 na edição de 2024 e 5,0 na de 2008, que a fonte usa. Com 5,0, o SIGMA dá 691,7.

Uma série publicada com o CS 300 e mesas de várias espessuras foi refeita só em parte: com 12,5 e 8 mm os números são iguais; com 9,5 e 6,3 mm o SIGMA dá
4,1% a mais e 4,8% a menos. A fonte não informa todas as medidas usadas; a causa não foi confirmada.

## Ligações metálicas, NBR 8800 (0.50.0)

Testes `JointParts.*` (`tests/unit/joint_test.cpp`). Fontes: [L1] UTFPR, planilha para ligações parafusadas,
https://riut.utfpr.edu.br/jspui/bitstream/1/6239/1/automatizacaocalculoligacoesparafusadas.pdf; [L2] UFMG, trabalho de estruturas metálicas,
https://repositorio.ufmg.br/handle/1843/52976; [L3] UFMG, efeito de alavanca pelo texto da revisão de 2024, https://repositorio.ufmg.br/handle/1843/82007;
[L4] UFMG, bases de pilares, https://repositorio.ufmg.br/handle/1843/RAOA-BDALHM; [L5] UFMG, bases de pilares, https://repositorio.ufmg.br/handle/1843/30728.

| Exemplo | Fonte | Publicado | SIGMA | Diferença |
|---|---|---|---|---|
| A325 de 16 mm, dois planos de corte (kN) | L1 | 98,30 | 98,30 | 0% |
| A325 de 22 mm, dois planos de corte (kN) | L2 | 185,78 | 185,84 | 0% |
| A325 de 16 mm, tração com o desconto de 33% de 2008 (kN) | L1 | 61,74 | 61,74 | 0% |
| A325 de 22 mm, tração com o desconto de 33% de 2008 (kN) | L2 | 116,69 | 116,73 | 0% |
| Pressão do parafuso, alma de 6,1 mm (kN) | L1 | 46,08 | 46,09 | 0% |
| Pressão do parafuso, cantoneira de 6,35 mm (kN) | L2 | 59,3 | 59,27 | −0,1% |
| Pressão do parafuso, chapa de 11 mm (kN) | L2 | 98,92 | 98,76 | −0,2% |
| Parafuso mais carregado de um grupo excêntrico (kN) | L1 | 44,82 | 44,82 | 0% |
| Rasgamento de cantoneira (kN) | L2 | 109,19 | 109,19 | 0% |
| Tensão no metal da solda E70 (MPa) | L2 | 215,5 | 215,6 | 0% |
| Alavanca: β | L3 | 1,41 | 1,41 | 0% |
| Alavanca: chapa que a dispensa (mm) | L3 | 12,4 | 12,45 | +0,4% |
| Alavanca: espessura mínima (mm) | L3 | 9,54 | 9,46 | −0,8% (7) |
| Base com momento: excentricidade crítica (cm) | L4 | 19,84 | 19,84 | 0% |
| Base com momento: comprimento comprimido (cm) | L4 | 18,07 | 18,07 | 0% |
| Base com momento: tração nos chumbadores (kN) | L4 | 258,96 | 259,07 | 0% |
| Placa de 120 cm: excentricidade crítica (cm) | L5 | 58,73 | 58,77 | +0,1% |
| Placa de 120 cm: comprimento comprimido (cm) | L5 | 2,483 | 2,482 | 0% |

(7) Diferença do diâmetro do furo adotado.

Conferidos só por contas à mão ou por equilíbrio, sem exemplo publicado completo: ligação pela alma, chapa de topo no pilar, emenda e gusset (`JointDesign.*`).

## Vento em galpões, NBR 6123 (0.51.0)

Testes `ShedWind.*` (`tests/unit/shed_wind_test.cpp`). Fontes: [V1] UNESP, dissertação que reproduz as tabelas de paredes, telhados e pressão interna,
https://repositorio.unesp.br/bitstreams/13b0e2d9-9233-42e7-81c6-cba25c40442f/download; [V2] UFMG, galpão de 15 × 54 × 6 m com 10°,
https://repositorio.ufmg.br/bitstream/1843/RAOA-BD9HFG/1/espees___trabalho_final_de_curso___armando_f_f_oliveira.pdf; [V3] UFMG, edifício de 12 × 42 × 6,5 m com 20°,
https://repositorio.ufmg.br/bitstream/1843/BUOS-A3XMMN/1/trabalho_final_do_curso_trabalho_pr_tico_estrutura_final_atualizado_ernesto__final.pdf; [V4] UFU, galpão com 10°,
https://repositorio.ufu.br/bitstream/123456789/21838/1/CalculoEstruturalProjetoGalpaoMetalico.pdf.

| Exemplo | Fonte | Publicado | SIGMA |
|---|---|---|---|
| Telhado com 10°, h/b 0,4: barlavento e sotavento | V2, V4 | −1,2 e −0,4 | −1,2 e −0,4 |
| Telhado com 20°, h/b 0,54: barlavento e sotavento | V3 | −0,7 e −0,5 | −0,7 e −0,5 |
| Paredes, vento na face maior: frente e trás | V3 | +0,7 e −0,6 | +0,7 e −0,6 |
| Paredes, vento na face menor: frente e trás | V3 | +0,7 e −0,3 | +0,7 e −0,3 |
| Duas faces opostas permeáveis: cpi | V1, V3, V4 | +0,2 e −0,3 | +0,2 e −0,3 |
| Quatro faces permeáveis: cpi | V1, V2 | 0 e −0,3 | 0 e −0,3 |

A soma das cargas em cada caso é conferida com a conta à mão, e é a mesma por terças, por vigas ou por longarinas. Nenhum exemplo publicado achado traz as
reações de um galpão inteiro com todos os dados; os números da soma não têm essa conferência.

## Vigas mistas, NBR 8800 (0.52.0)

Testes `CompositeSection.*` (`tests/unit/composite_test.cpp`). Fontes: [M1] UFMG, viga VS 400 × 32 com laje de 75 mm sobre nervura de 75 mm, C20,
https://repositorio.ufmg.br/bitstream/1843/RAOA-BDALSU/1/flavio_fonseca___trabalho_final.pdf; [M2] UFMG, vigas soldadas de 350 e 600 mm,
https://repositorio.ufmg.br/bitstream/1843/RAOA-BDAHEM/1/tp_final_esp_rev0.pdf.

| Grandeza | Fonte | Publicado | SIGMA | Diferença |
|---|---|---|---|---|
| Viga de 400 mm: momento com interação completa (kN·m) | M1 | 417,86 | 418,16 | +0,1% |
| Viga de 400 mm: momento com 50% (kN·m) | M1 | 344,87 | 344,65 | −0,1% |
| Inércia transformada, rápida e com fluência (cm⁴) | M1 | 43204 e 33581 | 43232 e 33602 | +0,1% |
| Inércia efetiva a 50%, rápida e com fluência (cm⁴) | M1 | 33727 e 26923 | 33747 e 26937 | +0,1% |
| Módulo da mesa de baixo: completa, com fluência e a 50% (cm³) | M1 | 962, 890 e 839 | 963, 891 e 840 | +0,1% |
| Viga de 350 mm: momento, completa e mínima (kN·m) | M2 | 453,49 e 357,0 | 453,49 e 356,11 | 0 e −0,3% |
| Viga de 600 mm: momento, completa e mínima (kN·m) | M2 | 1148,33 e 1002,99 | 1148,33 e 1001,24 | 0 e −0,2% |
| Conector de 19 mm: em fôrma (Rp 0,75) e em laje maciça (kN) | M2 | 70,97 e 94,63 | 70,97 e 94,63 | 0% |
| Grau mínimo de interação, vãos de 8 e 9 m | M2 | 0,50 e 0,53 | 0,496 e 0,525 | arredondamento |

Conferidos só por contas à mão: as cargas de cada fase, as flechas (5ql⁴/384EI) e a armadura de costura (`CompositeBeam.*`). Os exemplos seguem a edição de
2008.

## Chapa dobrada, NBR 14762 (0.54.0)

D1 a D4 estão em `referencias.md`.

| O que | Fonte | Publicado | SIGMA | Diferença |
|---|---|---|---|---|
| Ue 300x85x25x2,00: área (cm²), Ix e Iy (cm⁴) | D1 | 10,14; 1339,09 e 93,89 | 10,14; 1335,75 e 93,97 | −0,2% e +0,1% |
| Ue 250x85x25x2,25: centro de gravidade e de cisalhamento (cm) | D4 | 2,432 e 6,062 | 2,432 e 6,051 | 0 e −0,2% |
| Placa apoiada, k na compressão e na flexão; borda livre | Timoshenko | 4,00; 23,9 e 0,425 | dentro de 1%; 1% e 2,5% | |
| Ue 300x85x25x2,00: forças críticas local (kN) e momento local (kN·m) | D1 | 48,12 e 23,13 | 47,7 e 22,6 | −1% e −2% |
| Ue 300x100x25x4,75: idem | D1 | 671,65 e 323,10 | 656 e 309 | −2% e −4% |
| Ue 300x85x25x3,00: Nex, Ney e Nexz (kN) | D1 | 364,02; 399,95 e 276,48 | 364,0; 399,9 e 276,7 | 0 a +0,1% |
| Idem: força resistente de cálculo (kN) | D1 | 136,59 a 137,89 | 135,31 | −1% a −2% |
| Idem: momento resistente em x (kN·m) | D1 | 25,23 a 28,50 | 27,15 | entre os dois |
| Idem: momento resistente em y (kN·m) | D1 | 4,64 a 4,73 | 4,37 | −6% a −8%, com a alma comprimida |
| Ue 90x40x9x0,80: momento da distorção (kN·m) | D2 | 0,770 | 0,76 | −1% |

A flambagem por distorção sai de 10% a 32% abaixo da de D1, que separa os modos; a curva completa, com tudo solto, dá menos. Fica do lado seguro. Cortante,
fator da telha e flecha: só contas à mão (`ColdFormed.*`).

## Perfil Z e suporte de terça (0.55.0)

Sem exemplo publicado com todos os dados. Conferidos com soluções fechadas (empenamento e inércias do Z de chapa fina, até 1%), com o equilíbrio do nó e à mão:
parafusos, furos, chapa, solda, esmagamento da alma e tombamento do Z (`PurlinJoint.*` e `ColdFormed.Zed*`).

## Tesouras de chapa dobrada (0.56.0)

T1 está em `referencias.md`. Valores em kip e kip·pol, com o módulo de elasticidade de T1.

| O que | Publicado | SIGMA | Diferença |
|---|---|---|---|
| U 9CS2.5x059: compressão, ondulação e distorção | 6,05 e 13,39 | 6,00 e 13,50 | −0,9% e +0,8% |
| Idem: flexão em x, ondulação e distorção | 84,55 e 107,56 | 85,17 e 97,26 | +0,7% e −9,6% |
| Cartola 3HU4.5x135: área (pol²) e ondulação na compressão | 1,74 e 229,88 | 1,749 e 230,5 | +0,5% e +0,3% |

O enrijecedor do 9CS2.5x059 não está na parte lida de T1: usei 0,773 pol, a medida usual dessa série. Na distorção da cartola em flexão, os valores saem maiores que os de T1 (até 21%), mas numa
faixa em que ela não reduz a resistência. O nó soldado, a solda em chapa fina e o tubo foram conferidos só com fórmulas fechadas e contas à mão (`TrussJoint.*` e `ColdFormed.Hat*`):
não achei exemplo publicado de nó com todos os dados.

A leitura nova da distorção muda pouco o que já existia: das 684 resistências à compressão do catálogo (Ue, Ze e U simples, de 0,5 a 5 m), 11 diminuem, no máximo 3,4%, em barras
curtas de alma alta. A flexão não muda.

## Montador, apoio de tesoura e flambagem do conjunto (0.57.0)

Sem exemplo publicado. Conferidos com soluções fechadas e à mão: pilar em balanço (a flambagem do conjunto dá π²EI/(2L)², até 1%, e a verificação da barra
passa a usar 2 L); força do vento no oitão e no telhado, igual à pressão vezes a área; chapa, chumbadores e concreto do apoio (`WholeBuckling.*`,
`TrussRoofWind.*`, `TrussSeat.*`).

## Já conferidos em versões anteriores

Sapata isolada, de divisa e associada, blocos de 2, 3 e 4 estacas, momentos de pilares de borda e de canto, seção circular, punção, vento, muro de
arrimo, reservatório e consolo: em `referencias.md` e nos testes com "Published" no nome.

## Sem exemplo publicado que sirva

- Abertura de fissura: o único trabalho achado tem tensões no aço acima do escoamento. Fica a conta à mão dos testes.
- Escada comum: conferida com as duas da creche (`referencias.md`) e por outro método, não com um exemplo de curso.
- Sapata corrida e radier sob vários pilares: só contra soluções fechadas.

## Espelhar e girar cópia (0.58.0)

A cópia tem de se comportar no cálculo como a imagem do original. Uma estrutura 3D sem simetria nenhuma (seções
retangular, W, T, U, L de abas diferentes e quadrada, giradas; rótula, mola, cargas locais, projetadas, excêntricas e
momentos em X, Y e Z) é copiada por nove movimentos: espelhos em X, Y, Z e em dois eixos inclinados, e giros de 90°, 37°,
25° e 140°. Em todos, os deslocamentos e as rotações dos nós da cópia são a imagem dos do original a menos de 1e-7 do
maior deslocamento (`Carry.MirroredAndTurnedCopiesDeflectAsTheImageOfTheOriginal`).

## Fabricação das tesouras (0.59.0)

Tesoura de 12 m, 0,60 m no apoio e 1,20 m no meio: banzo de cima √(6² + 0,6²) = 6,030 m mais a passagem no apoio, com corte a
90° − 5,71° na cumeeira; montante do meio de 1200 mm; 27 terças de 5000 − 10 = 4990 mm. Nas três formas e nos dois sentidos de
diagonal, nenhuma ponta fura a alma do banzo, e todas entram pelo menos 15 mm nele. Foi essa conferência que achou a diagonal que passava
5 mm da conta na cumeeira das tesouras Howe, corrigida também no desenho 3D. O plano de corte entrega exatamente as peças pedidas.

## Beiral, uma água e pilares de oitão (0.60.0)

Contas à mão em `tests/unit/roof_shapes_test.cpp`: a força para cima e a de lado nos quatro sentidos de um telhado de 12 × 15 m com uma água, com paredes de 4,60 e 5,80 m;
a de um telhado de duas águas com beirais de 0,80 e 0,60 m, por fora e por baixo, com os cantos; a faixa de parede de cada um dos três pilares de oitão (3 m, e 1,5 m nos cantos); a
mesma soma com e sem eles. O pico das bordas não muda a força nem o momento que chegam às tesouras, e nenhuma parcela de volta cai no meio da terça. Num galpão sem beiral e sem
terça cortada, as 268 cargas de vento são idênticas às da 0.59.0.

## Fechamento lateral e portão (0.61.0)

Contas à mão em `tests/unit/cladding_test.cpp`: longarinas em 0,77, 2,31 e 3,85 m levam 1,54 m de parede cada uma (a de cima, 0,92 m até o pé da tesoura); a soma no oitão é a
parede de 12 × 4 m; com e sem longarinas, a força total nos quatro sentidos é a mesma; com portão, os pilares dele recebem os 6 × 3,20 m e nada se perde. No suporte, a tração e o corte
nos chumbadores conferem com as forças das duas longarinas, e 1500 combinações de medidas ao acaso não quebram nenhuma regra. O pilar partido pelas longarinas tem o mesmo comprimento de
flambagem do inteiro.

## Galpão com pilares de aço (0.62.0)

Contas à mão em `tests/unit/steel_posts_test.cpp`. Chapa de topo com um banzo: a força se divide entre as duas fileiras pela distância do eixo do banzo a cada uma (com 30 mm do parafuso ao U,
`p = bf + 60 mm`), mais o cortante vezes meia altura do pilar e a chapa; faixa da alma do pilar e solda em volta do U. Com a diagonal, o corte nos parafusos é a soma das duas barras. Apoio sobre o pilar
de oitão: as forças que saem do nó são as que o pilar mostra na ponta. Terça na alma: momento com braço de 35 mm em dois parafusos a 100 mm.
Base com contravento: o corte nos chumbadores soma o pilar e o dobro da diagonal esticada, e nada da frouxa.
Quadro com X, 5 × 4 m, 20 kN no alto: diagonal esticada com 20 · √41/5 = 25,6 kN, pilar com 16 kN de compressão a mais.
Deslocamento do topo igual ao do cálculo só com o vento, no pior pilar, contra altura/300. Fabricação: banzo de 12 m menos duas meias alturas do pilar e duas chapas; pilares inteiros.

## Escora e beiral em pilares de aço (0.63.0)

Contas à mão em `tests/unit/steel_posts_test.cpp`. Escora: com 100, 200, 300 … kN em cada pilar e X no primeiro e no último vão, cada trecho leva 1% dos pilares que dependem dele até o X mais próximo
(5 kN no trecho que segura o segundo e o terceiro, zero no vão do meio). O comprimento de flambagem do eixo fraco cai à metade, o do tombamento não, e a soma do vento no galpão não muda.
Chapa de fora do pilar: momento de lado dividido pela distância entre as colunas de parafusos e momento no plano pela distância entre as fileiras, somados à tração do banzo.
A busca de medidas das ligações, agora mais rápida, foi comparada com a antiga nos cinco exemplos com ligações (794 ligações): arquivos idênticos.

## Trecho enterrado dos pilares (0.64.0)

Contas à mão em `tests/unit/buried_test.cpp`. Pilar de 4 m em balanço com 10 kN no topo: 40 kN·m no chão; com a base a 1 m e sapata de 50 cm, 45 kN·m no topo da sapata. A soma do vento no galpão é a mesma
com e sem o trecho enterrado. Cruzamento da escora: a força no parafuso é a soma das normais dos dois trechos, e a cantoneira de 50,8 × 4,8 mm resiste 1,2 · lf · t · fu / 1,35 no furo.

Viga baldrame medida em cinco galpões, com seção de 20 × 30 cm no nível do chão, em todos os lados e sob cada tesoura (m³ de concreto, sapatas + vigas):

| Galpão | Sem viga | Com viga |
|---|---|---|
| 10 × 15 m, aberto, pé rotulado | 10,8 | 10,1 + 5,1 |
| 10 × 15 m, aberto, pé engastado | 14,3 | 12,7 + 5,1 |
| 10 × 15 m, fechado, pé rotulado | 9,0 | 9,1 + 5,1 |
| 12 × 15 m, pilares de concreto | 17,7 | 12,5 + 4,7 |
| 12 × 30 m, 6,5 m de altura, pé engastado | 44,9 | 45,9 + 9,7 |

## Borda do concreto (0.67.0)

Contas em `tests/unit/edge_test.cpp`. Valores sem o coeficiente de segurança, em kip (4,448 kN).

| Caso | Fonte | Publicado | SIGMA | Diferença |
|---|---|---|---|---|
| Chumbador de 1/2", a 4" da borda, f'c de 3600 psi | Caltrans, BDM 5.51 | 3,57 | 3,59 | +0,6% |
| 5/8", a 4,5" | idem | 4,86 | 4,79 | −1,3% |
| 3/4", a 5" | idem | 6,00 | 5,93 | −1,2% |
| 7/8", a 6" | idem | 8,00 | 7,80 | −2,5% |
| 1", a 6,5" | idem | 9,00 | 8,79 | −2,3% |
| Barra de 32" em pedestal de 58", borda da frente | CivilBay | 46,31 | 46,58 | +0,6% |
| Mesma barra, borda do lado | idem | 27,82 | 27,49 | −1,2% |

A tabela da Caltrans tem só dois algarismos. Nos exemplos do programa, 15 ligações passavam sem esta conta e não passam com ela: 4 bases do galpão todo em aço (1,03 do que a borda resiste), 7 apoios do galpão
fechado (até 1,42) e 4 do exemplo de tesouras dobradas (1,34). Elas foram refeitas. Nos cinco galpões de referência, o peso do aço subiu de 0 a 0,8%.
