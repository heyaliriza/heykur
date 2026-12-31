// USB diske yazan TEK modül: ad değiştirme, taşıma, silme, liste kaydetme.
// Yalnız düzenleme modunda, kullanıcının seçtiği iş için çağrılır.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace platform {

struct TreeSize {
    std::uint64_t files = 0;
    std::uint64_t dirs = 0;
    std::uint64_t bytes = 0;
    int error = 0; // errno
};
// Gizli dosyalar dahil sayar; silme onayında gösterilir.
TreeSize measureTree(const std::string& path, bool isDir, const std::atomic<bool>& cancel);

struct RemoveResult {
    std::uint64_t removed = 0;
    int error = 0; // errno
    std::string failedPath;
    bool cancelled = false;
};
// core::isModifiablePath'in reddettiği yola dokunmaz. İlk hatada durur.
RemoveResult removeTree(const std::string& path, bool isDir, const std::atomic<bool>& cancel,
                        const std::function<void(std::uint64_t removed)>& progress = {});

struct Target {
    std::string path;
    bool isDir = false;
};
// Toplu seçimin toplamı. İlk hatada durur.
TreeSize measureAll(const std::vector<Target>& targets, const std::atomic<bool>& cancel);

struct RemoveAllResult {
    std::size_t done = 0;      // bütünüyle silinen seçim
    std::uint64_t removed = 0; // içindekilerle birlikte
    std::vector<std::pair<std::string, int>> failed; // yol, errno
    bool cancelled = false;
};
// Yalnız verilenleri siler. Silinemeyeni atlar; disk koptuysa durur.
RemoveAllResult removeAll(const std::vector<Target>& targets, const std::atomic<bool>& cancel,
                          const std::function<void(std::size_t target, std::uint64_t removed)>& progress = {});

// Aynı diskte ad değiştirir ya da taşır. Hedef varsa üzerine YAZMAZ, EEXIST
// döner. Klasör kendi içine taşınamaz (EINVAL). Başarıda 0.
int renamePath(const std::string& from, const std::string& to);

// Yeni küçük dosya; bir üst klasör yoksa onu da açar. Dosya varsa üzerine YAZMAZ,
// EEXIST döner. Yarım kalırsa kendi yazdığını siler. Başarıda 0.
int createTextFile(const std::string& path, const std::string& text);

} // namespace platform
