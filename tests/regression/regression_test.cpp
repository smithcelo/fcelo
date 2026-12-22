// Falhas já vistas que não podem voltar.
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <set>
#include <string>

// Entrada sem "gtest" interrompia a gravação do histórico, e um mesmo teste em
// duas entradas deixava uma delas sem registro.
TEST(Regression, CatalogEntriesDeclareUniqueGtest) {
    std::ifstream in(std::filesystem::path(VIGA_TESTS_DIR).parent_path() / "audit" / "test_catalog.json");
    ASSERT_TRUE(in);
    const auto catalog = nlohmann::json::parse(in);
    std::set<std::string> names;
    for (const auto& t : catalog.at("tests")) {
        const std::string id = t.at("id");
        ASSERT_TRUE(t.contains("gtest")) << id;
        if (t.at("gtest").is_string()) EXPECT_TRUE(names.insert(t.at("gtest").get<std::string>()).second) << id;
    }
}
