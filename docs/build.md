# Compilação (desenvolvedores)

Requisitos: CMake 3.22+, compilador C++20, Qt 6.4+ (Widgets e Test).
Eigen 3.4, GoogleTest e nlohmann/json são baixados pelo CMake se não estiverem instalados.

Organização: `src/core` (model, materials, sections, supports, loads, solver, results, units),
`src/persistence`, `src/visualization`, `src/ui`, `src/audit`; testes em `tests/` e os casos
de referência em `tests/beams/<caso>/`.

    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build --config Release
    ctest --test-dir build -C Release --output-on-failure

Para registrar as execuções na auditoria, com o código já commitado:

    build/viga_tests --audit-dir audit --evidence "descrição"
    build/audit_tool update audit
    build/audit_tool check audit

Com `--audit-dir`, os testes também gravam `audit/evidence/validacao.md`.

O pacote para Windows é gerado por `.github/workflows/windows.yml`, que só o publica se:

- não houver arquivo de desenvolvimento dentro dele, e todo programa de terceiros tiver assinatura válida;
- o Microsoft Defender não acusar nada (`tools/ci/defender.ps1`): com a proteção em tempo real e a consulta à
  nuvem ligadas, depois de provar que enxerga o arquivo de teste dos antivírus, arquivo por arquivo e no ZIP.

Isso não garante que o Defender de outro computador concorde: `SIGMA.exe` não tem assinatura digital, e um programa
novo e sem assinatura pode ser barrado por suspeita automática (nomes terminados em `!ml`).
