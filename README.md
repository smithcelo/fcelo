# fcelo — SIGMA (análise de vigas e pórticos)

Programa de análise de vigas e pórticos planos para Windows, em C++20 e Qt 6: nós e
elementos no plano X-Y, materiais e seções, apoios, rótulas e liberações, cargas
(uniformes, triangulares, trapezoidais, pontuais, momentos), reações, DEC, DMF, DEN,
linha elástica e rotações. Análise linear, de segunda ordem (P-Delta), com grandes
deslocamentos e de flambagem; ligações semirrígidas e avisos na tela de flambagem,
tensão acima da resistência e flecha acima de L/n. Peso próprio e detalhamento de
vigas de concreto armado (NBR 6118:2023, sem a Emenda 1:2026), com barras
escalonadas, estribos, seção em qualquer ponto e diagramas coloridos pelo
aproveitamento. Não substitui a conferência de um engenheiro responsável.

Manual em `docs/uso.md`, compilação em `docs/build.md`, auditoria em `audit/`.
