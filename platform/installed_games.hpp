// Konsolda kurulu oyunlar: ne var, ne kadar yer kaplıyor, kaldırma.
#pragma once

#include "core/installed.hpp"
#include "core/launch_version.hpp"
#include "install/removal.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace platform {

struct InstalledGame {
    std::uint64_t id = 0;
    std::string name; // okunamadıysa boş
    std::uint64_t bytes = 0; // base + update + DLC, iki depolama birlikte
    bool onSd = false;
    bool onInternal = false;
    bool running = false; // şu an açık (uygulama onun içinden başladıysa da); kaldırılamaz
};

// Hepsi arka plan thread'inde çağrılır; dönüş 0 ya da sistemin hata kodu.
std::uint32_t listInstalledTitles(core::InstalledTitles& out);
std::uint32_t listInstalledGames(std::vector<InstalledGame>& out, const std::atomic<bool>& cancel,
                                 const std::function<void(std::size_t done, std::size_t total)>& progress);
// Oyunu, update'ini, DLC'lerini ve ana ekran simgesini siler, sonra konsoldan yeniden
// okuyup gerçekten gittiğini denetler. Kayıt dosyalarına dokunmaz.
install::RemovalResult removeInstalledGame(std::uint64_t id);
// Gereken sürümü kurulu en yeni sürüme eşitler, sonra yeniden okur.
std::uint32_t repairLaunchVersion(std::uint64_t id, core::LaunchVersion& out);

} // namespace platform
