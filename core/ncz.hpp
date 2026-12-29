// NCZ: zstd ile sıkıştırılmış NCA'nın başlığı. Baştaki 0x4000 bayt
// sıkıştırılmaz; ardından bölüm tablosu, istenirse blok tablosu, sonra veri gelir.
#pragma once

#include "core/container.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace core {

inline constexpr std::uint64_t kNczPlainSize = 0x4000;

struct NczSection {
    std::uint64_t offset = 0; // açılmış NCA'daki yeri
    std::uint64_t size = 0;
    bool encrypted = false; // açıldıktan sonra AES-CTR ile eski hâline getirilir
    std::array<std::uint8_t, 0x10> key{};
    std::array<std::uint8_t, 0x10> counter{};
};

struct NczInfo {
    std::vector<NczSection> sections; // sıralı, çakışmaz
    std::uint64_t blockSize = 0;      // 0: tek parça akış
    std::vector<std::uint32_t> blocks; // sıkıştırılmış blok boyutları
    std::uint64_t dataOffset = 0;     // dosyanın başına göre
    std::uint64_t size = 0;           // açılmış NCA
};

// Bozuk ya da tanınmayan başlıkta boş döner.
std::optional<NczInfo> readNczInfo(const ReadAt& read, const ContainerFile& file);

} // namespace core
