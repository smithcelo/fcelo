#pragma once
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <vector>

// Monta, em memória, um arquivo com as tabelas que o Robot grava (docs/importar_robot.md),
// para testar a importação sem pôr no repositório o arquivo de ninguém.
namespace viga::tests {
using Bytes = std::vector<std::uint8_t>;

template <class T> void put(Bytes& b, T value) {
    const auto* p = reinterpret_cast<const std::uint8_t*>(&value);
    b.insert(b.end(), p, p + sizeof(T));
}

// Um "Compound File" com as pastas e arquivos dados, em setores de 512 ou 4096 bytes.
inline Bytes compound(const std::map<std::string, Bytes>& files, std::size_t sector = 4096) {
    constexpr std::uint32_t kEnd = 0xFFFFFFFE, kFree = 0xFFFFFFFF, kFat = 0xFFFFFFFD;
    struct Entry {
        std::string name;
        int type = 0;
        std::uint32_t right = 0xFFFFFFFF, child = 0xFFFFFFFF, start = 0xFFFFFFFE;
        std::uint64_t size = 0;
        const Bytes* data = nullptr;
    };
    std::vector<Entry> entries{{"Root Entry", 5}};
    std::map<std::string, std::size_t> folders{{"", 0}};
    const auto link = [&entries](std::size_t folder, std::size_t id) {
        entries[id].right = entries[folder].child;  // irmãos em fila: uma árvore válida para leitura
        entries[folder].child = static_cast<std::uint32_t>(id);
    };
    const auto folder = [&](const std::string& path) {
        std::string walked;
        std::size_t at = 0, from = 0;
        while (from < path.size()) {
            const auto slash = path.find('/', from);
            const std::string name = path.substr(from, slash - from);
            walked += name + "/";
            if (!folders.count(walked)) {
                entries.push_back({name, 1});
                link(at, entries.size() - 1);
                folders[walked] = entries.size() - 1;
            }
            at = folders[walked];
            from = slash + 1;
        }
        return at;
    };
    for (const auto& [path, data] : files) {
        const auto slash = path.rfind('/');
        const std::size_t in = slash == std::string::npos ? 0 : folder(path.substr(0, slash + 1));
        entries.push_back({path.substr(slash == std::string::npos ? 0 : slash + 1), 2});
        entries.back().size = data.size(), entries.back().data = &data;
        link(in, entries.size() - 1);
    }
    Bytes body, mini;
    std::vector<std::uint32_t> fat, miniFat;
    const auto store = [&](const Bytes& data) {
        const auto first = static_cast<std::uint32_t>(fat.size());
        const std::size_t count = (data.size() + sector - 1) / sector;
        for (std::size_t i = 0; i < count; ++i) fat.push_back(i + 1 < count ? first + static_cast<std::uint32_t>(i) + 1 : kEnd);
        body.insert(body.end(), data.begin(), data.end());
        body.resize(fat.size() * sector);
        return count ? first : kEnd;
    };
    for (auto& e : entries) {
        if (!e.data || !e.size) continue;
        if (e.size >= 4096) {
            e.start = store(*e.data);
            continue;
        }
        e.start = static_cast<std::uint32_t>(miniFat.size());
        const std::size_t count = (e.size + 63) / 64;
        for (std::size_t i = 0; i < count; ++i) miniFat.push_back(i + 1 < count ? e.start + static_cast<std::uint32_t>(i) + 1 : kEnd);
        mini.insert(mini.end(), e.data->begin(), e.data->end());
        mini.resize(miniFat.size() * 64);
    }
    entries[0].start = store(mini), entries[0].size = mini.size();
    Bytes miniTable;
    for (auto v : miniFat) put(miniTable, v);
    while (miniTable.size() % sector) put(miniTable, kFree);
    const auto miniStart = store(miniTable);
    Bytes directory;
    for (const auto& e : entries) {
        const std::size_t base = directory.size();
        for (char c : e.name) put(directory, static_cast<std::uint16_t>(static_cast<unsigned char>(c)));
        directory.resize(base + 64);
        put(directory, static_cast<std::uint16_t>(2 * e.name.size() + 2));
        directory.push_back(static_cast<std::uint8_t>(e.type)), directory.push_back(1);
        put(directory, kFree), put(directory, e.right), put(directory, e.child);
        directory.resize(base + 116);
        put(directory, e.start), put(directory, e.size);
    }
    const auto directoryStart = store(directory);
    std::size_t tables = 1;
    while (tables * sector / 4 < fat.size() + tables) ++tables;
    const auto fatStart = static_cast<std::uint32_t>(fat.size());
    for (std::size_t i = 0; i < tables; ++i) fat.push_back(kFat);
    while (fat.size() % (sector / 4)) fat.push_back(kFree);

    Bytes out{0xD0, 0xCF, 0x11, 0xE0, 0xA1, 0xB1, 0x1A, 0xE1};
    out.resize(24);
    put<std::uint16_t>(out, 0x3E), put<std::uint16_t>(out, sector == 4096 ? 4 : 3), put<std::uint16_t>(out, 0xFFFE);
    put<std::uint16_t>(out, sector == 4096 ? 12 : 9), put<std::uint16_t>(out, 6);
    out.resize(44);
    put(out, static_cast<std::uint32_t>(tables)), put(out, directoryStart);
    out.resize(56);
    put<std::uint32_t>(out, 4096), put(out, miniStart), put<std::uint32_t>(out, 1), put(out, kEnd), put<std::uint32_t>(out, 0);
    for (std::size_t i = 0; i < 109; ++i) put(out, i < tables ? fatStart + static_cast<std::uint32_t>(i) : kFree);
    out.resize(sector);
    out.insert(out.end(), body.begin(), body.end());
    for (auto v : fat) put(out, v);
    return out;
}

// O pórtico que foi calculado no Robot: 2 × 2 vãos de 4 m, 3 andares de 3 m, pilares 20 × 30 e
// vigas 20 × 50, C30, engastes e peso próprio. Os campos podem ser trocados antes de files().
struct RobotSample {
    std::map<std::string, Bytes> extra;  // tabelas a mais ou no lugar das padrão
    std::string columnName = "B R20x30", beamName = "B R20x50", supportName = "Engastado";
    std::uint16_t supportFlag = 0x4100;
    std::vector<double> column{0.06, 0.05, 0.05, 0.0004698354177801627, 0.00045, 0.0002, 0.2, 0.3};
    std::vector<double> beam{0.1, 1.0 / 12, 1.0 / 12, 0.0009974700153116028, 0.2 * 0.125 / 12, 0.5 * 0.008 / 12, 0.2, 0.5};
    std::string frame = "RV6STR/", library = "RV6STR.003/";
    int turnedRow = -1;

    static Bytes table(std::size_t width, const Bytes& rows) {
        Bytes out;
        put<std::uint16_t>(out, 0x32), put(out, static_cast<std::uint16_t>(width)), put<std::uint32_t>(out, 0x20);
        put(out, static_cast<std::uint32_t>(rows.size() / width));
        out.resize(32);
        out.insert(out.end(), rows.begin(), rows.end());
        return out;
    }
    template <class T> static Bytes column_(const std::vector<T>& values, std::size_t width = sizeof(T)) {
        Bytes rows;
        for (T v : values) put(rows, v);
        return table(width, rows);
    }
    static void names(std::map<std::string, Bytes>& out, const std::string& path, const std::vector<std::string>& list) {
        Bytes where, text;
        for (const auto& name : list) {
            put<std::int32_t>(where, 48), put(where, static_cast<std::int32_t>(text.size() + 1));
            put(where, static_cast<std::int32_t>(2 * name.size())), put<std::int32_t>(where, 0);
            for (char c : name) put(text, static_cast<std::uint16_t>(static_cast<unsigned char>(c)));
        }
        out[path + "ATR"] = table(16, where), out[path + "NAM"] = table(1, text);
    }
    // Número do nó na posição (i, j, k); o de número mais alto fica na primeira linha, para separar
    // o que é linha do que é número.
    static int node(int i, int j, int k) { return 100 + 16 * k + 4 * j + i; }

    std::map<std::string, Bytes> files() const {
        std::map<std::string, Bytes> out;
        std::vector<std::int32_t> numbers{77}, supports, label;  // a linha 1 está livre, com lixo
        Bytes places;
        for (double v : {1e300, -1e300, 5.0}) put(places, v);
        std::map<int, int> row;
        for (int k = 3; k >= 0; --k)
            for (int j = 0; j < 3; ++j)
                for (int i = 0; i < 3; ++i) {
                    numbers.push_back(node(i, j, k));
                    row[numbers.back()] = static_cast<int>(numbers.size());
                    put(places, 4.0 * i), put(places, 4.0 * j), put(places, 3.0 * k);
                    if (!k) supports.push_back(row[numbers.back()]), supports.push_back(0), label.push_back(5);
                }
        out[frame + "NDNUM"] = column_(numbers), out[frame + "NDNUM.SBI"] = column_<std::uint32_t>({1, 0});
        out[frame + "NDCOR"] = table(24, places);
        std::vector<std::int32_t> bars, ends, sections;
        std::vector<std::int16_t> kinds;
        const auto bar = [&](int number, int a, int b, int section, int kind = 0) {
            bars.push_back(number), ends.push_back(row[a]), ends.push_back(row[b]), sections.push_back(section);
            kinds.push_back(static_cast<std::int16_t>(kind));
        };
        int next = 0;
        for (int j = 0; j < 3; ++j)
            for (int i = 0; i < 3; ++i) {
                if (i == 2 && j == 2) {  // um pilar inteiro, e depois os pedaços dele
                    bar(++next, node(i, j, 0), node(i, j, 3), 1);
                    for (int k = 0; k < 3; ++k) bar(200 + k, node(i, j, k), node(i, j, k + 1), 1);
                } else
                    for (int k = 0; k < 3; ++k) bar(++next, node(i, j, k), node(i, j, k + 1), 1);
            }
        for (int k = 1; k <= 3; ++k)
            for (int j = 0; j < 3; ++j)
                for (int i = 0; i < 2; ++i) {
                    bar(++next, node(i, j, k), node(i + 1, j, k), 2);
                    bar(++next, node(j, i + 1, k), node(j, i, k), 2);  // ao contrário
                }
        bar(300, node(0, 0, 0), node(0, 0, 0), 0, 1000);  // excluída
        out[frame + "ELNUM"] = column_(bars), out[frame + "ELTYP"] = column_(kinds), out[frame + "ELA01"] = column_(sections);
        out[frame + "ELDAT"] = column_(ends, 8);
        std::vector<double> turns(bars.size(), 0.0);
        if (turnedRow >= 0) turns[static_cast<std::size_t>(turnedRow)] = 0.5;
        out[frame + "ELANG"] = column_(turns);
        out[frame + "SUREC"] = column_(supports, 8), out[frame + "SUREC.LBL"] = column_(label);
        out[frame + "SBREC.LBL"] = column_<std::int32_t>({3, 4});
        // Cargas: a linha do peso próprio e a do caso.
        std::vector<double> dead(32, 0.0);
        dead[2] = -1, dead[3] = 1, dead[14] = 7, dead[15] = 1;
        out[frame + "LDREC"] = column_(dead, 128), out[frame + "LDTYP"] = column_<std::int16_t>({7, 0});
        out[frame + "LDNUM"] = column_<std::int32_t>({0, 1}), out[frame + "LDNUM.SBI"] = column_<std::uint32_t>({1});

        names(out, library + "Lnm", {"standard", "C30", columnName, beamName, supportName});
        out[library + "LBREC"] = column_<std::int32_t>({1, 1, 1, 2, 1});
        std::vector<double> shapes = column;
        shapes.resize(16);
        shapes.insert(shapes.end(), beam.begin(), beam.end());
        shapes.resize(32);
        out[library + "SBMEC"] = column_(shapes, 128), out[library + "SBRC1"] = column_<std::int32_t>({1, 1, 1, 2, 2, 1}, 12);
        out[library + "MADAT"] = column_<double>({27e9, 11.25e9, 0.2, 1e-5, 25e3, 30e6}, 48);
        names(out, library + "MSNe", {"C30"});
        out[library + "SUFLG"] = column_<std::uint16_t>({supportFlag});
        out[library + "SUELA"] = table(48, Bytes(48)), out[library + "SUANG"] = table(24, Bytes(24)), out[library + "SURC1"] = table(48, Bytes(48));
        for (const auto& [path, data] : extra) out[path] = data;
        return out;
    }
};
}
