// Oyun açılırken çıkan "yeni sürümü var" uyarısının nedeni.
#pragma once

#include <algorithm>
#include <cstdint>

namespace core {

struct LaunchVersion {
    std::uint32_t installed = 0; // base ya da update; büyük olanı
    std::uint32_t required = 0;  // konsolun açmak için istediği, onarımdan sonra
    std::uint32_t dlc = 0;       // kurulu DLC'lerin istediği
    std::uint32_t known = 0;     // konsolun bildiği en yeni sürüm (internetten gelmiştir)
};

enum class VersionState {
    Fine,       // uyarı beklenmez
    NeedsNewer, // DLC daha yeni update istiyor
    Refused,    // kayıt değiştirilemedi
    NewerKnown, // konsol daha yenisini biliyor; oyun yine de başlatılabilir
};

constexpr VersionState versionState(const LaunchVersion& version) {
    if (version.dlc > version.installed) return VersionState::NeedsNewer;
    if (version.required > version.installed) return VersionState::Refused;
    return version.known > version.installed ? VersionState::NewerKnown : VersionState::Fine;
}
// Uyarının geçmesi için kurulması gereken sürüm.
constexpr std::uint32_t wantedVersion(const LaunchVersion& version) {
    return std::max({version.required, version.dlc, version.known});
}

} // namespace core
