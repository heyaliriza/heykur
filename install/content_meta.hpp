// CNMT: paketin gerçek türü, sürümü ve içerik listesi. libnx'ten bağımsız.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace install {

using Bytes = std::vector<std::uint8_t>;
using ContentId = std::array<std::uint8_t, 0x10>;
using Hash = std::array<std::uint8_t, 0x20>;

inline constexpr std::uint8_t kApplication = 0x80;
inline constexpr std::uint8_t kPatch = 0x81;
inline constexpr std::uint8_t kAddOn = 0x82;
inline constexpr std::uint8_t kDataPatch = 0x84;
inline constexpr std::uint8_t kDeltaFragment = 6; // içerik türü: kurulmaz

struct MetaKey {
    std::uint64_t id = 0;
    std::uint32_t version = 0;
    std::uint8_t type = 0;

    bool operator==(const MetaKey&) const = default;
};

struct ContentInfo {
    Hash hash{};
    ContentId id{};
    std::uint64_t size = 0;
    std::uint8_t type = 0;
    std::array<std::uint8_t, 0x18> raw{}; // kayda aynen yazılan hâli
};

struct ContentMeta {
    MetaKey key;
    std::uint64_t applicationId = 0;
    std::uint32_t requiredSystem = 0; // CNMT biçiminde; 0 = belirtilmemiş
    std::array<std::uint8_t, 8> header{};
    Bytes extendedHeader;
    std::vector<ContentInfo> contents; // fark parçaları dahil
};

// Uygulamanın kurduğu türler: oyun, update, DLC ve DLC update'i.
bool isInstallable(std::uint8_t type);

// Kurulamayan tür ya da eksik veri: boş.
std::optional<ContentMeta> parseContentMeta(std::span<const std::uint8_t> data);

// İçerik veritabanına yazılacak kayıt; fark parçaları çıkarılmış olarak.
Bytes buildMetaRecord(const ContentMeta& meta, const ContentId& metaId, std::uint64_t metaSize);

// "0123...ef.nca" / "....cnmt.nca" -> ilk 32 hex hane.
std::optional<ContentId> contentIdFromName(std::string_view name);
std::string toHex(std::span<const std::uint8_t> data);

// Firmware sürümünün CNMT'deki biçimi.
constexpr std::uint32_t systemVersion(unsigned major, unsigned minor, unsigned micro) {
    return major << 26 | minor << 20 | micro << 16;
}
std::string systemVersionText(std::uint32_t version);

} // namespace install
