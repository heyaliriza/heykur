// Diski özyinelemeli tarar, paketleri tanır. Diske yazmaz.
#pragma once

#include "core/container.hpp"
#include "core/library.hpp"
#include "core/patch.hpp"

#include <atomic>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace platform {

struct ScanProgress {
    std::size_t folders = 0;
    std::size_t packages = 0;
    std::string folder; // şu an okunan, köke göre
};

struct ScanResult {
    std::vector<core::Package> packages;
    std::vector<core::Patch> patches;       // içlerine girilmez, yalnız yerleri bilinir
    std::vector<std::string> failedFolders; // okunamayan klasörler
    std::size_t reused = 0;                 // önbellekten alınanlar
    int rootError = 0;                      // disk kökü okunamadıysa errno
    bool cancelled = false;
};

// Paketin CNMT'lerini okur; okuyamazsa boş döner. Konsolun kendisi gerektiğinden dışarıdan verilir.
using ReadTitles = std::function<std::vector<core::TitleIdentity>(const core::ReadAt&)>;

using PackageCache = std::unordered_map<std::string, core::Package>;

ScanResult scanDrive(const std::string& root, const PackageCache& cache, const std::atomic<bool>& cancel,
                     const std::function<void(const ScanProgress&)>& progress = {}, const ReadTitles& readTitles = {});

// SD karttaki önbellek dosyası. Yazma önce geçici dosyaya yapılır.
PackageCache loadCache(const std::string& file);
bool saveCache(const std::string& file, const std::vector<core::Package>& packages);

} // namespace platform
