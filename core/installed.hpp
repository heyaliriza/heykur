// Diskteki oyunun konsoldaki durumu: yüklü mü, neyi eksik?
#pragma once

#include "core/library.hpp"

#include <cstdint>
#include <unordered_map>

namespace core {

using InstalledTitles = std::unordered_map<std::uint64_t, std::uint32_t>; // Title ID -> kurulu en yüksek sürüm

enum class InstallState { Missing, UpdateMissing, DlcMissing, Complete };

// Diskteki paketlere göre. Sürümü bilinmeyen paket, aynı kimlik kuruluysa eksik sayılmaz.
InstallState installState(const Library& library, const Game& game, const InstalledTitles& installed);

// "Eksikler" tuşu bunu seçer mi? Base'i ne konsolda ne diskte olan oyun yüklenemez.
// Yalnız DLC'si eksik olan seçilmez: DLC'ler son listede ayrıca açılır.
bool canComplete(const Game& game, InstallState state);

} // namespace core
