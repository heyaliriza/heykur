// Tek klasörü salt okunur listeler. Alt klasörlere inmez.
#pragma once

#include "core/listing.hpp"

#include <atomic>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace platform {

struct ReadResult {
    std::vector<core::Entry> entries; // sıralı, gizliler çıkarılmış
    int error = 0;                    // errno; 0 = sorun yok
    bool cancelled = false;
};

// includeHidden yalnız silme içindir: klasör ancak gizliler de silinince boşalır.
ReadResult readDirectory(const std::string& path, const std::atomic<bool>& cancel, bool includeHidden = false);

// Diskteki boş alan; okunamazsa boş döner.
std::optional<std::uint64_t> freeBytes(const std::string& path);

} // namespace platform
