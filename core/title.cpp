#include "core/title.hpp"

#include "core/listing.hpp"

#include <cstdio>

namespace core {
namespace {

int hexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool isWordChar(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           static_cast<unsigned char>(c) >= 0x80;
}

// "v65536" -> 65536. Gerçek sürümler 0 ya da 65536 ve üstüdür; "v2" gibi
// kısa sayılar sürüm değil gösterimdir, tahmin edilmez.
std::optional<std::uint32_t> parseVersion(std::string_view word) {
    if (word.size() < 2 || word.size() > 11 || (word[0] != 'v' && word[0] != 'V')) {
        return std::nullopt;
    }
    std::uint64_t value = 0;
    for (const char c : word.substr(1)) {
        if (c < '0' || c > '9') {
            return std::nullopt;
        }
        value = value * 10 + static_cast<std::uint64_t>(c - '0');
    }
    if (value > 0xFFFFFFFFULL || (value != 0 && value < 0x10000)) {
        return std::nullopt;
    }
    return static_cast<std::uint32_t>(value);
}

} // namespace

TitleType titleType(std::uint64_t id) {
    switch (id & 0xFFF) {
        case 0x000: return TitleType::Base;
        case 0x800: return TitleType::Update;
        default: return TitleType::Dlc;
    }
}

std::uint64_t baseTitleId(std::uint64_t id) {
    constexpr std::uint64_t mask = ~std::uint64_t{0xFFF};
    return titleType(id) == TitleType::Dlc ? (id - 0x1000) & mask : id & mask;
}

std::string formatTitleId(std::uint64_t id) {
    char buf[17];
    std::snprintf(buf, sizeof(buf), "%016llX", static_cast<unsigned long long>(id));
    return buf;
}

std::optional<std::uint64_t> parseTitleId(std::string_view text) {
    // Bütün uygulama kimlikleri 01 ile başlar; rastgele hex dizileri elenir.
    if (text.size() != 16 || text[0] != '0' || text[1] != '1') {
        return std::nullopt;
    }
    std::uint64_t value = 0;
    for (const char c : text) {
        const int digit = hexValue(c);
        if (digit < 0) {
            return std::nullopt;
        }
        value = value << 4 | static_cast<std::uint64_t>(digit);
    }
    return value;
}

NameInfo parseName(std::string_view name) {
    NameInfo out;
    std::size_t i = 0;
    while (i < name.size()) {
        if (!isWordChar(name[i])) {
            ++i;
            continue;
        }
        const std::size_t start = i;
        while (i < name.size() && isWordChar(name[i])) {
            ++i;
        }
        const auto word = name.substr(start, i - start);
        if (const auto id = parseTitleId(word)) {
            if (out.titleId && *out.titleId != *id) {
                out.conflicting = true;
            }
            out.titleId = id;
            continue;
        }
        // "v1.0.2": noktadan sonra rakam geliyorsa gösterim sürümüdür.
        const bool dotted = i + 1 < name.size() && name[i] == '.' && name[i + 1] >= '0' && name[i + 1] <= '9';
        if (!dotted) {
            if (const auto version = parseVersion(word)) {
                out.version = version;
            }
        }
    }
    if (out.conflicting) {
        out.titleId.reset();
    }
    return out;
}

std::string displayName(std::string_view fileName) {
    if (packageKindFromName(fileName) != PackageKind::None) {
        fileName = fileName.substr(0, fileName.rfind('.'));
    }
    std::string out;
    int depth = 0;
    for (const char c : fileName) {
        if (c == '[') {
            ++depth;
        } else if (c == ']' && depth > 0) {
            --depth;
            if (!out.empty() && out.back() != ' ') {
                out += ' ';
            }
        } else if (depth == 0) {
            const char x = c == '_' ? ' ' : c;
            if (x != ' ' || (!out.empty() && out.back() != ' ')) {
                out += x;
            }
        }
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '-')) {
        out.pop_back();
    }
    return out;
}

} // namespace core
