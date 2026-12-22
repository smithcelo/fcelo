# Auditoria

Arquivos em `audit/`: `feature_status.json`, `test_catalog.json`,
`test_runs.jsonl` e `evidence/`.

## Estado de uma funcionalidade

Considera a última execução de cada teste associado, nesta ordem:

1. Alguma FAIL: **FAIL**.
2. Todos PASS, no mesmo commit e sem código alterado: **PASS**.
3. Algum PASS: **PARTIAL**.
4. Algum BLOCKED: **BLOCKED**.
5. Caso contrário: **NOT_TESTED**.

O estado nunca é digitado à mão: `audit_tool update` o calcula.

## Integridade

Cada linha do histórico guarda o hash da anterior. `audit_tool check` confere
a cadeia e, com um segundo argumento, que nenhuma linha antiga mudou. Isso
detecta alterações descuidadas, mas não impede reescrever o arquivo inteiro:
confira também os logs do GitHub Actions e o histórico do Git.

## Teste manual

    audit_tool record audit T-DIST-002 PASS "Windows 11" "quem testou" "" <commit do pacote>

O commit aparece no painel de mensagens do programa.
