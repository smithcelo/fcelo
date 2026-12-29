#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>

// Leitura do "Compound File" da Microsoft (formato público MS-CFB): um arquivo com pastas e
// arquivos dentro, usado pelo Robot. Só lê, e confere cada posição: o arquivo vem de fora.
namespace viga::persistence {
class CompoundFile {
public:
    // Lança std::runtime_error se o conteúdo não for um arquivo desses, ou estiver danificado.
    explicit CompoundFile(std::vector<std::uint8_t> bytes);
    // Caminhos como "Pasta/Arquivo".
    std::vector<std::string> paths() const;
    bool has(const std::string& path) const { return streams_.count(path) > 0; }
    std::vector<std::uint8_t> read(const std::string& path) const;

private:
    struct Stream {
        std::uint32_t start = 0;
        std::uint64_t size = 0;
    };
    std::uint32_t u32(std::uint64_t at) const;
    std::uint16_t u16(std::uint64_t at) const;
    std::uint64_t sector(std::uint32_t index) const;
    std::vector<std::uint8_t> chain(std::uint32_t start, std::uint64_t limit) const;

    std::vector<std::uint8_t> bytes_, mini_;
    std::vector<std::uint32_t> fat_, miniFat_;
    std::uint64_t sectorSize_ = 512, miniSize_ = 64, cutoff_ = 4096;
    std::map<std::string, Stream> streams_;
};
}
