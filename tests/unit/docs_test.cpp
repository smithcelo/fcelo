#include "BuildInfo.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

TEST(Docs, ManualMatchesProgramVersion) {
    std::ifstream in(std::filesystem::path(VIGA_TESTS_DIR).parent_path() / "docs" / "uso.md");
    const std::string text{std::istreambuf_iterator<char>(in), {}};
    EXPECT_NE(text.find(std::string("Análise de Vigas ") + viga::build::kVersion), std::string::npos);
    for (const char* topic : {"Apoio", "Calcular (F5)", "DEC (2)", "DMF (3)"})
        EXPECT_NE(text.find(topic), std::string::npos) << topic;
}
