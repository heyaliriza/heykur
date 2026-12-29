#include "core/ncz.hpp"

#include <algorithm>
#include <cstring>

namespace core {
namespace {

constexpr std::uint64_t kMaxSections = 256;
constexpr std::uint64_t kMaxNca = std::uint64_t{1} << 40;
constexpr std::uint64_t kAesCtr = 3; // 3: CTR, 4: güncellemelerin CTR türü

struct RawSection {
    std::uint64_t offset, size, crypto, padding;
    std::uint8_t key[0x10], counter[0x10];
};
static_assert(sizeof(RawSection) == 0x40);

struct RawBlocks {
    char magic[8];
    std::uint8_t version, type, unused, exponent;
    std::uint32_t count;
    std::uint64_t size;
};
static_assert(sizeof(RawBlocks) == 0x18);

} // namespace

std::optional<NczInfo> readNczInfo(const ReadAt& read, const ContainerFile& file) {
    struct {
        char magic[8];
        std::uint64_t count;
    } header;
    std::uint64_t at = kNczPlainSize;
    // Dosyanın dışına taşan okuma, komşu dosyayı bu dosya sanmasın.
    const auto next = [&](void* out, std::uint64_t size) {
        if (at > file.size || size > file.size - at || !read(file.offset + at, out, static_cast<std::size_t>(size))) {
            return false;
        }
        at += size;
        return true;
    };
    if (!next(&header, sizeof(header)) || std::memcmp(header.magic, "NCZSECTN", 8) != 0 || header.count == 0 ||
        header.count > kMaxSections) {
        return std::nullopt;
    }
    std::vector<RawSection> raw(static_cast<std::size_t>(header.count));
    if (!next(raw.data(), raw.size() * sizeof(RawSection))) {
        return std::nullopt;
    }
    NczInfo out;
    for (const auto& section : raw) {
        if (section.offset > kMaxNca || section.size > kMaxNca || section.offset % 0x10 != 0) {
            return std::nullopt;
        }
        NczSection item{section.offset, section.size, section.crypto >= kAesCtr, {}, {}};
        std::copy_n(section.key, item.key.size(), item.key.begin());
        std::copy_n(section.counter, item.counter.size(), item.counter.begin());
        out.sections.push_back(item);
    }
    std::sort(out.sections.begin(), out.sections.end(), [](const auto& a, const auto& b) { return a.offset < b.offset; });
    out.size = kNczPlainSize;
    for (std::size_t i = 0; i < out.sections.size(); ++i) {
        // Bölümler üst üste binebilir; sonuç zaten SHA-256 ile denetlenir.
        out.size = std::max(out.size, out.sections[i].offset + out.sections[i].size);
    }

    RawBlocks blocks;
    out.dataOffset = at;
    if (next(&blocks, sizeof(blocks)) && std::memcmp(blocks.magic, "NCZBLOCK", 8) == 0) {
        if (blocks.version != 2 || blocks.type != 1 || blocks.exponent < 14 || blocks.exponent > 32 || blocks.size > kMaxNca) {
            return std::nullopt;
        }
        out.blockSize = std::uint64_t{1} << blocks.exponent;
        if (blocks.count == 0 || blocks.count != (blocks.size + out.blockSize - 1) / out.blockSize) {
            return std::nullopt;
        }
        if (blocks.count > file.size / sizeof(std::uint32_t)) { // tablo dosyadan büyük olamaz
            return std::nullopt;
        }
        out.blocks.resize(blocks.count);
        if (!next(out.blocks.data(), out.blocks.size() * sizeof(std::uint32_t))) {
            return std::nullopt;
        }
        out.size = kNczPlainSize + blocks.size;
        out.dataOffset = at;
    }
    return out;
}

} // namespace core
