#include "audit/Audit.h"

#include "audit/Sha256.h"

#include <ctime>
#include <fstream>
#include <map>
#include <set>
#include <stdexcept>

namespace fs = std::filesystem;

namespace viga::audit {
namespace {
const std::string kGenesis(64, '0');

std::vector<std::string> readLines(const fs::path& file) {
    std::vector<std::string> lines;
    std::ifstream in(file, std::ios::binary);
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty()) lines.push_back(line);
    }
    return lines;
}

std::string dump(const Json& j) {
    return j.dump(-1, ' ', false, Json::error_handler_t::replace);
}
}

std::string utcNow() {
    const std::time_t t = std::time(nullptr);
    std::tm tm{};
#ifdef _WIN32
    gmtime_s(&tm, &t);
#else
    gmtime_r(&t, &tm);
#endif
    char buf[32];
    std::strftime(buf, sizeof buf, "%Y-%m-%dT%H:%M:%SZ", &tm);
    return buf;
}

bool isValidResult(const std::string& r) { return r == "PASS" || r == "FAIL" || r == "BLOCKED"; }

void appendRun(const fs::path& jsonl, const Run& r) {
    if (!isValidResult(r.result)) throw std::invalid_argument("resultado inválido: " + r.result);
    const auto lines = readLines(jsonl);
    const std::string prev = lines.empty() ? kGenesis : Json::parse(lines.back()).at("hash").get<std::string>();
    Json j = {{"timestamp", r.timestamp}, {"testId", r.testId}, {"featureId", r.featureId},
              {"result", r.result}, {"message", r.message}, {"version", r.version},
              {"commit", r.commit}, {"dirty", r.dirty}, {"environment", r.environment},
              {"evidence", r.evidence}, {"prevHash", prev}};
    j["hash"] = sha256(dump(j));
    std::ofstream out(jsonl, std::ios::binary | std::ios::app);
    out << dump(j) << '\n';
    if (!out) throw std::runtime_error("não foi possível gravar " + jsonl.string());
}

std::vector<std::string> verifyHistory(const fs::path& jsonl) {
    std::vector<std::string> problems;
    std::string prev = kGenesis;
    int n = 0;
    for (const auto& line : readLines(jsonl)) {
        ++n;
        const std::string where = "linha " + std::to_string(n) + ": ";
        try {
            Json j = Json::parse(line);
            const std::string hash = j.at("hash").get<std::string>();
            j.erase("hash");
            if (sha256(dump(j)) != hash) problems.push_back(where + "conteúdo não confere com o hash");
            if (j.at("prevHash").get<std::string>() != prev) problems.push_back(where + "cadeia interrompida");
            prev = hash;
        } catch (const std::exception& e) {
            problems.push_back(where + "JSON inválido (" + e.what() + ")");
        }
    }
    return problems;
}

bool preservesHistory(const fs::path& previous, const fs::path& current) {
    const auto a = readLines(previous);
    const auto b = readLines(current);
    if (a.size() > b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (a[i] != b[i]) return false;
    return true;
}

std::vector<Run> readRuns(const fs::path& jsonl) {
    std::vector<Run> runs;
    for (const auto& line : readLines(jsonl)) {
        const Json j = Json::parse(line);
        runs.push_back({j.at("timestamp"), j.at("testId"), j.at("featureId"), j.at("result"),
                        j.at("message"), j.at("version"), j.at("commit"), j.at("dirty"),
                        j.at("environment"), j.at("evidence")});
    }
    return runs;
}

void joinHistory(const fs::path& base, const fs::path& other) {
    const auto key = [](const Run& r) {
        return dump(Json::array({r.timestamp, r.testId, r.featureId, r.result, r.message, r.version,
                                 r.commit, r.dirty, r.environment, r.evidence}));
    };
    std::multiset<std::string> present;
    for (const auto& r : readRuns(base)) present.insert(key(r));
    for (const auto& r : readRuns(other)) {
        const auto found = present.find(key(r));
        if (found != present.end()) present.erase(found);
        else appendRun(base, r);
    }
}

std::string computeStatus(const std::vector<std::string>& testIds, const std::vector<Run>& runs) {
    if (testIds.empty() || runs.empty()) return "NOT_TESTED";
    std::map<std::string, const Run*> latest;  // última execução de cada teste
    for (const auto& r : runs)
        for (const auto& id : testIds)
            if (r.testId == id) latest[id] = &r;
    if (latest.empty()) return "NOT_TESTED";

    bool blocked = false;
    std::size_t passed = 0;
    std::set<std::string> commits;
    bool dirty = false;
    for (const auto& [id, r] : latest) {
        if (r->result == "FAIL") return "FAIL";
        if (r->result == "BLOCKED") blocked = true;
        if (r->result == "PASS") {
            ++passed;
            commits.insert(r->commit);
            dirty = dirty || r->dirty;
        }
    }
    if (passed == testIds.size() && commits.size() == 1 && !dirty) return "PASS";
    if (passed > 0) return "PARTIAL";
    return blocked ? "BLOCKED" : "NOT_TESTED";
}

Json readJson(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) throw std::runtime_error("arquivo não encontrado: " + file.string());
    return Json::parse(in);
}

void writeJson(const fs::path& file, const Json& value) {
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out << value.dump(2) << '\n';
    if (!out) throw std::runtime_error("não foi possível gravar " + file.string());
}

std::vector<std::string> checkRegistry(const Json& features, const Json& catalog) {
    std::vector<std::string> problems;
    std::set<std::string> featureIds, testIds;
    for (const auto& f : features.at("features"))
        if (!featureIds.insert(f.at("id")).second)
            problems.push_back("funcionalidade repetida: " + f.at("id").get<std::string>());
    std::set<std::string> covered;
    for (const auto& t : catalog.at("tests")) {
        const std::string id = t.at("id"), feature = t.at("featureId");
        if (!testIds.insert(id).second) problems.push_back("teste repetido: " + id);
        if (!featureIds.count(feature)) problems.push_back("teste sem funcionalidade: " + id);
        covered.insert(feature);
    }
    for (const auto& id : featureIds)
        if (!covered.count(id)) problems.push_back("funcionalidade sem teste: " + id);
    return problems;
}

const Json* findTest(const Json& catalog, const std::string& testId) {
    for (const auto& t : catalog.at("tests"))
        if (t.at("id").get<std::string>() == testId) return &t;
    return nullptr;
}

void updateFeatureStatus(const fs::path& dir) {
    Json features = readJson(dir / "feature_status.json");
    const Json catalog = readJson(dir / "test_catalog.json");
    const auto runs = readRuns(dir / "test_runs.jsonl");
    for (auto& f : features.at("features")) {
        std::vector<std::string> ids;
        for (const auto& t : catalog.at("tests"))
            if (t.at("featureId") == f.at("id")) ids.push_back(t.at("id"));
        const Run* last = nullptr;
        for (const auto& r : runs)
            if (r.featureId == f.at("id").get<std::string>()) last = &r;
        f["status"] = computeStatus(ids, runs);
        f["testIds"] = ids;
        f["lastRun"] = last ? Json(last->timestamp) : Json(nullptr);
        f["testedCommit"] = last ? Json(last->commit) : Json(nullptr);
    }
    writeJson(dir / "feature_status.json", features);
}
}
