#include "audit/Audit.h"
#include "audit/Sha256.h"

#include <gtest/gtest.h>

#include <chrono>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;
using namespace viga::audit;

namespace {
struct TempDir {
    fs::path path = fs::temp_directory_path() /
        ("viga_audit_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    TempDir() { fs::create_directories(path); }
    ~TempDir() { std::error_code ec; fs::remove_all(path, ec); }
};

Run makeRun(const std::string& test, const std::string& result,
            const std::string& commit = "abc", bool dirty = false) {
    return {"2026-01-01T00:00:00Z", test, "F-1", result, "", "0.1.0", commit, dirty, "teste", ""};
}

std::string slurp(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}
}

TEST(Audit, Sha256KnownVectors) {
    // Vetores do padrão FIPS 180-4.
    EXPECT_EQ(sha256(""), "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    EXPECT_EQ(sha256("abc"), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    EXPECT_EQ(sha256("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"),
              "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
}

TEST(Audit, AppendKeepsEarlierRuns) {
    TempDir d;
    const auto file = d.path / "runs.jsonl";
    appendRun(file, makeRun("T1", "FAIL"));
    const std::string before = slurp(file);
    appendRun(file, makeRun("T1", "PASS"));
    EXPECT_EQ(slurp(file).substr(0, before.size()), before);
    ASSERT_EQ(readRuns(file).size(), 2u);
    EXPECT_EQ(readRuns(file)[0].result, "FAIL");
    EXPECT_TRUE(verifyHistory(file).empty());
    EXPECT_THROW(appendRun(file, makeRun("T1", "OK")), std::invalid_argument);
}

TEST(Audit, JoinKeepsBothBuildsAndTheChain) {
    TempDir d;
    const auto base = d.path / "runs.jsonl";
    appendRun(base, makeRun("T1", "PASS"));
    const auto mine = d.path / "mine.jsonl";
    fs::copy_file(base, mine);
    appendRun(base, makeRun("T2", "PASS"));   // a outra compilação
    appendRun(mine, makeRun("T3", "FAIL"));   // esta
    const std::string before = slurp(base);
    joinHistory(base, mine);
    EXPECT_EQ(slurp(base).substr(0, before.size()), before);
    const auto runs = readRuns(base);
    ASSERT_EQ(runs.size(), 3u);
    EXPECT_EQ(runs[2].testId, "T3");
    EXPECT_TRUE(verifyHistory(base).empty());
    joinHistory(base, mine);                  // repetir não duplica
    EXPECT_EQ(readRuns(base).size(), 3u);
}

TEST(Audit, DetectsTampering) {
    TempDir d;
    const auto file = d.path / "runs.jsonl";
    appendRun(file, makeRun("T1", "FAIL"));
    appendRun(file, makeRun("T2", "PASS"));
    fs::copy_file(file, d.path / "original.jsonl");
    EXPECT_TRUE(preservesHistory(d.path / "original.jsonl", file));

    std::string text = slurp(file);
    text.replace(text.find("FAIL"), 4, "PASS");
    std::ofstream(file, std::ios::binary | std::ios::trunc) << text;
    EXPECT_FALSE(verifyHistory(file).empty());
    EXPECT_FALSE(preservesHistory(d.path / "original.jsonl", file));

    // Apagar a primeira linha também quebra a cadeia.
    const std::string original = slurp(d.path / "original.jsonl");
    std::ofstream(file, std::ios::binary | std::ios::trunc) << original.substr(original.find('\n') + 1);
    EXPECT_FALSE(verifyHistory(file).empty());
}

TEST(Audit, StatusRules) {
    const std::vector<std::string> ids = {"T1", "T2"};
    EXPECT_EQ(computeStatus(ids, {}), "NOT_TESTED");
    EXPECT_EQ(computeStatus(ids, {makeRun("T1", "PASS")}), "PARTIAL");
    EXPECT_EQ(computeStatus(ids, {makeRun("T1", "PASS"), makeRun("T2", "PASS")}), "PASS");
    EXPECT_EQ(computeStatus(ids, {makeRun("T1", "PASS"), makeRun("T2", "FAIL")}), "FAIL");
    EXPECT_EQ(computeStatus(ids, {makeRun("T1", "PASS", "a"), makeRun("T2", "PASS", "b")}), "PARTIAL");
    EXPECT_EQ(computeStatus(ids, {makeRun("T1", "PASS", "a", true), makeRun("T2", "PASS", "a", true)}), "PARTIAL");
    EXPECT_EQ(computeStatus(ids, {makeRun("T1", "BLOCKED")}), "BLOCKED");
    // Uma correção gera nova execução, que passa a valer.
    EXPECT_EQ(computeStatus({"T1"}, {makeRun("T1", "FAIL"), makeRun("T1", "PASS")}), "PASS");
}

TEST(Audit, RegistryRequiresTests) {
    const Json features = {{"features", {{{"id", "F-1"}}, {{"id", "F-2"}}}}};
    const Json catalog = {{"tests", {{{"id", "T1"}, {"featureId", "F-1"}}, {{"id", "T2"}, {"featureId", "F-9"}}}}};
    const auto problems = checkRegistry(features, catalog);
    ASSERT_EQ(problems.size(), 2u);
    EXPECT_NE(problems[0].find("T2"), std::string::npos);
    EXPECT_NE(problems[1].find("F-2"), std::string::npos);
}

TEST(Audit, FindsCataloguedTest) {
    // Regressão: no Windows o audit_tool não encontrava um teste cadastrado.
    const Json catalog = Json::parse(R"({"tests":[{"id":"T1"},{"id":"T-DIST-001"}]})");
    const std::string wanted = "T-DIST-001";
    ASSERT_NE(findTest(catalog, wanted), nullptr);
    EXPECT_EQ(findTest(catalog, wanted)->at("id").get<std::string>(), wanted);
    EXPECT_EQ(findTest(catalog, "T-X"), nullptr);
}
