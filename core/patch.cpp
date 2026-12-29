#include "core/patch.hpp"

#include "core/title.hpp"

#include <algorithm>
#include <cctype>

namespace core {
namespace {

constexpr std::uint64_t kFirstApplication = 0x0100000000010000; // altı sistem programları

std::string lower(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

} // namespace

bool isPatchPart(std::string_view name, bool isDir) {
    const std::string text = lower(name);
    return isDir ? text == "romfs" || text == "exefs" || text == "cheats" : text == "romfs.bin" || text == "exefs.nsp";
}

bool isPatchFolder(const std::vector<Entry>& entries) {
    return std::any_of(entries.begin(), entries.end(),
                       [](const Entry& e) { return isPatchPart(e.name, e.isDir) && lower(e.name) != "cheats"; });
}

std::uint64_t patchTitleId(std::string_view folderName) {
    auto id = parseTitleId(folderName);
    if (!id) {
        const auto info = parseName(folderName);
        id = info.conflicting ? std::nullopt : info.titleId;
    }
    if (!id || *id < kFirstApplication || *id >> 56 != 1) {
        return 0;
    }
    return titleType(*id) == TitleType::Update ? baseTitleId(*id) : *id;
}

std::uint64_t patchTitleIdFromPath(std::string_view path) {
    while (!path.empty()) {
        const auto slash = path.rfind('/');
        if (const auto id = patchTitleId(path.substr(slash == std::string_view::npos ? 0 : slash + 1))) {
            return id;
        }
        path = path.substr(0, slash == std::string_view::npos ? 0 : slash);
    }
    return 0;
}

std::uint64_t patchGameId(std::uint64_t titleId) {
    // DLC'de 0x1000 biti açıktır; kapalıysa oyunun ek programıdır (base + 1, 2...).
    return titleType(titleId) == TitleType::Dlc && !(titleId & 0x1000) ? titleId & ~0xFFFULL : baseTitleId(titleId);
}

} // namespace core
