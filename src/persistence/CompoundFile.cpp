#include "persistence/CompoundFile.h"

#include <algorithm>
#include <array>
#include <functional>
#include <set>
#include <stdexcept>

namespace viga::persistence {
namespace {
constexpr std::uint32_t kLastSector = 0xFFFFFFFA;  // acima disto são marcas, não setores
constexpr std::uint32_t kNone = 0xFFFFFFFF;
[[noreturn]] void damaged() { throw std::runtime_error("O arquivo está danificado ou incompleto."); }

// Nomes em UTF-16 para UTF-8; os do Robot são todos do alfabeto latino.
std::string narrow(const std::u16string& text) {
    std::string out;
    for (const char16_t c : text) {
        if (c < 0x80) out += static_cast<char>(c);
        else if (c < 0x800) out += static_cast<char>(0xC0 | (c >> 6)), out += static_cast<char>(0x80 | (c & 0x3F));
        else out += '?';
    }
    return out;
}
}

std::uint32_t CompoundFile::u32(std::uint64_t at) const {
    if (at + 4 > bytes_.size()) damaged();
    return static_cast<std::uint32_t>(bytes_[at]) | static_cast<std::uint32_t>(bytes_[at + 1]) << 8 |
           static_cast<std::uint32_t>(bytes_[at + 2]) << 16 | static_cast<std::uint32_t>(bytes_[at + 3]) << 24;
}

std::uint16_t CompoundFile::u16(std::uint64_t at) const {
    if (at + 2 > bytes_.size()) damaged();
    return static_cast<std::uint16_t>(bytes_[at] | bytes_[at + 1] << 8);
}

std::uint64_t CompoundFile::sector(std::uint32_t index) const { return (std::uint64_t{index} + 1) * sectorSize_; }

std::vector<std::uint8_t> CompoundFile::chain(std::uint32_t start, std::uint64_t limit) const {
    std::vector<std::uint8_t> out;
    std::size_t steps = 0;
    for (std::uint32_t at = start; at < kLastSector && out.size() < limit; at = fat_[at]) {
        if (at >= fat_.size() || ++steps > fat_.size()) damaged();
        const std::uint64_t from = sector(at);
        if (from >= bytes_.size()) damaged();
        // O último setor do arquivo pode vir cortado.
        const std::uint64_t to = std::min<std::uint64_t>(from + sectorSize_, bytes_.size());
        out.insert(out.end(), bytes_.begin() + static_cast<std::ptrdiff_t>(from), bytes_.begin() + static_cast<std::ptrdiff_t>(to));
        out.resize(steps * sectorSize_);
    }
    return out;
}

CompoundFile::CompoundFile(std::vector<std::uint8_t> bytes) : bytes_(std::move(bytes)) {
    constexpr std::array<std::uint8_t, 8> signature{0xD0, 0xCF, 0x11, 0xE0, 0xA1, 0xB1, 0x1A, 0xE1};
    if (bytes_.size() < 512 || !std::equal(signature.begin(), signature.end(), bytes_.begin()))
        throw std::runtime_error("Este arquivo não é do Robot (.rtd ou .rtb).");
    const int shift = u16(30), miniShift = u16(32);
    if ((shift != 9 && shift != 12) || miniShift != 6) damaged();
    sectorSize_ = std::uint64_t{1} << shift, miniSize_ = 64, cutoff_ = u32(56);

    // Onde está a tabela de setores: os 109 primeiros no cabeçalho, o resto encadeado.
    const std::uint64_t whole = bytes_.size() / sectorSize_ + 1;
    std::vector<std::uint32_t> tables;
    for (int i = 0; i < 109; ++i) tables.push_back(u32(76 + 4 * i));
    std::uint64_t turns = 0;
    for (std::uint32_t at = u32(68); at < kLastSector;) {
        if (++turns > whole) damaged();
        const std::uint64_t from = sector(at), entries = sectorSize_ / 4 - 1;
        for (std::uint64_t i = 0; i < entries; ++i) tables.push_back(u32(from + 4 * i));
        at = u32(from + 4 * entries);
    }
    for (const std::uint32_t table : tables) {
        if (table >= kLastSector) continue;
        if (fat_.size() > 2 * whole + sectorSize_) damaged();
        for (std::uint64_t i = 0; i < sectorSize_ / 4; ++i) fat_.push_back(u32(sector(table) + 4 * i));
    }

    const auto directory = chain(u32(48), bytes_.size());
    const auto at32 = [&directory](std::size_t at) {
        return static_cast<std::uint32_t>(directory[at]) | static_cast<std::uint32_t>(directory[at + 1]) << 8 |
               static_cast<std::uint32_t>(directory[at + 2]) << 16 | static_cast<std::uint32_t>(directory[at + 3]) << 24;
    };
    const std::size_t count = directory.size() / 128;
    if (!count) damaged();
    const auto minis = chain(u32(60), bytes_.size());
    for (std::size_t i = 0; i + 4 <= minis.size(); i += 4)
        miniFat_.push_back(static_cast<std::uint32_t>(minis[i]) | static_cast<std::uint32_t>(minis[i + 1]) << 8 |
                           static_cast<std::uint32_t>(minis[i + 2]) << 16 | static_cast<std::uint32_t>(minis[i + 3]) << 24);
    mini_ = chain(at32(116), bytes_.size());

    // Cada pasta é uma árvore de irmãos; a pilha evita recursão funda num arquivo estranho.
    std::set<std::uint32_t> seen;
    std::vector<std::pair<std::uint32_t, std::string>> open{{at32(76), ""}};
    while (!open.empty()) {
        const auto [id, folder] = open.back();
        open.pop_back();
        if (id == kNone) continue;
        if (id >= count || !seen.insert(id).second) damaged();
        const std::size_t base = std::size_t{id} * 128;
        const int length = std::min(directory[base + 64] | directory[base + 65] << 8, 64) / 2 - 1;
        std::u16string name;
        for (int i = 0; i < length; ++i)
            name += static_cast<char16_t>(directory[base + 2 * static_cast<std::size_t>(i)] |
                                          directory[base + 2 * static_cast<std::size_t>(i) + 1] << 8);
        const std::string path = folder + narrow(name);
        open.push_back({at32(base + 68), folder});
        open.push_back({at32(base + 72), folder});
        const int type = directory[base + 66];
        if (type == 1) open.push_back({at32(base + 76), path + "/"});
        if (type == 2) {
            std::uint64_t size = at32(base + 120);
            if (sectorSize_ == 4096) size |= std::uint64_t{at32(base + 124)} << 32;
            streams_[path] = {at32(base + 116), size};
        }
    }
}

std::vector<std::string> CompoundFile::paths() const {
    std::vector<std::string> out;
    for (const auto& [path, stream] : streams_) out.push_back(path);
    return out;
}

std::vector<std::uint8_t> CompoundFile::read(const std::string& path) const {
    const auto found = streams_.find(path);
    if (found == streams_.end()) throw std::runtime_error("Falta a parte \"" + path + "\" no arquivo.");
    const auto [start, size] = found->second;
    if (size > bytes_.size()) damaged();
    std::vector<std::uint8_t> out;
    if (size >= cutoff_) out = chain(start, size);
    else {
        std::size_t steps = 0;
        for (std::uint32_t at = start; at < kLastSector && out.size() < size; at = miniFat_[at]) {
            const std::uint64_t from = at * miniSize_;
            if (at >= miniFat_.size() || ++steps > miniFat_.size() || from + miniSize_ > mini_.size()) damaged();
            out.insert(out.end(), mini_.begin() + static_cast<std::ptrdiff_t>(from),
                       mini_.begin() + static_cast<std::ptrdiff_t>(from + miniSize_));
        }
    }
    if (out.size() < size) damaged();
    out.resize(size);
    return out;
}
}
