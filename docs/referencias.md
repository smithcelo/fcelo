# Projetos de referência

Projetos reais, públicos, para comparar com o SIGMA. Só os links: os arquivos não
são copiados para este repositório.

## Creche padrão CEI 10 salas (Prefeitura de São Paulo, 2019)

- Página com todas as pranchas (formas, armação de vigas, pilares, lajes e escada,
  fundações): https://prefeitura.sp.gov.br/web/obras/w/empreendimentos/324097
- Memorial de cálculo da estrutura:
  https://drive.prefeitura.sp.gov.br/cidade/secretarias/upload/obras/STR_MC_CEI10S_R00.pdf
- Calculado no TQS V18. Concreto C30, vento V0 = 45 m/s, γz máximo 1,10.
- Escadas (pranchas S-29 e S-30), usadas nos testes da 0.28.0 com cargas adotadas (a
  prancha não as traz: revestimento 1 e sobrecarga 3 kN/m²):
  - Escada 1, em L: 295 × 301, h = 22; φ10 c/15 no 1º lance, φ16 c/12,5 no 2º, que vai à
    viga do patamar. O SIGMA pede h de 22 cm, 5,1 e 9,2 cm²/m (projeto: 5,2 e 16,1).
  - Escada 2, em L: largura 127, h = 15; φ12,5 c/10 no 1º lance, que vai à viga do
    patamar, e φ10 c/10 no 2º. O SIGMA pede h de 14 cm, 5,8 e 5,0 cm²/m (projeto: 12,3 e
    7,9).
- Comparação feita na 0.28.1 (24/12/2026), com as paredes medidas nas plantas e cortes
  (platibanda 1,50 m; brinquedoteca 0,86 m acima da laje) e vento equivalente ao do projeto:
  - Pilares, soma na base sem vento: projeto 2.083 tf, SIGMA 2.036 tf.
  - Vigas, 213 valores: 127 a até 20% do projeto. Mediana SIGMA/projeto: M+ 1,08; M− 1,04;
    V 0,94 (cortante no eixo do apoio, como o memorial).
  - Momentos do SIGMA contra a armadura original, 300 seções: 225 atendem, 18 passam até 15%
    e 57 passam mais de 15% (47 delas em apoios).
  - Hipóteses adotadas: parede de 3,4 kN/m² (o bloco não está especificado); lajes com borda
    livre ou recorte calculadas fora do SIGMA. Baldrames e fundação ficaram de fora.
  - Testadas e descartadas como causa das diferenças: torção reduzida e pontas semirrígidas.
- Detalhamento no SIGMA com os esforços dele (24/12/2026), comparado com o aço das pranchas:
  - Torção inteira: 16 vigas esmagam a biela. Com a torção reduzida (0,01), 62 de 64 vigas passam
    em resistência, com 12% menos aço que o projeto (8.109 contra 9.220 kg; faltam cerca de
    100 kg de emendas, que o SIGMA não conta).
  - Esforços do projeto contra a resistência nova: cabem em 377 de 401 seções de viga.
  - Pilares: com ligação rígida, 8 não passam e o resto leva 32% mais aço; com as pontas das vigas
    semirrígidas, 3 não passam (P11, P16 e P18) e o resto fica 3% acima.
  - Conferência da flexo-compressão: os esforços do projeto cabem na armadura do projeto em 74 de
    75 trechos, pelo cálculo do SIGMA.
- Lajes por malha (24/12/2026): a V309 (19 × 75, 8 m) tinha momento muito maior que o do projeto.
  A causa é o método das cargas: nas charneiras a viga recebe a área dela sem ceder.

  | V309, valores de cálculo | Projeto | Charneiras | Malha |
  |---|---|---|---|
  | Momento positivo (tf·m) | 39,2 | 60,8 a 72,1 | 35,7 a 43,0 |
  | Cortante (tf) | 37,4 | 41,9 a 45,7 | 40,7 a 43,1 |

  As faixas são com ligações rígidas e com pontas das vigas semirrígidas. O aço das vigas do prédio cai
  4%; o das lajes sobe, porque a malha põe armadura de borda e as lajes recebem o que as vigas largam.
- Pilares na 0.33.0 (24/12/2026), com a regra do meio do pilar corrigida e a flexão oblíqua
  integrada pelo diagrama parábola-retângulo (vigas semirrígidas, 75 trechos): o aço longitudinal
  passa de 12% acima do projeto para 6% abaixo; atendem 30 de 32 pilares (antes 29). Os esforços do
  projeto cabem na armadura do SIGMA em 61 trechos, até 15% além em 5 e mais que isso em 9: nesses,
  o pórtico do SIGMA dá menos momento que o do projeto.
- O memorial modela o poço do elevador só com vigas.
- Ordem combinada: cargas nos pilares, esforços, deslocamentos e, por último, armadura.

## Outros projetos padrão da mesma Prefeitura

- Lista: https://prefeitura.sp.gov.br/web/obras/w/empreendimentos/256753
- EMEF 17 salas: https://prefeitura.sp.gov.br/web/obras/w/empreendimentos/324134
- Memorial da EMEI 9 salas:
  https://drive.prefeitura.sp.gov.br/cidade/secretarias/upload/obras/Memorial%20Descritivo%20Estrutura.pdf
- Memorial da CEI 8 salas:
  https://drive.prefeitura.sp.gov.br/cidade/secretarias/upload/obras/STR_MC_CEI8S_R00.pdf

## Lajes treliçadas

- Treliças (altura, fios e peso): catálogo de telas e treliças da ArcelorMittal,
  https://bolivia.arcelormittal.com/documents/Mallas_Electrosoldadas_Bolivia_WEB.pdf
- Tela da capa (0,6 cm²/m e 3 barras por metro, CA-50 e CA-60), tabela da NBR 14859-1 citada em
  https://repositorio.ifs.edu.br/biblioteca/bitstream/123456789/1683/1/TCC%20Maur%c3%adcio%20Raimundo.pdf
- Momento de 15% do biapoiado sobre os apoios (EN 15037-1) e travamento a cada 2 m, citados em
  Cunha (2012), https://producaocientifica.eesc.usp.br/producao/2012ME_MateusOrtigosaCunha.pdf

## Regras de pilares (0.33.0)

O texto da NBR 6118 é vendido pela ABNT. As regras foram conferidas nestes materiais, que a
citam; onde eles divergem, ficou a leitura mais segura. Confira na norma antes de usar.

- Bastos, UNESP, Pilares de concreto armado (cita a edição de 2023):
  https://wwwp.feb.unesp.br/pbastos/concreto2/Pilares.pdf. Seção intermediária com αb·M1d,A (ou o
  mínimo) + M2d; exemplos de borda 3 e de canto 1 e 3 nos testes. Bastos soma os mínimos das duas
  direções no mesmo caso; o SIGMA usa uma direção por vez e a envoltória mínima elíptica.
- Fernandes et al., UFU, pilares circulares:
  https://seer.ufu.br/index.php/rbengcivil/article/download/56302/31252/256866. Dois exemplos nos
  testes: 13,5 cm² (fontes de lá: 13,55 a 14,52) e 11,0 cm² (11,06 a 13,21).
- Monografia da UFRN, pilares-parede:
  https://repositorio.ufrn.br/server/api/core/bitstreams/8acf93d2-3d85-461f-b590-78d6c5fc6b32/content.
  Forças das faixas da parede 25 × 180 nos testes. Lá αb = 0,6 com momentos abaixo do mínimo; aqui
  αb = 1, e entra a 2ª ordem da faixa.
- De memória, sem fonte conferida: mínimo de 6 barras em seção circular e dispensa de ganchos com
  estribo circular (18.4.2.2 e 18.2.4).

## Fundações (0.34.0)

- Bastos, UNESP, Blocos de fundação: https://wwwp.feb.unesp.br/pbastos/concreto3/Blocos.pdf.
  Exemplos 1 (duas estacas), 2 (três) e 3 (quatro) nos testes: armadura, ângulo, limites de altura
  e tensões das bielas a menos de 1%. Junto ao pilar, o texto usa a carga sem o peso do bloco; o
  SIGMA usa a da estaca mais carregada em todas. O caso de cinco estacas não tem exemplo lá: só as
  fórmulas. Em uma estaca, 25% da carga (o texto desconta a largura do pilar).
- Bastos, UNESP, Sapatas de fundação: https://wwwp.feb.unesp.br/pbastos/concreto3/Sapatas.pdf.
  - Exemplo 8, divisa com viga de equilíbrio: R1 de 628,6 kN e alívio de 78,6 kN iguais. O momento
    máximo da viga fica 6% abaixo, porque o texto não desconta a folga de 2,5 cm até a divisa.
  - Exemplo 9, associada: posição da resultante igual; momentos da viga a 2% (−1.646 kN·m) e 3%
    (+708 kN·m).
- A viga de rigidez e a de equilíbrio são calculadas como barras, apoiadas nos pilares e
  empurradas pelo solo, com a tensão em plano.

## Otimização do prédio (0.35.0)

- Método: ponto fixo (dimensiona todas as seções com os esforços atuais, escolhe as mais baratas,
  recalcula o prédio e repete), de mais de um ponto de partida, seguido de trocas uma a uma e em
  dupla (viga e seus pilares), cada uma com o prédio inteiro recalculado. Uma seção só deixa de
  ser dimensionada quando concreto, fôrma e aço mínimo já custam mais que a melhor da peça: não
  se perde solução. Não é prova de mínimo global.
- Conferência por força bruta, com um programa à parte que testa todas as combinações de altura:
  25 pórticos de um vão sorteados (vãos de 3 a 8 m, 10 a 45 kN/m). Em 18 a solução é a mesma; nos
  outros, a diferença média é de 1,2% e a maior, 3,9%. Em 4 pórticos de dois vãos, 3 iguais e 1 a
  1,3%. Partindo só do projeto dado, sem os outros
  pontos de partida, a diferença chegava a 22%: pilar rígido puxa momento e pede mais seção.
  Cinco desses pórticos estão nos testes.
- Trabalhos brasileiros com o mesmo problema, por outras buscas (só para situar; nenhum número foi
  copiado): Reginato e Kripka, vigas de edifícios com recozimento simulado,
  https://revistas.uepg.br/index.php/ret/article/download/12002/209209210173/209209212633;
  Silva Junior, UFPE, pórticos planos com algoritmo genético,
  https://repositorio.ufpe.br/bitstream/123456789/48094/1/DISSERTA%c3%87%c3%83O%20%20Geovane%20Sercundes%20da%20Silva%20Junior.pdf.
- Diferença de preço entre classes de concreto: SINAPI de 10/2026, média nacional, sem
  bombeamento: C25 a R$ 511,52, C35 a R$ 545,62 e C40 a R$ 569,18 por m³
  (https://orcamentor.com/insumo/34493/, /34495/ e /34496/). Dá cerca de R$ 20 a cada 5 MPa.

## Barras, ancoragem e pilares que mudam de seção (0.36.0)

- Bastos, UNESP, Flexão simples: https://wwwp.feb.unesp.br/pbastos/concreto1/FlexaoSimples.pdf. Cinco
  φ16 em 3 + 2 para passar o vibrador, barra da 2ª camada amarrada na perna do estribo, 3 φ16 + 2 φ12,5.
- Bastos, cópia na UNICAMP, Ancoragem:
  https://www.fec.unicamp.br/~almeida/ec802/Vigas/UNESP_Bauru/Ancoragem-04.pdf. Apoios extremos: al/d·Vd,
  1/3 e 1/4 da armadura do vão, raio + 5,5φ e 6 cm, exceção com 7 cm de concreto ao lado, grampos com
  95φ, 10φ nos apoios intermediários, e traspasse com barras afastadas mais de 4φ.
- Bastos, UNESP, Torção (exemplo de marquise): https://wwwp.feb.unesp.br/pbastos/concreto2/Torcao.pdf.
  Negativa na ponta com gancho (0,7) ou dobra de 35φ com pino de 15φ.
- Gloria, UFSC, momento na face do pilar: https://gap.ufsc.br/arquivos/dissertacoes/GAPDIS%2001%2009.pdf.
  Fontes, EESC-USP (2005), trechos rígidos e pilar que muda de eixo.
- Inclinação de 1:6 e desvio de até 7,5 cm nas barras de pilar: ACI 318, 10.7.4, em
  https://theconstructor.org/practical-guide/offset-bent-columns/31589/. Não achei regra
  brasileira equivalente.
- Estribos a 0,6 do espaçamento junto às vigas e nas emendas: EN 1992-1-1, 9.5.3 (4), no guia
  https://issuu.com/ericrazanabola/docs/designer_guide_ec2/207. Aqui só onde a seção muda.
- De memória, sem fonte conferida: mínimo de 0,65 do momento no eixo quando se usa o da face
  (EN 1992-1-1, 5.3.2.2).
- Exemplos feitos à mão nos testes: centro de gravidade das camadas, ancoragem do φ20 em pilares de 14,
  30 e 60 cm, λ de um andar com seção que muda, momento e flecha do pilar com face alinhada, viga com
  trechos rígidos e suspensão com topos em níveis diferentes (`tests/unit/node_test.cpp`).

## Nós, arranques e planta de locação (0.37.0)

- Cortante no nó: Alva, tese na EESC-USP (2004),
  https://producaocientifica.eesc.usp.br/producao/2004DO_GersonMoacyrSisniegasAlva.pdf: força no nó,
  coeficientes 24, 20 e 15 com 0,083√fc, larguras efetivas, e a falta de um modelo na NBR 6118.
  Tabela do ACI 318-19 (24, 20, 15 e 12; φ = 0,75; confinamento com 3/4 da face):
  https://support.tekla.com/doc/tekla-structural-designer/2021/ref_aci31819beamcolumnjointshear e
  https://help.idecad.com/ideCAD/joint-shear-strength. Não conferi o texto oficial do ACI. fck entra
  no lugar de f'c.
- Arranques: Bastos, UNESP, Sapatas e Blocos de fundação (altura útil maior que a ancoragem da
  armadura do pilar; arranque como barra de espera, emendada por traspasse):
  https://wwwp.feb.unesp.br/pbastos/concreto3/Sapatas.pdf e
  https://wwwp.feb.unesp.br/pbastos/concreto3/Blocos.pdf. Pé dobrado ("patinha") conforme a altura:
  manual do TQS, https://docs.tqs.com.br/Docs/PrintAllReport/641048165. Pé apoiado na malha e estribos
  iguais aos do pilar: https://triferitu.com.br/armadura-de-arranque/ (texto de fornecedor).
- O comprimento do pé (10φ, no mínimo 10 cm, de 5 em 5) é escolha construtiva do programa; não achei
  regra da norma para ele.
- Planta de locação: quadros com seção, coordenadas, eixos e carga por pilar como nos projetos
  públicos do Novo PAC e da Prefeitura de Sobral, e a apostila de Corrêa, UFRJ,
  https://pantheon.ufrj.br/bitstream/11422/8118/3/apostila%2016%20DTC%20funda%c3%a7%c3%b5es.pdf.
- Preço de partida do enchimento das treliçadas (R$ 300/m³): estimativa, sem fonte conferida. Troque
  pelo da obra.

## Laje lisa e punção (0.38.0)

- Melges, EESC-USP (1995): https://producaocientifica.eesc.usp.br/producao/1995ME_JoseLuizPinheiroMelges.pdf.
  Os três exemplos (pilar interno, de borda e de canto) estão nos testes: perímetros, Wp, K, e* e τSd.
- Cartaxo, UnB (2023), fórmulas da NBR 6118:2023 (ξ ≤ 2 e ρ ≤ 2%):
  https://repositorio.unb.br/bitstream/10482/48748/1/AparecidaEvangelistaCartaxo_DISSERT.pdf.
- Zigoski, UFSC, contorno reduzido u*, espaçamentos dos conectores e fywd:
  https://repositorio.ufsc.br/bitstream/handle/123456789/171512/TCC%20-%20Gabriela%20Ullmann%20Zigoski.pdf.
  Manual do TQS, tensão nos conectores conforme a espessura: https://docs.tqs.com.br/Docs/PrintAllReport/3600?language=pt-BR.
- Aberturas a menos de 8d: https://alexandresouza.eng.br/pdf/trabalho-03.pdf.
- Colapso progressivo, fyd·As ≥ 1,5·FSd com γf = 1,2: Felipe, EESC-USP (2017),
  https://producaocientifica.eesc.usp.br/producao/2017ME_TulioRaunyrCandidoFelipe.pdf.
- Espessura mínima de 16 cm: https://engenharia360.com/espessuras-minimas-das-lajes-macicas/, que cita o 13.2.4.1.
- Momentos no painel interno: Timoshenko (0,00581 na flecha e 0,0331 no momento), nos testes.
- Contorno aberto até a borda, com laje além do pilar: Eurocode 2, figura 6.15. A NBR 6118 só mostra o pilar
  rente à borda.

## Sapata corrida e radier (0.38.0)

- Viga sobre base elástica: fórmulas fechadas de Hetényi para a viga finita com carga no meio, nos testes.
  Apostila com o método: https://www.mae.ust.hk/~meqpsun/Notes/CHAPTER4.pdf.
- Placa sobre base elástica: Hertz e Westergaard, w = P/(8·√(k·D)) e momento sob a carga interna, nos testes.
- Radiers por placa sobre molas em trabalhos brasileiros: https://core.ac.uk/download/295398365.pdf e
  https://periodicos.ifs.edu.br/periodicos/REC/article/download/268/190.
- Punção com a reação do solo descontada, menos o peso da base, e contornos a menos de 2d: Eurocode 2, 6.4.4 (2), em
  https://www.dlubal.com/en/support-and-learning/support/knowledge-base/001409. Não achei regra equivalente na
  NBR 6118; o desconto é prática corrente.
- Arranques comprimidos em sapatas, mínimo de 0,8·lb em vez de 0,3·lb: Marino, UFPR, capítulo 7,
  https://estruturas.ufpr.br/wp-content/uploads/2016/08/ApostilaCA-vMK_cap7.pdf.
- kv = 120·σadm quando não é informado: Bowles, como nas sapatas isoladas.
- Escolhas do programa, sem regra de norma: média dos momentos em 3h, até 0,8% de armadura sob o pilar para
  dispensar conectores, e 1 m³ de concreto valendo 60 kg de aço na escolha da espessura.

## Lajes onde uma viga termina no apoio, biapoiadas e sapata inclinada (0.40.0)

- Largura da média do momento: Pacoste, Plos e Johansson, KTH, 2012, seção 4.2.1,
  https://publications.lib.chalmers.se/records/fulltext/176734/local_176734.pdf. A regra é para apoios concentrados, e o texto diz que
  em apoios de linha a faixa pode ser maior. O caso da viga que termina no meio do apoio não está lá: usar a regra nele é escolha do
  programa, assim como parar em ℓ/4 (o texto vai até ℓ/2) e medir os 60% sobre a média em 2h. Nos testes: o pico cresce com a malha, e a
  média não.
- Armaduras mínimas da laje em uma direção (tabela 19.1 da NBR 6118): Bastos, UNESP, Lajes de Concreto, 2015,
  https://professor.pucgoias.edu.br/SiteDocente/admin/arquivosUpload/3922/material/Paulo%20Bastos_Lajes%20de%20Concreto_2015.pdf.
- Um quarto do momento do vão em cima dos apoios da biapoiada, e 15% na borda: Eurocode 2, 9.3.1.2, citado de memória, sem o texto em mãos.
- Sapata com face inclinada: Bastos, UNESP, Sapatas de Fundação, https://wwwp.feb.unesp.br/pbastos/concreto3/Sapatas.pdf: borda de
  pelo menos h/3 e 15 cm, rampa de até 30° e mesa de pelo menos 3 cm em volta do pilar. O exemplo 1 dá 25 cm, como o programa.
  Ponta de 8φ nos ganchos da borda: escolha do programa.

## Preços de referência (0.41.0)

- SINAPI, Caixa e IBGE, novembro de 2026, com desoneração, São Paulo e Rio de Janeiro, lidos em 29/12/2026 em
  https://buscadorsinapi.com.br (site independente que republica a tabela da Caixa; o portal da Caixa não abriu daqui).
  O código de cada item está em `src/core/concrete/Reference.cpp` e na janela de preços.
- Mês mais novo publicado: IBGE, https://ftp.ibge.gov.br/Precos_Custos_e_Indices_da_Construcao_Civil/Fasciculo_Indicadores_IBGE/sinapi_202611caderno.pdf.
- Aproximados: bloco de concreto de 11,5 cm (média dos de 9 e 14 cm); bloco estrutural de 19 cm (composição do comum, com o bloco
  estrutural); φ32 (coeficiente fixo da própria tabela sobre a φ12,5 e a φ16: 11,43/9,02, de um anexo do pregão 90011/2024 em
  gov.br/inss; o mesmo relatório reproduz os preços da φ10 e da φ20; montagem da φ25); treliças diferentes da TR 12646 (pelo quilo).
- Escolhas do programa: fôrmas de 6 usos nas lajes, vigas e pilares e de 4 usos nas fundações e escadas; montagem do aço das lajes e
  fundações igual à de vigas e pilares; a montagem da tabela já traz alguma perda e aqui incide na massa líquida.

## Prédio e fundação juntos, temperatura e retração, laje lisa no pórtico (0.46.0)

- Coeficientes das deformações impostas (NBR 6118, tabelas 11.1 e 11.2: temperatura 1,2; retração 1,2 e 0 quando favorável;
  ψ0 = 0,6, ψ1 = 0,5, ψ2 = 0,3), faixas de temperatura do item 11.4.2.1 e combinação última com ψ0 sempre na temperatura: Bastos, UNESP,
  Fundamentos do Concreto Armado, 2023, https://wwwp.feb.unesp.br/pbastos/concreto1/Fundamentos%20CA.pdf.
- Junta a cada 30 m ou a conta da temperatura: item 3.1.1.4 da edição de 1980, citado em Carmo, PUC Goiás, Consolos e juntas de dilatação,
  https://professor.pucgoias.edu.br/SiteDocente/admin/arquivosUpload/14280/material/02_06%20-%20Lan%C3%A7amento%20Estrutural%20-%20Consolos%20e%20Juntas%20de%20Dilata%C3%A7%C3%A3o.pdf.
  A mesma fonte diz que a edição de 2014 não traz mais um comprimento.
- Retração de 15 × 10⁻⁵ (item 11.3.3.1): citada de memória, sem o texto em mãos. O valor se muda na tela.
- Radier e sapata corrida ligados ao prédio: a mesma placa e a mesma viga sobre molas do dimensionamento. Nos testes, a viga infinita de
  Hetényi, a base rígida de solução fechada e o recalque de cada pilar igual ao do projeto do radier.
- Rigidez da laje lisa: placa de Kirchhoff com o pilar como bloco rígido. Conferida com uma conta à parte, com outro elemento de placa
  (Bogner-Fox-Schmit), diferença de até 0,6%; e com a largura efetiva 2c1 + L1/3 de Hwang e Moehle (ACI Structural Journal 97-S38, 2000, fórmula
  citada de memória), 0,4%. A tabela 3.5 de Cotran e Hall (Universidade de Illinois, SRS 486, 1980,
  https://core.ac.uk/download/4823123.pdf) dá de 17% a 24% mais rigidez; não se achou o motivo, e ficou o valor menor, que carrega mais os pilares.
- 0,3 EI para lajes: NBR 6118, 15.7.3. Pórticos equivalentes: 14.7.8.

## Muro de arrimo, reservatório e consolo (0.47.0)

- Empuxo com coesão e água: exercício de classe da disciplina de obras de terra da USP (PEF). Muro de 6,5 m, 27°, 5 kPa: 127,3 kN/m
  publicados com as pressões arredondadas, 126,0 no programa. Coulomb com φ = δ = 30°: 0,297 nos dois.
- Muro de 4,10 m, base de 2,50 m: trabalho de Aveiro, UNESP Ilha Solteira, 2022. As pressões no solo (100,3 e 24,3 kPa) saem iguais com a normal e
  o momento da fonte. A normal e o momento dela não: a fonte usa 1,60 m de terra sobre um talão de 1,50 m e um braço de 1,67 m onde a
  geometria dá 1,37 m.
- Coeficientes 2,0 e 1,5 (tombamento e deslizamento): usuais; os da NBR 11682 dependem do nível de segurança do local. Citados de memória.
- Reservatório, caixa de placas: cubo com pressão uniforme contra a placa engastada de Timoshenko (0,0513 e 0,0231, até 1%) e caixa alta
  contra o quadro fechado (até 1,5%; 3% no meio do lado curto).
- Reservatório de duas células do Edifício Capanema: trabalho de conclusão, UTFPR Toledo, https://repositorio.utfpr.edu.br/jspui/handle/1/15762.
  Momentos por tabelas, com compatibilização à mão: parede e fundo 12,3 e 11,1 kN·m/m (13,5 e 11,5 no programa); parede e parede 11,9
  (10,1 no programa). Não se ajustou nada: a placa isolada de tabela não gira nas arestas e a caixa gira.
- Viga-parede: braço de alavanca de 0,6 ℓ até ℓ = h e 0,2 (ℓ + 2h) até ℓ = 2h (CEB, usado em cursos brasileiros). Citado de memória.
- Consolo, NBR 9062 com a NBR 6118: exemplo publicado da UNESP (b = 19, h = 40, a = 13,5 cm, 107,78 kN, 22 kN, C25), tirante de 1,92 cm² nos
  dois. Fórmulas também em trabalhos da UFCG, da UTFPR e da UnB. γn = 1,1 de fábrica, citado de memória.
- Falta de propósito: nenhuma dessas normas foi lida no original; as fórmulas vieram das fontes acima.

## Conferência com exemplos publicados (0.48.0)

- Tabela completa, com as fontes e o motivo de cada diferença: `conferencia.md`.
- Lajes: solução por diferenças finitas (13 pontos, malhas de 24 e 48 com extrapolação), feita à parte só para tirar a dúvida entre o programa e as tabelas.
- Descartado: um trabalho da UFCG sobre fissuras, com tensões no aço de 1.315 e 2.630 MPa.

## Barras de aço (0.49.0)

- Edição em vigor: ABNT NBR 8800:2024, de 02/10/2024. O texto da norma não foi consultado: as expressões vieram de trabalhos que a citam (fontes S1, S2 e S4 de
  `conferencia.md`, e notas de aula ECIV059, no eduCAPES) e, onde não havia fonte da edição nova, da de 2008.
- Compressão da edição de 2024: χ sobre a área efetiva, com a largura efetiva de cada elemento no lugar do antigo fator Q.
- Flexão da edição de 2024: o Cb só entra no trecho elástico do tombamento lateral e em λr. A expressão de λr com o Cb foi deduzida aqui, de Mcr(λr) = 0,7·fy·W, e o
  teste `SteelStrength.LateralBucklingIsContinuousAndFollowsTheory` confere que ela fecha com a solução elástica. Dá resistência menor ou igual à da edição de 2008.
- Interação normal com flexão, U à flexo-torção, cantoneira por uma aba e tubos: expressões da edição de 2008, iguais às do AISC 360.
- Torção constante dos W com o encontro arredondado: El Darwish e Johnston; bate com quatro valores de tabela em menos de 0,5%.
- fu pelo fy: A36 400 MPa, grau 50 450 MPa; nos outros, 1,18·fy.
- Tração de contravento em X: força dobrada, porque o cálculo divide o esforço entre as duas diagonais. É critério do programa.
- Massa do aço no quantitativo: 7.850 kg/m³, a das tabelas. O peso próprio no cálculo continua o do material (78,5 kN/m³).

## Ligações metálicas (0.50.0)

- Edição em vigor: ABNT NBR 8800:2024. O texto não foi consultado: as expressões vieram dos trabalhos listados em `conferencia.md` (fontes L1 a L5) e, onde não
  havia fonte da edição nova, da de 2008, igual ao AISC 360 nesses pontos.
- Corte do parafuso com a rosca no plano: 0,4·Ab·fub/1,35. Uma ferramenta de 2024 (UFJF, https://repositorio.ufjf.br/jspui/handle/ufjf/19029) usa 0,45 num
  ponto e 0,40 em outro; ficou o menor.
- Efeito de alavanca: do texto da revisão de 2024, com o fu da chapa. O desconto fixo de 33% na tração do parafuso, de 2008, não é usado.
- Base: placa como no guia 1 do AISC, com a pressão retangular no concreto, citada em L4, L5 e num trabalho da UFMS (https://repositorio.ufms.br, 2499).
  Pressão limite fck/(γc·γn) vezes a raiz da relação de áreas, até 2, com γc = γn = 1,4. Atrito 0,55 com 0,7 da compressão.
- Citados de memória, sem fonte consultada: mesa do pilar enrijecida por linhas de ruptura (AISC 358), flambagem da alma recortada (manual do AISC), cone de
  arrancamento do chumbador (ACI 318), largura de Whitmore a 30° e linha de Thornton no gusset.
- Momento na chapa de topo: as mesas levam a força até escoarem e a alma leva o resto. O esforço é o do eixo do pilar, a favor da segurança.
- Força mínima de 45 kN, dispensada em terças, longarinas e travejamentos: NBR 8800, citada nos trabalhos acima.
- Medidas mínimas entre furos e às bordas, pernas de solda e folga dos furos: tabelas da NBR 8800, das mesmas fontes.

## Vento em galpões (0.51.0)

- Edição em vigor: ABNT NBR 6123:2023. O texto não foi consultado. As tabelas de coeficientes são as de 1988, como reproduzidas nos trabalhos V1 a V4 de
  `conferencia.md`; um trabalho de 2023 em diante (UFOB) cita a edição nova com um programa que usa as antigas. Se a edição de 2023 mudou alguma célula, isso não foi visto.
- Tabela do telhado, h/b acima de 3/2, com 15° e 20°: o texto extraído da fonte V1 está embaralhado (−0,6 e −0,5 numa coluna); ficou −0,8, o mesmo das linhas vizinhas, a favor
  da segurança.
- cpe médio: a norma dá até quatro valores por linha, conforme a posição na borda. O programa usa o pior deles em toda a borda.
- Pressão dinâmica: a das paredes, na altura do beiral; a do telhado, na da cumeeira. Picos com a classe A.
- Portão: a relação 1, 1,5, 2, 3 e 6 dá +0,1, +0,3, +0,5, +0,6 e +0,8; entre elas, interpola. Portão a sotavento ou de lado: o coeficiente da parede em que está. O caso com ele
  fechado (−0,3 ou 0) é critério do programa.
- Limites de deslocamento: H/300, L/180 nas terças e L/250 nas vigas: manual da Gerdau, Galpões em pórticos com perfis laminados, item 3.3.2. H/400 e Hi/500 em prédios de mais
  andares: NBR 8800:2008, anexo C, citada de memória.

## Vigas mistas (0.52.0)

- Edição em vigor: ABNT NBR 8800:2024. O texto não foi consultado: as expressões são as do anexo O de 2008, como reproduzidas nos trabalhos M1 e M2 de
  `conferencia.md`. Se a edição de 2024 mudou algum fator, isso não foi visto.
- Grau mínimo de interação: 1 − E/(578·fy)·(0,75 − 0,03·Le), nunca abaixo de 0,4. Um trabalho da UFPB (35863) imprime 758; só 578 reproduz os valores publicados.
- Conector: 0,5·Acs·√(fck·Ec)/1,25, com o teto Rg·Rp·Acs·fu/1,25. Nervura atravessada: Rp = 0,60, o caso do pino do lado desfavorável, a favor da segurança.
- Largura da laje: de cada lado, o menor entre vão/8, metade da distância à viga vizinha e a distância à borda.
- Fluência: módulo do concreto dividido por 3 nas cargas que duram, e na parte ψ2 da acidental.
- Interação parcial na flecha: Ief = Ia + √η·(Itr − Ia).
- Costura: concreto com 0,6·fctk,inf/1,4, teto de 0,2·fck/1,4 e mínimo de 0,2% da espessura ou 1,5 cm²/m. As parcelas da fôrma e da armadura da laje não são
  descontadas. Ancoragem reta de 44 diâmetros.
- Critérios do programa: 1 kN/m² na obra, coeficiente 1,3, limite vão/350, e grampo na borda com 6 diâmetros do pino até a face (recomendação do Eurocode 4,
  citada de memória).
- Frequência: 0,18·√(g/flecha), com a permanente e um quinto da acidental. É estimativa, não verificação de vibração.

## Encontros do concreto armado (0.53.0)

- Cruzamento das barras de baixo: critério de execução, sem item próprio na NBR 6118. A viga apoiada passa por cima para entregar a carga dentro da que segura; no
  pilar, perde altura a de menor momento positivo. A perda vale inteira até 50 cm do nó e some a 1 m, porque a barra volta ao cobrimento: é critério do programa.
- Empilhamento no nó: as camadas de uma direção encostam nas da outra; entre camadas da mesma viga, 2 cm ou a bitola (18.3.2.2). Até 2 mm de diferença ficam na folga
  da armação.
- Barras da laje: no plano do estribo da viga. Bitola escolhida, ou 8 mm se automática.
- Mesa T: 14.6.2.2 na largura; mínimo de 0,15% da área com a mesa (17.3.5.2); costura de 18.3.7, com a armadura da laje de cima e de baixo.
- Laje em viga invertida: 18.3.6 com a carga distribuída, na razão entre a altura até o fundo da laje e a da viga. A carga é a queda do cortante, com o peso da viga dentro.
- Topo do pilar: 9.4.2, com 0,7 do gancho se a barra está tracionada (excentricidade acima de 1/6 do lado), na fração do aço que o topo usa; dobra de 35φ como nas
  pontas das vigas.

## Chapa dobrada (0.54.0)

O texto da NBR 14762:2010 e o da NBR 6355 não foram consultados. As expressões vieram de:

- D1: Araújo, UFMG, 2025, <https://repositorio.ufmg.br//bitstreams/cb22bff6-78d0-44d6-a84e-3fee00b061bd/download>: resistência direta (global, local e distorção na
  compressão e na flexão), forças críticas de flambagem elástica, tabelas de propriedades e o exemplo do Ue 300x85x25x3,00.
- D2: Kleina e Casker, UFPR, <https://estruturas.ufpr.br/wp-content/uploads/2015/08/TFC-MarioMilena.pdf>: momentos do Ue 90x40x9 e o coeficiente 0,22 da distorção
  (D1 imprime 0,25; a AISI também usa 0,22).
- D3: Vieira Júnior, EESC-USP, 2007, <https://producaocientifica.eesc.usp.br/producao/2007ME_LuizCarlosMarcosVieiraJunior.pdf>: fator R da telha (0,40 biapoiada e 0,60 contínua,
  no Ue sem linha de corrente) e os limites dos ensaios de LaBoube: altura até 25,5 cm, h/t de 60 a 170, altura de 2 a 5 vezes a mesa, mesa com b/t de 16 a 43.
- D4: UFMG, <https://repositorio.ufmg.br//bitstreams/54eb83dd-8684-41f7-9222-da96089cc482/download>: propriedades de Ue (centro de gravidade e de cisalhamento).

Critérios do programa:

- Tensões de flambagem por faixas finitas próprias (uma meia onda, chapa com ν = 0,3, cantos vivos na linha média). Local: as dobras não saem do lugar. Distorção: o menor
  entre o segundo vale da curva e a expressão fechada de Schafer (apêndice da AISI S100), escrita de memória e conferida com os números de D1.
- Cortante: kv = 5, sem enrijecedores (9.8.3), de memória, conferido só à mão. Momento com cortante: soma dos quadrados até 1.
- Flecha: inércia pela curva da flambagem local, com o momento de cálculo no lugar do de serviço, a favor da segurança.
- Normal com flexão: soma simples das três razões, até 1. O fator B1 é o mesmo das outras barras de aço.
- fu de no máximo 430 MPa no aço de fy 345, como nas chapas finas.
- Limites de esbeltez das paredes (h/t 200 e b/t 60): de memória, da tabela 4 da norma.
- Vento para cima com telha: o maior entre o fator R e o tombamento do perfil sozinho; os dois são caminhos da norma.

## Perfil Z e suporte de terça (0.55.0)

O texto da NBR 14762:2010 não foi consultado.

- P1: tese da UFOP sobre a confiabilidade da NBR 14762, <https://www.repositorio.ufop.br/server/api/core/bitstreams/c08b237c-15a6-4543-8cdc-49d09087bf55/content>:
  rasgamento (t e fu, γ 1,45), esmagamento do furo (0,183 t + 1,53, γ 1,55), Ct de U preso só pela alma (1 − 1,2 x/L, de 0,4 a 0,9) e de furos numa seção só (2,5 d/g),
  e o esmagamento da alma do anexo D (coeficientes por tipo de apoio, γ 1,35).
- P2: Ficanha, Unioeste, 2020, <https://tede.unioeste.br/bitstream/tede/5243/5/Daniele%20C.%20Ficanha.pdf>: seção líquida com γ 1,65 e distâncias livres: 2 d entre furos e
  1 d até a borda. Os γ de 1,35 que ela usa no rasgamento e no esmagamento do furo não foram adotados: valem os de P1, mais seguros.
- P3: relatório RP02-2 do CFSD, <https://buildusingsteel.org/wp-content/uploads/2020/12/CFSD-Report-RP02-2.pdf>: esmagamento junto com momento, 0,91 P/Pn + M/Mn até 1,33 φ, com φ = 0,90 e
  valores nominais. A tabela é a mesma de P1, salvo o primeiro coeficiente.
- P4: Baságlia, EESC-USP, 2004, <https://producaocientifica.eesc.usp.br/producao/2004ME_CilmarDonizetiBasaglia.pdf>: fator R do Z: 0,50 biapoiado e 0,70 contínuo.

Critérios do programa:

- Z: tombamento com metade de r0 √(Ney Nez), de memória, conferido só à mão. Compressão com os dois eixos amarrados pelo produto de inércia; a torção vai separada.
- Z solto: módulo da flexão inclinada (Iy y − Ixy x) e flecha com Ix − Ixy²/Iy. A análise da estrutura não conhece o produto de inércia.
- Suporte: a força da terça é a do nó da análise, levada aos eixos da viga. Os parafusos e a chapa recebem os dois o momento da excentricidade até o eixo da viga,
  a favor da segurança. A chapa é um balanço da mesa até o centro dos parafusos, com flexão plástica nos dois eixos somadas.
- Solda: só no que fica sobre a mesa da viga. Mesa no arrancamento: 6,25 tf² fy / 1,10.
- Esmagamento da alma: coeficientes da mesa solta do apoio (a terça é presa pela alma). Apoio de meia mesa da viga na ponta e da mesa inteira na contínua.

## Tesouras de chapa dobrada: cartola, tubo e nó soldado (0.56.0)

O texto da NBR 14762:2010 não foi consultado.

- P1 (acima): filete em chapa fina. Ao longo da força, com L/t até 25: t L fu (1 − 0,01 L/t)/1,65; mais comprido: 0,75 t L fu/2,00. Atravessado: t L fu/1,55. O metal da
  solda só se verifica acima de 2,5 mm: 0,75 × 0,7 × perna × L × fw/1,65. Esmagamento da alma da cartola: tabela 3.6.
- T1: relatório RP21-01 do CFSRC para a AISI, <https://cfsei.memberclicks.net/assets/docs/research_report/RP21-01%20Development%20of%20Design%20Tables%20for%20the%20Cold-Formed%20Steel%20Cross-Sections%20in%20AISI%20D100.pdf>:
  forças e momentos críticos por faixas finitas de U, Z e cartola, usados na conferência.
- Mínimo de metade da resistência da barra nas ligações de treliça: visto num trecho citado da norma, não no texto dela.

Critérios do programa:

- Cartola: U deitado com as bordas para fora, no mesmo caminho de cálculo do U, com os eixos trocados. Centro de cisalhamento pela integral setorial.
- Tubo: torção por Bredt, sem distorção e sem empenamento; ondulação nas quatro faces ao mesmo tempo.
- Distorção: além do vale da curva e da expressão fechada de Schafer, a curva de faixas finitas é lida na meia onda dessa expressão, como faz a AISI. Vale o menor.
- Nó de treliça: o filete na borda do banzo trabalha todo com o valor do longitudinal, o menor, com a excentricidade entre o eixo da barra e o meio da mesa dela.
  A folga entre a barra e a mesa, acima de 1,5 mm, come a perna do filete.
- Barra presa só pelas mesas: a área das duas mesas ou, com filete ao longo dela, Ct = 1 − 0,36 x/L (de 0,5 a 0,9) da área toda. Vale o maior.
- Banzo entre as barras: a componente atravessada no corte das duas mesas, e o momento do afastamento somado à normal, até 1.
- Mão-francesa: a chapa vai na mesa do montante, que fica no plano dela. No desenho, a barra segue reta até a terça levantada pelo suporte.

## Montador de coberturas, apoio de tesoura e flambagem do conjunto (0.57.0)

- Apoio: as mesmas regras da base de pilar (NBR 8800 e, no cone de concreto, ACI 318), com a solda em chapa fina de P1. São critérios do programa: o banzo cobre
  metade do comprimento da chapa; a chapa em balanço do banzo ao chumbador, numa largura de duas vezes o balanço; o binário da força horizontal até embaixo da
  chapa vai para os chumbadores; com o arrancamento na armadura do pilar, borda de 40 mm mais meio chumbador, ou 3 diâmetros.
- Flambagem do conjunto: autovalores da rigidez geométrica com os esforços de cada combinação última, só em estruturas 3D com aço. Abaixo de fator 3, a barra que mais
  trabalha no modo é verificada com o comprimento equivalente π √(EI/Ncr) nas curvas de resistência da norma. O limite de 3 é critério do programa: acima dele, a
  resistência quase não muda. A torção dos perfis de chapa dobrada abertos fica fora daqui, porque o pórtico não tem empenamento; ela é da verificação de cada barra.
- Montador, critérios de projeto: terças a cerca de 1,5 m; mãos-francesas a cada 3 m; contraventos em X nos vãos das pontas e a cada 20 m; cantoneira
  de pelo menos 44,5 mm, para caber o parafuso; 1,5 nas cargas acidentais em projeto que estava vazio (NBR 8800).

## Beiral, uma água e pilares de oitão (0.60.0)

- Tabela do telhado de uma água (h/b menor que 2, de 5° a 30°): o texto da norma não foi consultado. Duas fontes que se confirmam: a tabela de mesma origem
  (CP3 britânica) no guia do IIT Kanpur para a norma indiana, <https://www.iitk.ac.in/nicee/IITK-GSDMA/W02.pdf>, tabela 7; e um exercício brasileiro de cobertura
  com uma água que usa a da NBR 6123 e interpola em 11,3°: −0,974 e −0,5 de frente e −1,0 de lado (visto só no resumo da busca,
  <https://www.docsity.com/pt/docs/projeto-cobertura-metalica-1-agua/5594441/>). Os dois cpe médios de −0,2 da tabela indiana, a 20° e 30°, são erro de impressão; ficou −2,0 em toda a borda.
- Terceira parte, no vento paralelo às terças: do valor da segunda, na planta quadrada, a −0,2, na de 2 para 1 em diante. A nota da norma diz "mesmo valor das partes H e L" para a
  planta quadrada, e a leitura como a segunda parte é do programa. Nessa planta, quem manda é o vento a 45°, que cobre o telhado inteiro.
- Face de baixo do beiral: o coeficiente da parede correspondente (nota da tabela de duas águas, reproduzida em <https://organizacaotc.wordpress.com/wp-content/uploads/2014/04/telhados07.pdf>).
  No canto, o pior das duas paredes. O guia indiano dá valores maiores a barlavento (0,75 a 1,25); não foram usados.
- Critérios do programa: a altura das paredes na uma água é a do lado mais alto, nas duas; abaixo de 5° vale a linha de 5°; vento a 45° com a maior pressão interna, e o de frente
  com a menor.
- Pico das bordas: o que não vai para os pórticos volta só nos nós em que a terça pousa numa viga ou tesoura. Até a 0.59.0 voltava também nos nós do meio da terça,
  onde ela é cortada por mão-francesa ou contravento, e tirava parte da flexão dela.

## Fechamento lateral, portão e suporte de longarina (0.61.0)

- Suporte de longarina: a parte de aço usa as mesmas regras do suporte de terça (0.55.0), e os chumbadores, as da base de pilar e do apoio de tesoura (NBR 8800 e, no cone de concreto,
  ACI 318). São critérios do programa: o vento puxa todos os chumbadores por igual; o peso, no braço da alma da longarina à face do pilar, e a força ao longo dela puxam
  os de um lado, com braço de 0,9 da distância até a outra borda da chapa; folga de 1,5 diâmetro para a porca.
- Flecha da longarina: vão/180, o mesmo limite das terças, por critério do programa. A norma tem limites próprios para travessas de fechamento, que não foram consultados.
- Longarinas a partir de meia distância do chão, para levarem faixas iguais; corrente no meio das que passam de 4 m; parede inteira nelas, mesmo a parte junto ao piso: critérios do
  programa, a favor da segurança.
- Portão fechado: o vento vai para os pilares dos dois lados. Numa folha de correr, metade iria para a verga e a guia do piso. Os pilares saem a favor da segurança; a verga não.
- A longarina não conta como travamento do pilar de concreto (NBR 6118): ela não o segura na direção do vento que recebe.
- γz: sem valor quando o momento de tombamento é menor que 1% da soma das forças horizontais vezes a altura. É o caso da sucção igual em duas paredes opostas: o que sobra é
  arredondamento, e a razão não diz nada sobre a estabilidade. Antes o limite era 0,1%.
- Desempenho: o nome das barras e as que chegam a cada nó ficam num índice, refeito depois de cada mudança do modelo. Nos dois museus, o cálculo caiu cerca de um quinto.

## Pilares de aço no montador (0.62.0)

- Chapa de topo da tesoura: parafusos, alavanca, mesa e alma do pilar com as mesmas regras da chapa de topo com momento (0.48.0). São critérios do programa: a força de cada barra entra na
  altura em que ela toca a chapa e se divide entre as duas fileiras pela distância; barra comprimida encosta direto na mesa do pilar e não alivia os parafusos; entre uma barra e outra a chapa
  vence o vão sozinha; a ligação é rótula no eixo do pilar, e o cortante da barra leva até a chapa o momento dessa distância.
- Solda de topo do U na chapa: as regras de chapa fina já usadas nos nós de treliça (P1, 0.56.0): de frente à solda, t fu/1,55; ao longo, 0,75 t fu/2,00; metal, 0,75 · 0,7 da perna · fw/1,65.
- Alma do pilar puxada pela chapa da terça: linhas de ruptura de uma chapa ao longo da parede de um tubo (AISC 360-10, equação K2-7, Rn = Fy t² [2η/(1 − β) + 4/√(1 − β)]), com a largura plana da alma no lugar da do tubo. A expressão está
  transcrita em <https://steeltubeinstitute.org/wp-content/uploads/2020/09/HSS_Article_Transverse_PlateToSquareRectangular_0115_060120.pdf>; aqui, β = t da chapa / largura e η = altura da chapa / largura, dividida por 1,10.
- Contravento em X só à tração: a análise divide a força entre as duas diagonais. Tirar a comprimida equivale a somar a ela, e à outra, a mesma tração, num sistema em equilíbrio com o quadro: cada
  lado do quadro ganha compressão igual a essa força vezes o cosseno do ângulo. Até a 0.61.0 só as diagonais e as ligações delas usavam o dobro; o quadro ficava com a metade.
- Base de pilar: soma as outras barras de aço do nó. No eixo fraco, com chumbadores dos dois lados das mesas, o momento entra somado ao do eixo forte, na proporção dos lados da placa e das distâncias entre
  chumbadores, critério do programa a favor da segurança.
- Gusset do contravento do telhado: na quina do U, com a chapa no plano da alma dele; no pilar, deitado entre as duas mesas. Critérios do programa.
- Deslocamento do topo: H/300 em galpão de um pavimento, com o vento característico (NBR 8800, anexo C), medido em cada pilar de aço, da placa de base ao topo. Até a 0.61.0 valia a média dos nós daquela altura.
- Longarina não trava o pilar de aço: fica na mesa de fora, e sozinha não impede todos os pilares de irem juntos. Critério do programa, a favor da segurança.

## Escora e beiral em pilares de aço (0.63.0)

- Força para segurar um pilar num nó: 1% da compressão dele, Prb = 0,01 Pr (contenção de nó do AISC 360, apêndice 6; a mesma expressão está transcrita na errata do Aluminum Design Manual 2015,
  equação 6-3, <https://www.aluminum.org/sites/default/files/2021-10/ADM2015Errata%233version2.1.pdf>). Critério do programa: cada pilar vai ao contravento mais próximo, e a escora soma todos os que
  passam por ela. O texto da NBR 8800 não foi consultado. A rigidez do conjunto é conferida pela flambagem da estrutura inteira.
- Escora presa na alma: não conta contra o tombamento do pilar, porque não segura a mesa comprimida. Critério do programa, a favor da segurança.
- Chapa de topo com barra engastada (beiral): além das regras da 0.62.0, o momento no plano da tesoura entra nas fileiras, o de lado nas colunas de parafusos, e os dois na solda em volta do U, pela
  distribuição elástica. Critério do programa.

## Trecho enterrado e cruzamento da escora (0.64.0)

- Apoio no topo da sapata: o momento na base é o do pé do pilar mais a força horizontal vezes a altura da sapata, como já era; o que mudou é que o pilar do montador agora desce até lá. Equilíbrio, sem norma nova.
- Pedestal de aço: concreto em pé de até 3,05 m entre a sapata e a placa de base, sem viga no alto. Antes, até 1,05 m. Critério do programa.
- Cruzamento da escora com os contraventos: um parafuso leva sozinho a soma das forças dos dois trechos da escora, porque a diagonal comprimida não conta. Corte, chapa fina e cantoneira pelas regras já
  usadas nas outras ligações. Critério do programa, a favor da segurança.
- Força que passa pela viga baldrame no deslizamento em conjunto: o que a sapata não segura sozinha com folga de 1,5. Critério do programa.

## Borda do concreto sob a força horizontal (0.67.0)

- Ruptura da borda, arrancamento por trás e barra de cisalhamento: ACI 318-19, 17.7.2, 17.7.3 e 17.11.3. O texto do ACI não foi consultado: as expressões vieram de fontes que as transcrevem. Resistência de um
  chumbador: a menor entre 7 (le/da)^0,2 √da √f'c c^1,5 e 9 √f'c c^1,5, em libras e polegadas, com le até 8 da. Em N, mm e MPa: 0,58 e 3,7, arredondados para baixo. Fontes:
  <https://skyciv.com/docs/skyciv-base-plate-design/base-plate-design-examples-for-shear/base-plate-design-example-aisc/>; os valores conferem com a tabela da Caltrans, BDM 5.51,
  <https://dot.ca.gov/-/media/dot-media/programs/engineering/documents/bridgedesignmemos/05/202108-bdm0551-a11y.pdf>.
- Duas filas: afastadas mais do que a distância da primeira à borda, a da frente leva a parte dela e a de trás precisa segurar tudo; juntas, a da frente leva tudo:
  <https://files.constantcontact.com/492f19c7901/ce1930bf-b722-4bee-bd8b-04d405c32519.pdf>, perguntas 6, 11 e 22.
- Barra de cisalhamento: 9 √f'c c^1,5, com a área 1,5 c para os lados e para baixo da ponta dela, menos a da própria barra: <https://www.structuremag.org/wp-content/uploads/2021/08/282109-C-StructuralAnchorage-Morgan.pdf>.
  Peça estreita e rasa, com c reduzido: exemplo de <https://asp.civilbay.com/18-manual/02-sample/Anchor_03/Anchor-03.htm>. O ACI pede quatro chumbadores com a barra; o programa aceita dois na base rotulada, e avisa que o
  pilar precisa de escora na montagem.
- Força ao longo da borda: resistência em dobro. Somada à que vai contra ela como √(F² + (F lateral / 2)²), critério do programa. Segurança do concreto: a mesma do cone (1,4 × 1,4). Concreto fissurado e sem contar
  armadura na borda.
- Corte com tração no concreto: expoente 5/3, só com os chumbadores levando o corte.
- Estribos do topo no lugar da borda: a tração neles é F (e/z + 1), com e até o meio dos 15 cm de cima e z de 0,85 da largura que trabalha (modelo do EN 1992-4 para armadura de chumbador, citado de memória). Três
  estribos nos 15 cm: a prática de contar só os três primeiros. Critério do programa.
- Barra em cruz: critério do programa. Até a 0.66.0 a conta usava a largura da chapa para a força nos dois sentidos, contra a segurança quando ela corre ao longo da chapa.
