// Testler ve önizleme için NSZ/XCZ ve XCI üretir. Sıkıştırma gerçek zstd ile
// yapılır; yalnız AES yerine sahte konsolun akış şifresi kullanılır.
#pragma once

#include "tests/fake_target.hpp"

#include <zstd.h>

namespace fake {

struct NczOptions {
    int blockExponent = 0; // 0: tek parça akış
    std::uint64_t firstSection = 0x4000;
};

inline Bytes compress(const std::uint8_t* data, std::size_t size) {
    Bytes out(ZSTD_compressBound(size));
    out.resize(ZSTD_compress(out.data(), out.size(), data, size, 3));
    return out;
}

// Üç bölüm: şifreli, düz, şifreli. Sınırlar tampon ve blok sınırlarına denk gelmez.
inline Bytes makeNcz(const Bytes& nca, NczOptions options = {}) {
    const std::uint64_t part = (nca.size() - 0x4000) / 3 / 16 * 16, middle = 0x4000 + part, last = middle + part;
    const std::uint64_t bounds[]{options.firstSection, middle, last, nca.size()};
    Bytes plain = nca;
    Bytes out(nca.begin(), nca.begin() + 0x4000);
    for (const char c : std::string_view("NCZSECTN")) out.push_back(static_cast<std::uint8_t>(c));
    put(out, std::uint64_t{3});
    for (std::size_t i = 0; i < 3; ++i) {
        const std::uint64_t size = bounds[i + 1] - bounds[i];
        const bool encrypted = i != 1;
        Target::Key key{}, counter{};
        key[0] = static_cast<std::uint8_t>(i + 1);
        counter[0] = static_cast<std::uint8_t>(0x40 + i);
        counter[15] = 0xEE; // alt yarı yok sayılır, yerden hesaplanır
        put(out, bounds[i]);
        put(out, size);
        put(out, std::uint64_t{encrypted ? 3U + i / 2 : 1U});
        put(out, std::uint64_t{0});
        out.insert(out.end(), key.begin(), key.end());
        out.insert(out.end(), counter.begin(), counter.end());
        if (encrypted) {
            for (int b = 0; b < 8; ++b) counter[8 + b] = static_cast<std::uint8_t>(bounds[i] >> 4 >> (56 - b * 8));
            FakeCtr(key, counter).crypt(plain.data() + bounds[i], size);
        }
    }
    const std::uint8_t* body = plain.data() + 0x4000;
    const std::size_t size = plain.size() - 0x4000;
    if (options.blockExponent == 0) {
        const Bytes data = compress(body, size);
        out.insert(out.end(), data.begin(), data.end());
        return out;
    }
    const std::size_t block = std::size_t{1} << options.blockExponent;
    std::vector<Bytes> blocks;
    for (std::size_t at = 0; at < size; at += block) {
        const std::size_t part = std::min(block, size - at);
        Bytes data = compress(body + at, part);
        if (data.size() >= part) data.assign(body + at, body + at + part); // küçülmeyen blok düz durur
        blocks.push_back(std::move(data));
    }
    for (const char c : std::string_view("NCZBLOCK")) out.push_back(static_cast<std::uint8_t>(c));
    for (const int b : {2, 1, 0, options.blockExponent}) out.push_back(static_cast<std::uint8_t>(b));
    put(out, static_cast<std::uint32_t>(blocks.size()));
    put(out, static_cast<std::uint64_t>(size));
    for (const auto& data : blocks) put(out, static_cast<std::uint32_t>(data.size()));
    for (const auto& data : blocks) out.insert(out.end(), data.begin(), data.end());
    return out;
}

// Yeterince büyük NCA'ları sıkıştırır, CNMT'ye dokunmaz (gerçek NSZ'lerdeki gibi).
inline Files compressed(Files files, NczOptions options = {}) {
    for (auto& [name, data] : files) {
        if (name.ends_with(".cnmt.nca") || data.size() <= 0x4000 * 2) continue;
        data = makeNcz(data, options);
        name.replace(name.size() - 3, 3, "ncz");
    }
    return files;
}

inline Bytes makeHfs(const Files& files) {
    Bytes table, strings, data;
    for (const auto& [name, content] : files) {
        put(table, static_cast<std::uint64_t>(data.size()));
        put(table, static_cast<std::uint64_t>(content.size()));
        put(table, static_cast<std::uint32_t>(strings.size()));
        table.resize(table.size() + 0x40 - 0x14);
        strings.insert(strings.end(), name.begin(), name.end());
        strings.push_back(0);
        data.insert(data.end(), content.begin(), content.end());
    }
    Bytes out{'H', 'F', 'S', '0'};
    put(out, static_cast<std::uint32_t>(files.size()));
    put(out, static_cast<std::uint32_t>(strings.size()));
    put(out, std::uint32_t{0});
    for (const auto* part : {&table, &strings, &data}) out.insert(out.end(), part->begin(), part->end());
    return out;
}

// Gerçek kartta olduğu gibi oyun "secure" bölümünde durur.
inline Bytes makeXci(const Files& files, std::size_t keyArea = 0) {
    Bytes out(keyArea + 0xF000);
    std::memcpy(out.data() + keyArea + 0x100, "HEAD", 4);
    const std::uint64_t root = 0xF000;
    std::memcpy(out.data() + keyArea + 0x130, &root, 8);
    const Bytes partitions = makeHfs({{"update", makeHfs({{"sistem.nca", {1, 2}}})}, {"normal", makeHfs({})}, {"secure", makeHfs(files)}});
    out.insert(out.end(), partitions.begin(), partitions.end());
    return out;
}

// Sahte konsolun oyun kartı içeriği saydığı NCA.
inline Bytes cardPattern(std::size_t size, std::uint8_t seed) {
    Bytes out = pattern(size, seed);
    std::memcpy(out.data(), "KART", 4);
    return out;
}

} // namespace fake
