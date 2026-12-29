// Oyun ve sürüm metinleri; birden çok ekran kullanır.
#pragma once

#include "core/library.hpp"

#include <string>

namespace ui {

std::string versionText(const core::Package& package);
std::string gameTitle(const core::Game& game);
std::string gameSummary(const core::Library& library, const core::Game& game);

} // namespace ui
