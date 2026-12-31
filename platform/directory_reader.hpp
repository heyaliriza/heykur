// Klasörleri salt okunur listeler ve içlerinde ada göre arar.
#pragma once

#include "core/listing.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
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

struct FoundFile {
    std::string path; // root'a göre
    core::Entry entry;
};
struct FindResult {
    std::vector<FoundFile> files; // ada göre sıralı
    std::size_t failedFolders = 0;
    int error = 0;     // aranan klasörün kendisi okunamadıysa errno
    bool more = false; // sınıra ulaşıldı, gerisi aranmadı
    bool cancelled = false;
};
// folder'ın ve alt klasörlerinin içinde adı uyan dosya ve klasörler.
FindResult findFiles(const std::string& root, const std::string& folder, const std::function<bool(const std::string& name)>& matches,
                     std::size_t limit, const std::atomic<bool>& cancel,
                     const std::function<void(std::size_t folders, std::size_t found)>& progress = {});

// Diskteki boş alan; okunamazsa boş döner.
std::optional<std::uint64_t> freeBytes(const std::string& path);

} // namespace platform
