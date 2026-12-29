// Dosya işlemi ve dosya adı hatalarının metinleri.
#pragma once

#include "core/file_name.hpp"

#include <string>

namespace ui {

std::string errorText(int error); // errno
std::string nameErrorText(core::NameError error);
std::string trim(const std::string& text);

} // namespace ui
