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
