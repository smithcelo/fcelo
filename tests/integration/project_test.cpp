#include "persistence/ProjectSerializer.h"

#include <gtest/gtest.h>

using namespace viga::persistence;

namespace {
const std::filesystem::path kExample = std::filesystem::path(VIGA_TESTS_DIR) / "integration" / "exemplo.viga";

std::string errorOf(const std::string& text) {
    try { fromJson(text); } catch (const std::exception& e) { return e.what(); }
    return "";
}
std::string replace(std::string s, const std::string& a, const std::string& b) {
    s.replace(s.find(a), a.size(), b);
    return s;
}
}

TEST(Project, SaveAndLoadRoundTrip) {
    Project p = load(kExample);
    ASSERT_EQ(p.model.nodes().size(), 3u);
    ASSERT_EQ(p.model.elements().size(), 2u);
    p.snap = {false, 0.25};
    const auto file = std::filesystem::temp_directory_path() / u8"viga_teste_ç.viga";
    save(file, p);
    save(file, p);  // substituir um arquivo existente
    const Project again = load(file);
    std::filesystem::remove(file);
    EXPECT_EQ(again.model, p.model);
    EXPECT_FALSE(again.snap.enabled);
    EXPECT_DOUBLE_EQ(again.snap.spacing, 0.25);
}

TEST(Project, KeepsUnknownFields) {
    std::string text = toJson(load(kExample));
    text = replace(text, "\"format\"", "\"autor\": \"x\",\n  \"format\"");
    text = replace(text, "\"x\": 4.0", "\"rotulo\": \"meio\",\n      \"x\": 4.0");
    const std::string out = toJson(fromJson(text));
    EXPECT_NE(out.find("\"autor\": \"x\""), std::string::npos);
    EXPECT_NE(out.find("\"rotulo\": \"meio\""), std::string::npos);
}

TEST(Project, RejectsBadFilesWithClearMessage) {
    const std::string good = toJson(load(kExample));
    EXPECT_NE(errorOf("{{{").find("JSON"), std::string::npos);
    EXPECT_NE(errorOf("{}").find("não é um projeto"), std::string::npos);
    EXPECT_NE(errorOf(replace(good, "\"3.2\"", "\"12.0\"")).find("incompatível"), std::string::npos);
    EXPECT_NE(errorOf(replace(good, "\"x\": 4.0", "\"x\": \"4\"")).find("inválido"), std::string::npos);
    EXPECT_NE(errorOf(replace(good, "\"x\": 4.0", "\"x\": 10.0")).find("Geometria inválida"), std::string::npos);
    EXPECT_EQ(errorOf(replace(good, "\"3.2\"", "\"3.7\"")), "");
}
