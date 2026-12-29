// Yama klasörlerini SD karta kopyalar. Kaynağa (USB) dokunmaz.
#pragma once

#include "install/queue.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace platform {

struct PatchJob {
    std::string source; // içinde romfs/exefs olan klasör
    std::string target; // ".../contents/0100XXXXXXXXXXXX"
};

struct PatchPlan {
    struct File {
        std::string from;
        std::string to;
        std::uint64_t size;
    };
    std::vector<File> files;
    std::uint64_t bytes = 0;
    std::size_t existing = 0; // hedefte zaten olanlar; kopyalanırsa üzerlerine yazılır
    int error = 0;            // errno
    std::string failedPath;
    std::string empty; // içinden hiç dosya çıkmayan ilk kaynak; kopyalandı sayılmamalı
};
PatchPlan planPatches(const std::vector<PatchJob>& jobs, const std::atomic<bool>& cancel);

struct PatchResult {
    std::size_t copied = 0;
    int error = 0;
    std::string failedPath;
    bool sourceFailed = false; // hata okurken oldu (USB), yazarken değil
    bool cancelled = false;
};
// Her dosya önce ".tmp" olarak yazılır; yarım kalan dosya eskisinin yerine geçmez.
PatchResult copyPatches(const PatchPlan& plan, const std::atomic<bool>& cancel,
                        const std::function<void(std::uint64_t bytes)>& progress = {});

// Yarıda kalan kopyayı geri alır: ilk copied dosyayı ve boşalan klasörleri siler.
// Yalnız hedefte önceden hiçbir dosya yokken (existing == 0) çağrılmalı.
void undoPatch(const PatchPlan& plan, std::size_t copied, const std::string& target);

// Hedef klasörde romfs ya da exefs var mı?
bool hasPatch(const std::string& target);

// Kuyruğun yama işleri. root: USB diskin kökü, contents: "sdmc:/atmosphere/contents".
install::PatchResult measurePatchJob(const install::Job& job, const std::string& root, const std::string& contents,
                                     const std::atomic<bool>& cancel);
install::PatchResult runPatchJob(const install::Job& job, const std::string& root, const std::string& contents,
                                 const std::atomic<bool>& cancel, const std::function<void(const install::Progress&)>& progress);

} // namespace platform
