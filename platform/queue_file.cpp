#include "platform/queue_file.hpp"

#include "platform/text_file.hpp"

#include <cstdio>

namespace platform {
namespace {

constexpr std::size_t kMaxSize = 8 * 1024 * 1024;

} // namespace

bool saveQueue(const std::string& path, const install::Queue& queue) {
    return writeTextFile(path, install::serializeQueue(queue));
}

std::optional<install::Queue> loadQueue(const std::string& path) {
    // Elektrik tam dosya değiştirilirken kesildiyse yeni kayıt ".tmp" adıyla kalır.
    for (const auto& file : {path, path + ".tmp"}) {
        const auto text = readTextFile(file, kMaxSize);
        if (text.error) {
            continue;
        }
        if (auto queue = install::parseQueue(text.text)) {
            return install::countJobs(*queue).waiting ? std::move(queue) : std::nullopt;
        }
    }
    return std::nullopt;
}

void removeQueue(const std::string& path) {
    std::remove((path + ".tmp").c_str());
    std::remove(path.c_str());
}

} // namespace platform
