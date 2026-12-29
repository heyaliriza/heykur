// Konsolun oyun kurulabilen iki alanının durumu.
#pragma once

#include <cstdint>
#include <optional>

namespace platform {

struct StorageSpace {
    std::optional<std::uint64_t> sdCard; // okunamadıysa ya da kart yoksa boş
    std::optional<std::uint64_t> internal;
    std::uint64_t sdCardTotal = 0; // bilinmiyorsa 0
    std::uint64_t internalTotal = 0;
    bool operator==(const StorageSpace&) const = default;
};
StorageSpace storageSpace();

} // namespace platform
