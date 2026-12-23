// Uso:
//   audit_tool check  <pasta_audit> [historico_anterior.jsonl]
//   audit_tool update <pasta_audit>
//   audit_tool join   <pasta_audit> <historico_de_outra_execucao.jsonl>
//   audit_tool record <pasta_audit> <testId> <PASS|FAIL|BLOCKED> <ambiente> <evidencia> [mensagem] [commit]
#include "BuildInfo.h"
#include "audit/Audit.h"

#include <iostream>

using namespace viga::audit;

int main(int argc, char** argv) {
    try {
        if (argc < 3) {
            std::cerr << "uso: audit_tool check|update|record <pasta_audit> ...\n";
            return 2;
        }
        const std::string cmd = argv[1];
        const std::filesystem::path dir = argv[2];
        if (cmd == "check") {
            auto problems = checkRegistry(readJson(dir / "feature_status.json"),
                                          readJson(dir / "test_catalog.json"));
            for (const auto& p : verifyHistory(dir / "test_runs.jsonl")) problems.push_back(p);
            if (argc > 3 && !preservesHistory(argv[3], dir / "test_runs.jsonl"))
                problems.push_back("linhas antigas do histórico foram alteradas ou removidas");
            for (const auto& p : problems) std::cerr << p << '\n';
            return problems.empty() ? 0 : 1;
        }
        if (cmd == "join" && argc > 3) {
            joinHistory(dir / "test_runs.jsonl", argv[3]);
            return 0;
        }
        if (cmd == "update") {
            updateFeatureStatus(dir);
            return 0;
        }
        if (cmd == "record" && argc >= 7) {
            const std::string testId = argv[3];
            const Json catalog = readJson(dir / "test_catalog.json");
            if (const Json* t = findTest(catalog, testId)) {
                // O commit informado vale para testes manuais de um pacote já gerado.
                const bool given = argc > 8;
                appendRun(dir / "test_runs.jsonl",
                          {utcNow(), testId, t->at("featureId"), argv[4], argc > 7 ? argv[7] : "",
                           viga::build::kVersion, given ? argv[8] : viga::build::kCommit,
                           given ? false : viga::build::kDirty, argv[5], argv[6]});
                return 0;
            }
            std::cerr << "teste não cadastrado: " << testId << '\n';
            return 1;
        }
        std::cerr << "comando inválido\n";
        return 2;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
