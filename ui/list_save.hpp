// Seçilen oyunları liste olarak kaydeder: SD karta ya da kullanıcı onaylarsa USB diske.
#pragma once

#include "ui/app_state.hpp"

namespace ui {

// text: core::selectionText. Adı ve yeri kendisi sorar.
void saveList(AppState& state, const std::string& driveId, const std::string& text);

} // namespace ui
