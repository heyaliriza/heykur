// Yamaları SD karttaki atmosphere/contents klasörüne kopyalama akışı.
#pragma once

#include "core/patch.hpp"
#include "ui/app_state.hpp"

#include <cstdint>
#include <set>

namespace ui {

// Bunlardan SD kartta yaması olanlar. SD kartı okur, arka planda çağrılır.
std::set<std::uint64_t> patchesOnSd(const std::string& contentsDir, const std::vector<core::Patch>& patches);

std::string patchTarget(const AppState& state, std::uint64_t titleId);
// Sayar, yer ve üzerine yazma denetimi yapar, kopyalar. done yalnız hepsi
// kopyalandıysa çağrılır; vazgeçme ve hata burada gösterilir.
void copyPatches(AppState& state, const std::string& driveId, const std::vector<core::Patch>& patches,
                 std::function<void()> done);

} // namespace ui
