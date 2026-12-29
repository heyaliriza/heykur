// Kurulan paketi bağımsız olarak çözer: bölüm hash'leri, IVFC zinciri, dosyalar.
#include "core/container.hpp"
#include "shortcut/package_builder.hpp"
#include "tests/check.hpp"
#include "tests/tests.hpp"

#include <CommonCrypto/CommonDigest.h>

#include <algorithm>
#include <cstring>

using namespace shortcut;

namespace {

Hash sha(std::span<const std::uint8_t> data) {
    Hash out;
    CC_SHA256(data.data(), static_cast<CC_LONG>(data.size()), out.data());
    return out;
}

template <typename T>
T at(const Bytes& data, std::size_t offset) {
    T value{};
    CHECK(offset + sizeof(T) <= data.size());
    if (offset + sizeof(T) <= data.size()) std::memcpy(&value, data.data() + offset, sizeof(T));
    return value;
}

std::span<const std::uint8_t> part(const Bytes& data, std::uint64_t offset, std::uint64_t size) {
    CHECK(offset + size <= data.size());
    return offset + size <= data.size() ? std::span(data).subspan(offset, size) : std::span<const std::uint8_t>{};
}

std::uint64_t sectionStart(const Bytes& nca, std::size_t i) {
    CHECK(at<Hash>(nca, 0x280 + i * 0x20) == sha(part(nca, 0x400 + i * 0x200, 0x200)));
    return at<std::uint32_t>(nca, 0x240 + i * 0x10) * std::uint64_t{0x200};
}

Bytes openPfs0(const Bytes& nca, std::size_t section) {
    const std::uint64_t start = sectionStart(nca, section);
    const std::size_t info = 0x400 + section * 0x200 + 8;
    const auto table = part(nca, start, at<std::uint64_t>(nca, info + 0x30));
    CHECK(sha(table) == at<Hash>(nca, info));
    const std::size_t block = at<std::uint32_t>(nca, info + 0x20);
    const auto data = part(nca, start + at<std::uint64_t>(nca, info + 0x38), at<std::uint64_t>(nca, info + 0x40));
    CHECK(table.size() == (data.size() + block - 1) / block * 0x20);
    for (std::size_t i = 0; i * block < data.size(); ++i) {
        const auto hash = sha(data.subspan(i * block, std::min(block, data.size() - i * block)));
        CHECK(std::memcmp(hash.data(), table.data() + i * 0x20, 0x20) == 0);
    }
    return {data.begin(), data.end()};
}

// IVFC zincirini yukarıdan aşağı doğrular, RomFS'i döner.
Bytes openRomfs(const Bytes& nca, std::size_t section) {
    const std::uint64_t start = sectionStart(nca, section);
    const std::size_t info = 0x400 + section * 0x200 + 8;
    CHECK(at<std::uint32_t>(nca, info) == 0x43465649);
    const auto master = part(nca, info + 0xC0, 0x20);
    Bytes above(master.begin(), master.end());
    Bytes level;
    for (std::size_t i = 0; i < 6; ++i) {
        const auto data = part(nca, start + at<std::uint64_t>(nca, info + 0x10 + i * 0x18),
                               at<std::uint64_t>(nca, info + 0x18 + i * 0x18));
        constexpr std::size_t block = 0x4000;
        CHECK(above.size() >= (data.size() + block - 1) / block * 0x20);
        for (std::size_t b = 0; b * block < data.size(); ++b) {
            Bytes padded(block); // son blok sıfırla doldurulup hash'lenir
            const auto piece = data.subspan(b * block, std::min(block, data.size() - b * block));
            std::memcpy(padded.data(), piece.data(), piece.size());
            CHECK(std::memcmp(sha(padded).data(), above.data() + b * 0x20, 0x20) == 0);
        }
        level.assign(data.begin(), data.end());
        above = level;
    }
    return level;
}

// libnx'in yaptığı gibi hash tablosundan arar.
Bytes romfsFile(const Bytes& romfs, const std::string& name) {
    std::uint32_t hash = 123456789;
    for (const char c : name) hash = ((hash >> 5) | (hash << 27)) ^ static_cast<std::uint8_t>(c);
    const auto buckets = at<std::uint64_t>(romfs, 0x30) / 4;
    auto entry = at<std::uint32_t>(romfs, at<std::uint64_t>(romfs, 0x28) + hash % buckets * 4);
    while (entry != 0xFFFFFFFF) {
        const auto base = at<std::uint64_t>(romfs, 0x38) + entry;
        const auto text = part(romfs, base + 0x20, at<std::uint32_t>(romfs, base + 0x1C));
        if (std::string(text.begin(), text.end()) == name) {
            const auto data = part(romfs, at<std::uint64_t>(romfs, 0x48) + at<std::uint64_t>(romfs, base + 8),
                                   at<std::uint64_t>(romfs, base + 0x10));
            return {data.begin(), data.end()};
        }
        entry = at<std::uint32_t>(romfs, base + 0x18);
    }
    return {};
}

Bytes pattern(std::size_t size) {
    Bytes out(size);
    for (std::size_t i = 0; i < size; ++i) out[i] = static_cast<std::uint8_t>(i * 7 + i / 251);
    return out;
}

} // namespace

void testShortcut() {
    Input input;
    input.titleId = 0x05546F706C759000;
    input.storageId = 5;
    input.loaderMain = pattern(150001);
    input.loaderNpdm = pattern(900);
    input.nacp = pattern(0x4000);
    input.icon = pattern(40000);
    input.nroPath = "sdmc:/switch/boşluklu klasör/a.nro";
    int encrypted = 0;
    const auto package = build(input, {sha, [&encrypted](std::span<std::uint8_t> header) {
                                           ++encrypted;
                                           CHECK(header.size() == 0xC00);
                                       }});
    CHECK(encrypted == 3 && package.ncas.size() == 3);
    if (package.ncas.size() != 3) return;
    const Nca& program = package.ncas[0];
    const Nca& control = package.ncas[1];
    const Nca& meta = package.ncas[2];

    for (const auto& nca : package.ncas) {
        CHECK(at<std::uint32_t>(nca.data, 0x200) == 0x3341434E);
        CHECK(at<std::uint64_t>(nca.data, 0x208) == nca.data.size() && nca.data.size() % 0x200 == 0);
        CHECK(at<std::uint64_t>(nca.data, 0x210) == input.titleId);
        CHECK(nca.hash == sha(nca.data));
        // İmza alanı boş kalmalı: paket imzalıymış gibi gösterilmez.
        CHECK(std::all_of(nca.data.begin(), nca.data.begin() + 0x200, [](std::uint8_t b) { return b == 0; }));
    }

    const Bytes exefs = openPfs0(program.data, 0);
    const auto files = core::listContainer([&exefs](std::uint64_t offset, void* out, std::size_t size) {
        if (offset + size > exefs.size()) return false;
        std::memcpy(out, exefs.data() + offset, size);
        return true;
    });
    CHECK(files && files->size() == 2 && (*files)[0].name == "main" && (*files)[1].name == "main.npdm");
    if (files && files->size() == 2) {
        const auto main = part(exefs, (*files)[0].offset, (*files)[0].size);
        CHECK(Bytes(main.begin(), main.end()) == input.loaderMain);
    }
    const Bytes romfs = openRomfs(program.data, 1);
    const Bytes path = romfsFile(romfs, "nextNroPath");
    const Bytes argv = romfsFile(romfs, "nextArgv");
    CHECK(std::string(path.begin(), path.end()) == input.nroPath);
    CHECK(std::string(argv.begin(), argv.end()) == '"' + input.nroPath + '"');

    const Bytes controlFs = openRomfs(control.data, 0);
    CHECK(romfsFile(controlFs, "control.nacp") == input.nacp);
    CHECK(romfsFile(controlFs, "icon_AmericanEnglish.dat") == input.icon);

    const Bytes metaFs = openPfs0(meta.data, 0);
    const std::size_t cnmt = metaFs.size() - (0x20 + 0x10 + 2 * 0x38 + 0x20);
    CHECK(at<std::uint64_t>(metaFs, cnmt) == input.titleId && metaFs[cnmt + 0xC] == 0x80);
    CHECK(at<std::uint16_t>(metaFs, cnmt + 0x10) == 2);
    CHECK(at<Hash>(metaFs, cnmt + 0x30) == program.hash && at<Hash>(metaFs, cnmt + 0x68) == control.hash);
    CHECK(at<std::uint32_t>(metaFs, cnmt + 0x60) == program.data.size());

    CHECK(package.metaRecord.size() == 8 + 0x10 + 3 * 0x18);
    CHECK(at<std::uint16_t>(package.metaRecord, 2) == 3);
    CHECK(std::memcmp(package.metaRecord.data() + 0x18, meta.hash.data(), 0x10) == 0);
}
