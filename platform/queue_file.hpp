// Yarım kalan kuyruğun SD karttaki kaydı.
#pragma once

#include "install/queue.hpp"

#include <optional>
#include <string>

namespace platform {

bool saveQueue(const std::string& path, const install::Queue& queue);
// Yoksa, bozuksa ya da bekleyen iş kalmadıysa boş.
std::optional<install::Queue> loadQueue(const std::string& path);
void removeQueue(const std::string& path);

} // namespace platform
