# Compilação (desenvolvedores)

Requisitos: CMake 3.22+, compilador C++20, Qt 6.4+ (Widgets e Test).
GoogleTest e nlohmann/json são baixados pelo CMake se não estiverem instalados.

    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build --config Release
    ctest --test-dir build -C Release --output-on-failure

Para registrar as execuções na auditoria, com o código já commitado:

    build/viga_tests --audit-dir audit --evidence "descrição"
    build/audit_tool update audit
    build/audit_tool check audit

O pacote para Windows é gerado por `.github/workflows/windows.yml`.
