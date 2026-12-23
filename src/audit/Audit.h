#pragma once
#include <filesystem>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

// Registro de auditoria. Não depende da interface gráfica.
namespace viga::audit {

using Json = nlohmann::ordered_json;

struct Run {
    std::string timestamp;    // ISO 8601, UTC
    std::string testId;
    std::string featureId;
    std::string result;       // PASS, FAIL ou BLOCKED
    std::string message;
    std::string version;
    std::string commit;
    bool dirty = false;       // código alterado em relação ao commit
    std::string environment;
    std::string evidence;
};

std::string utcNow();
bool isValidResult(const std::string& result);

// Acrescenta uma linha encadeada (hash da anterior). Nunca reescreve linhas.
void appendRun(const std::filesystem::path& jsonl, const Run& run);

// Lista de problemas na cadeia de hashes; vazia se íntegra.
std::vector<std::string> verifyHistory(const std::filesystem::path& jsonl);

// Verdadeiro se `previous` for um prefixo, linha a linha, de `current`.
bool preservesHistory(const std::filesystem::path& previous, const std::filesystem::path& current);

std::vector<Run> readRuns(const std::filesystem::path& jsonl);

// Anexa a `base` as execuções de `other` que ela ainda não tem, encadeando de novo.
// Serve para duas compilações que gravaram o histórico ao mesmo tempo: nada é apagado.
void joinHistory(const std::filesystem::path& base, const std::filesystem::path& other);

// Estado de uma funcionalidade a partir dos seus testes e do histórico.
std::string computeStatus(const std::vector<std::string>& testIds, const std::vector<Run>& runs);

Json readJson(const std::filesystem::path& file);
void writeJson(const std::filesystem::path& file, const Json& value);

// Problemas de cadastro: funcionalidade sem teste, teste órfão, IDs repetidos.
std::vector<std::string> checkRegistry(const Json& features, const Json& catalog);

// Cadastro do teste no catálogo, ou nullptr se não existir.
const Json* findTest(const Json& catalog, const std::string& testId);

// Recalcula os campos de estado de feature_status.json.
void updateFeatureStatus(const std::filesystem::path& auditDir);
}
