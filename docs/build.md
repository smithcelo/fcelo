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

O pacote para Windows é gerado por `.github/workflows/windows.yml`, que só o publica se a
varredura do Microsoft Defender não encontrar ameaças.
