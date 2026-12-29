#include "shortcut/package_builder.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <type_traits>

namespace shortcut {
namespace {

constexpr std::size_t kHeaderSize = 0xC00;
constexpr std::size_t kMediaUnit = 0x200;
constexpr std::size_t kIvfcBlock = 0x4000;
constexpr std::uint32_t kEmpty = 0xFFFFFFFF;

struct File {
    std::string name;
    Bytes data;
};

template <typename T>
    requires std::is_integral_v<T>
void append(Bytes& out, T value) {
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(&value);
    out.insert(out.end(), bytes, bytes + sizeof(T));
}

void append(Bytes& out, std::span<const std::uint8_t> data) {
    out.insert(out.end(), data.begin(), data.end());
}

template <typename T>
void store(Bytes& out, std::size_t offset, const T& value) {
    static_assert(std::is_trivially_copyable_v<T>);
    std::memcpy(out.data() + offset, &value, sizeof(T));
}

void pad(Bytes& out, std::size_t block) {
    out.resize((out.size() + block - 1) / block * block);
}

std::size_t align(std::size_t value, std::size_t to) {
    return (value + to - 1) / to * to;
}

Bytes toBytes(std::string_view text) {
    return {text.begin(), text.end()};
}

// --- RomFS: yalnız kök klasör ve içindeki dosyalar ---

std::uint32_t nameHash(std::string_view name) {
    std::uint32_t hash = 123456789; // üst klasör 0 (kök)
    for (const char c : name) {
        hash = (hash >> 5) | (hash << 27);
        hash ^= static_cast<std::uint8_t>(c);
    }
    return hash;
}

std::uint32_t hashBuckets(std::uint32_t entries) {
    if (entries < 3) {
        return 3;
    }
    return entries | 1; // 19'dan az giriş için
}

Bytes buildRomfs(const std::vector<File>& files) {
    constexpr std::uint64_t kHeader = 0x50;
    constexpr std::uint64_t kDataStart = 0x200;
    const std::uint32_t buckets = hashBuckets(static_cast<std::uint32_t>(files.size()));

    Bytes data;
    Bytes table;
    std::vector<std::uint32_t> fileHash(buckets, kEmpty);
    for (std::size_t i = 0; i < files.size(); ++i) {
        const auto& file = files[i];
        data.resize(align(data.size(), 0x10));
        const auto entry = static_cast<std::uint32_t>(table.size());
        const std::size_t next = entry + 0x20 + align(file.name.size(), 4);
        const std::uint32_t hash = nameHash(file.name);
        append(table, std::uint32_t{0});                                                        // üst klasör
        append(table, i + 1 < files.size() ? static_cast<std::uint32_t>(next) : kEmpty);        // kardeş
        append(table, static_cast<std::uint64_t>(data.size()));
        append(table, static_cast<std::uint64_t>(file.data.size()));
        append(table, fileHash[hash % buckets]);
        append(table, static_cast<std::uint32_t>(file.name.size()));
        append(table, toBytes(file.name));
        table.resize(next);
        fileHash[hash % buckets] = entry;
        append(data, file.data);
    }

    Bytes dirTable;
    append(dirTable, std::uint32_t{0});                       // üst
    append(dirTable, kEmpty);                                 // kardeş
    append(dirTable, kEmpty);                                 // alt klasör
    append(dirTable, files.empty() ? kEmpty : std::uint32_t{0}); // ilk dosya
    append(dirTable, kEmpty);                                 // aynı hash'teki sonraki
    append(dirTable, std::uint32_t{0});                       // ad uzunluğu
    std::vector<std::uint32_t> dirHash(3, kEmpty);
    dirHash[nameHash({}) % dirHash.size()] = 0;

    const std::uint64_t dirHashOffset = align(kDataStart + data.size(), 4);
    const std::uint64_t dirTableOffset = dirHashOffset + dirHash.size() * 4;
    const std::uint64_t fileHashOffset = dirTableOffset + dirTable.size();
    const std::uint64_t fileTableOffset = fileHashOffset + fileHash.size() * 4;

    Bytes out;
    for (const std::uint64_t value :
         {kHeader, dirHashOffset, std::uint64_t{dirHash.size() * 4}, dirTableOffset, std::uint64_t{dirTable.size()},
          fileHashOffset, std::uint64_t{fileHash.size() * 4}, fileTableOffset, std::uint64_t{table.size()}, kDataStart}) {
        append(out, value);
    }
    out.resize(kDataStart);
    append(out, data);
    out.resize(dirHashOffset);
    for (const auto value : dirHash) append(out, value);
    append(out, dirTable);
    for (const auto value : fileHash) append(out, value);
    append(out, table);
    return out;
}

// --- PFS0 ---

Bytes buildPfs0(const std::vector<File>& files) {
    Bytes table;
    Bytes names;
    std::uint64_t offset = 0;
    for (const auto& file : files) {
        append(table, offset);
        append(table, static_cast<std::uint64_t>(file.data.size()));
        append(table, static_cast<std::uint32_t>(names.size()));
        append(table, std::uint32_t{0});
        append(names, toBytes(file.name));
        names.push_back(0);
        offset += file.data.size();
    }
    pad(names, 0x20);

    Bytes out;
    append(out, std::uint32_t{0x30534650}); // PFS0
    append(out, static_cast<std::uint32_t>(files.size()));
    append(out, static_cast<std::uint32_t>(names.size()));
    append(out, std::uint32_t{0});
    append(out, table);
    append(out, names);
    for (const auto& file : files) {
        append(out, file.data);
    }
    return out;
}

Bytes hashBlocks(std::span<const std::uint8_t> data, std::size_t block, const Crypto& crypto) {
    Bytes out;
    for (std::size_t at = 0; at < data.size(); at += block) {
        append(out, crypto.sha256(data.subspan(at, std::min(block, data.size() - at))));
    }
    return out;
}

// --- NCA ---

class NcaWriter {
public:
    explicit NcaWriter(const Crypto& crypto) : m_crypto(crypto), m_out(kHeaderSize) {}

    void addPfs0(const std::vector<File>& files, std::uint32_t block) {
        const Bytes pfs0 = buildPfs0(files);
        const Bytes hashes = hashBlocks(pfs0, block, m_crypto);
        const std::size_t start = m_out.size();
        append(m_out, hashes);
        pad(m_out, kMediaUnit);
        const std::uint64_t dataOffset = m_out.size() - start;
        append(m_out, pfs0);

        Bytes fs = fsHeader(1, 2); // PFS0, HierarchicalSha256
        const std::size_t info = 8;
        store(fs, info, m_crypto.sha256(hashes));
        store(fs, info + 0x20, block);
        store(fs, info + 0x24, std::uint32_t{2});
        store(fs, info + 0x30, static_cast<std::uint64_t>(hashes.size()));
        store(fs, info + 0x38, dataOffset);
        store(fs, info + 0x40, static_cast<std::uint64_t>(pfs0.size()));
        finishSection(start, fs);
    }

    void addRomfs(const std::vector<File>& files) {
        std::array<Bytes, 6> level;
        std::array<std::uint64_t, 6> size{};
        level[5] = buildRomfs(files);
        size[5] = level[5].size();
        pad(level[5], kIvfcBlock);
        for (int i = 4; i >= 0; --i) {
            level[i] = hashBlocks(level[i + 1], kIvfcBlock, m_crypto);
            pad(level[i], kIvfcBlock);
            size[i] = level[i].size();
        }
        const std::size_t start = m_out.size();
        for (const auto& data : level) {
            append(m_out, data);
        }

        Bytes fs = fsHeader(0, 3); // RomFS, HierarchicalIntegrity
        const std::size_t info = 8;
        store(fs, info, std::uint32_t{0x43465649}); // IVFC
        store(fs, info + 4, std::uint32_t{0x20000});
        store(fs, info + 8, std::uint32_t{0x20});
        store(fs, info + 0xC, std::uint32_t{7});
        std::uint64_t logical = 0;
        for (std::size_t i = 0; i < level.size(); ++i) {
            const std::size_t at = info + 0x10 + i * 0x18;
            store(fs, at, logical);
            store(fs, at + 8, size[i]);
            store(fs, at + 0x10, std::uint32_t{14}); // log2(0x4000)
            logical += size[i];
        }
        store(fs, info + 0xC0, m_crypto.sha256(level[0]));
        finishSection(start, fs);
    }

    Nca finish(ContentType type, std::uint8_t headerType, std::uint64_t titleId) {
        store(m_out, 0x200, std::uint32_t{0x3341434E}); // NCA3
        store(m_out, 0x205, headerType);
        store(m_out, 0x208, static_cast<std::uint64_t>(m_out.size()));
        store(m_out, 0x210, titleId);
        store(m_out, 0x21C, std::uint32_t{0x000C1100});
        m_crypto.encryptHeader(std::span(m_out).first(kHeaderSize));
        const Hash hash = m_crypto.sha256(m_out);
        return {type, std::move(m_out), hash};
    }

private:
    static Bytes fsHeader(std::uint8_t fsType, std::uint8_t hashType) {
        Bytes fs(kMediaUnit);
        store(fs, 0, std::uint16_t{2});
        fs[2] = fsType;
        fs[3] = hashType;
        fs[4] = 1; // şifresiz
        return fs;
    }

    void finishSection(std::size_t start, const Bytes& fs) {
        pad(m_out, kMediaUnit);
        const std::size_t entry = 0x240 + m_section * 0x10;
        store(m_out, entry, static_cast<std::uint32_t>(start / kMediaUnit));
        store(m_out, entry + 4, static_cast<std::uint32_t>(m_out.size() / kMediaUnit));
        m_out[entry + 8] = 1;
        store(m_out, 0x280 + m_section * 0x20, m_crypto.sha256(fs));
        std::memcpy(m_out.data() + 0x400 + m_section * kMediaUnit, fs.data(), fs.size());
        ++m_section;
    }

    const Crypto& m_crypto;
    Bytes m_out;
    std::size_t m_section = 0;
};

// NcmContentInfo (0x18): kimlik, 48 bit boyut, tür.
void appendContentInfo(Bytes& out, const Nca& nca) {
    append(out, std::span(nca.hash).first(0x10));
    const auto size = static_cast<std::uint64_t>(nca.data.size());
    append(out, static_cast<std::uint32_t>(size));
    out.push_back(static_cast<std::uint8_t>(size >> 32));
    out.push_back(0); // öznitelik
    out.push_back(static_cast<std::uint8_t>(nca.type));
    out.push_back(0); // program sırası
}

// NcmApplicationMetaExtendedHeader (0x10)
void appendApplicationHeader(Bytes& out, std::uint64_t titleId) {
    append(out, titleId | 0x800);
    append(out, std::uint64_t{0}); // gereken sistem ve uygulama sürümü yok
}

void appendMetaHeader(Bytes& out, std::size_t contentCount, std::uint8_t storageId) {
    append(out, std::uint16_t{0x10}); // ek başlık boyutu
    append(out, static_cast<std::uint16_t>(contentCount));
    append(out, std::uint16_t{1});
    out.push_back(0);
    out.push_back(storageId);
}

} // namespace

Package build(const Input& input, const Crypto& crypto) {
    Package out;

    NcaWriter program(crypto);
    program.addPfs0({{"main", input.loaderMain}, {"main.npdm", input.loaderNpdm}}, 0x10000);
    // Yükleyici ilk açılışta bu iki dosyayı okur; yolda boşluk olabileceği
    // için argv tırnaklıdır.
    program.addRomfs({{"nextArgv", toBytes('"' + input.nroPath + '"')}, {"nextNroPath", toBytes(input.nroPath)}});
    out.ncas.push_back(program.finish(ContentType::Program, 0, input.titleId));

    NcaWriter control(crypto);
    control.addRomfs({{"control.nacp", input.nacp}, {"icon_AmericanEnglish.dat", input.icon}});
    out.ncas.push_back(control.finish(ContentType::Control, 2, input.titleId));

    Bytes cnmt;
    append(cnmt, input.titleId);
    append(cnmt, std::uint32_t{0}); // sürüm
    cnmt.push_back(0x80);           // Application
    cnmt.push_back(0);
    appendMetaHeader(cnmt, out.ncas.size(), input.storageId);
    cnmt.resize(0x20);
    appendApplicationHeader(cnmt, input.titleId);
    for (const auto& nca : out.ncas) {
        append(cnmt, nca.hash);
        appendContentInfo(cnmt, nca);
    }
    cnmt.resize(cnmt.size() + 0x20); // özet alanı

    char name[34];
    std::snprintf(name, sizeof(name), "Application_%016llx.cnmt", static_cast<unsigned long long>(input.titleId));
    NcaWriter meta(crypto);
    meta.addPfs0({{name, cnmt}}, 0x1000);
    Nca metaNca = meta.finish(ContentType::Meta, 1, input.titleId);

    appendMetaHeader(out.metaRecord, out.ncas.size() + 1, 0);
    appendApplicationHeader(out.metaRecord, input.titleId);
    appendContentInfo(out.metaRecord, metaNca);
    for (const auto& nca : out.ncas) {
        appendContentInfo(out.metaRecord, nca);
    }
    out.ncas.push_back(std::move(metaNca));
    return out;
}

} // namespace shortcut
