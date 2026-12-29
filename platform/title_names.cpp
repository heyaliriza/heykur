#include "platform/title_names.hpp"

#include <zlib.h>

#include <algorithm>
#include <cstring>
#include <vector>

namespace platform {
namespace {

// Yerleşim sphaira'dan (title_info.cpp, GPLv3).
constexpr std::size_t kTableSize = 0x3000;
constexpr std::size_t kEntrySize = 0x300;
constexpr std::size_t kNameSize = 0x200;
constexpr std::size_t kFormatOffset = 0x3215; // 1: tablo sıkıştırılmış
constexpr std::size_t kMaxLanguages = 32;

std::string firstName(std::span<const std::uint8_t> table) {
    for (std::size_t at = 0; at + kEntrySize <= table.size(); at += kEntrySize) {
        const auto* text = reinterpret_cast<const char*>(table.data() + at);
        if (const auto length = static_cast<std::size_t>(std::find(text, text + kNameSize, '\0') - text)) {
            return {text, length}; // tablo Amerikan ve İngiliz İngilizcesiyle başlar
        }
    }
    return {};
}

} // namespace

std::string titleName(std::span<const std::uint8_t> nacp) {
    if (nacp.size() <= kFormatOffset) {
        return {};
    }
    if (nacp[kFormatOffset] != 1) {
        return firstName(nacp.first(kTableSize));
    }
    std::uint16_t size = 0;
    std::memcpy(&size, nacp.data(), sizeof(size));
    if (size == 0 || size > kTableSize - sizeof(size)) {
        return {};
    }
    std::vector<std::uint8_t> table(kEntrySize * kMaxLanguages);
    z_stream stream{};
    if (inflateInit2(&stream, -15) != Z_OK) {
        return {};
    }
    stream.next_in = const_cast<Bytef*>(nacp.data() + sizeof(size));
    stream.avail_in = size;
    stream.next_out = table.data();
    stream.avail_out = static_cast<uInt>(table.size());
    const int result = inflate(&stream, Z_FINISH);
    inflateEnd(&stream);
    return result == Z_STREAM_END ? firstName(table) : std::string{};
}

} // namespace platform
