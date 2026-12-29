# Arquivos do Robot (.rtd e .rtb)

Como o SIGMA lê os projetos do Autodesk Robot Structural Analysis. O formato não é publicado. O que está
aqui foi decifrado de um arquivo real (Robot 2027, versão de arquivo 40.0) e conferido pelos resultados
que o próprio Robot gravou nele. Código: `src/persistence/CompoundFile` e `src/persistence/RobotFile`.

## O recipiente

É um Compound File da Microsoft (formato público, MS-CFB), com setores de 4096 bytes. Interessam duas pastas:
a da estrutura (tem `NDCOR`; `RV6STR`) e a das bibliotecas (tem `LBREC`; `RV6STR.003` no .rtd e `RV6STR.002`
no .rtb, por isso são achadas pelo conteúdo).

Cada tabela tem 32 bytes de cabeçalho: `u16 0x32`, `u16` tamanho da linha, `u32 0x20`, `u32` número de linhas,
e depois as linhas. A tabela de mesmo nome com `.SBI`, se houver, tem um bit por linha: 1 = livre (com lixo).
Os valores estão em SI (m, N, Pa).

| Tabela | Conteúdo |
|---|---|
| `NDNUM`, `NDCOR` | número do nó; X, Y, Z |
| `ELNUM`, `ELDAT`, `ELTYP` | número interno da barra; linhas dos dois nós, a partir de 1; tipo (0 = barra, 1000 = excluída) |
| `ELA01`, `ELANG` | linha em `SBREC.LBL`; giro da seção (só se sabe que existe: a unidade não foi conferida) |
| `OFDAT/OBNUM`, `OBTYP`, `OBA00` | número da barra na tela; tipo do objeto (7 = barra); linha em `ELNUM` |
| `SBREC.LBL`, `SUREC.LBL` | etiqueta da seção; do apoio |
| `SUREC` | linha do nó apoiado |
| `LnmATR`, `LnmNAM` | nome de cada etiqueta (início a partir de 1 e bytes; texto UTF-16) |
| `LBREC` | linha da etiqueta na biblioteca do seu tipo |
| `SBMEC` | A, Ay, Az, J, Iy, Iz, largura, altura... |
| `SBRC1` | 3º número: linha do material |
| `MADAT` | E, G, ν, dilatação, peso específico, resistência |
| `SUFLG`, `SUELA`, `SUANG`, `SURC1` | tipo do apoio (0x4100 = engaste), molas, inclinação |
| `LDTYP`, `LDREC`, `LDNUM` | tipo da carga (7 = peso próprio), valores; número do caso |

Uma barra que passa por nós intermediários aparece inteira e também em pedaços, que o Robot cria ao calcular.
A importação corta cada barra nos nós por onde ela passa e conta cada trecho uma vez.

## Conferência

Pórtico de 2 × 2 vãos de 4 m e 3 andares de 3 m, pilares 20 × 30, vigas 20 × 50, C30 com E = 27 GPa, engastado,
só com peso próprio, em análise linear. O Robot gravou reações, deslocamentos (`LRCOR`) e esforços nas pontas
(`LRMEC`). Nos 9 apoios, 36 nós e 63 trechos, o SIGMA dá os mesmos valores, com diferença menor que 0,001%.
Alguns estão no teste `RobotImport.ResultsMatchTheOnesRobotSaved`.

Essa conferência não cobre vento, torção, lajes, 2ª ordem nem combinações: a estrutura não tinha nada disso.

## O que ainda não se lê

Vira aviso na importação, com os números das barras ou nós: cargas que não sejam o peso próprio da estrutura
toda, combinações, lajes e paredes, rótulas na ponta das barras, excentricidades, giro da seção e apoios que não
sejam engaste (entram pelo nome, ou como engaste). Seções que não são retangulares nem circulares vêm com a área
e as inércias. A resistência do concreto à tração não está no arquivo: é calculada pela NBR 6118.
