#include "core/listing.hpp"

#include <algorithm>
#include <array>
#include <cstdio>

namespace core {
namespace {

char lowerAscii(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

bool isDigit(char c) {
    return c >= '0' && c <= '9';
}

bool equalsNoCase(std::string_view a, std::string_view b) {
    return a.size() == b.size() &&
           std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) { return lowerAscii(x) == lowerAscii(y); });
}

// Baştaki rakam dizisini alır; öndeki sıfırları atar.
std::string_view takeNumber(std::string_view text, std::size_t& pos) {
    while (pos < text.size() && text[pos] == '0') {
        ++pos;
    }
    const std::size_t start = pos;
    while (pos < text.size() && isDigit(text[pos])) {
        ++pos;
    }
    return text.substr(start, pos - start);
}

// Sürücü kökündeki '/' dahil uzunluk; "ums0:/" için 6.
std::size_t rootLength(std::string_view path) {
    const auto colon = path.find(":/");
    if (colon != std::string_view::npos) {
        return colon + 2;
    }
    return !path.empty() && path.front() == '/' ? 1 : 0;
}

std::string_view trimSlashes(std::string_view path) {
    const std::size_t root = rootLength(path);
    while (path.size() > root && path.back() == '/') {
        path.remove_suffix(1);
    }
    return path;
}

} // namespace

PackageKind packageKindFromName(std::string_view name) {
    const auto dot = name.rfind('.');
    if (dot == std::string_view::npos || dot == 0) {
        return PackageKind::None;
    }
    const auto ext = name.substr(dot + 1);
    if (equalsNoCase(ext, "nsp")) return PackageKind::Nsp;
    if (equalsNoCase(ext, "nsz")) return PackageKind::Nsz;
    if (equalsNoCase(ext, "xci")) return PackageKind::Xci;
    if (equalsNoCase(ext, "xcz")) return PackageKind::Xcz;
    return PackageKind::None;
}

bool isHiddenName(std::string_view name) {
    return name.empty() || name.front() == '.' || equalsNoCase(name, "System Volume Information") ||
           equalsNoCase(name, "$RECYCLE.BIN");
}

bool naturalLess(std::string_view a, std::string_view b) {
    std::size_t i = 0;
    std::size_t j = 0;
    while (i < a.size() && j < b.size()) {
        if (isDigit(a[i]) && isDigit(b[j])) {
            const auto x = takeNumber(a, i);
            const auto y = takeNumber(b, j);
            if (x.size() != y.size()) return x.size() < y.size();
            if (x != y) return x < y;
            continue;
        }
        const auto x = static_cast<unsigned char>(lowerAscii(a[i]));
        const auto y = static_cast<unsigned char>(lowerAscii(b[j]));
        if (x != y) return x < y;
        ++i;
        ++j;
    }
    const bool aDone = i == a.size();
    const bool bDone = j == b.size();
    if (aDone != bDone) return aDone;
    return a < b; // "a01" ile "a1" gibi eşdeğerlerde kararlı sıra
}

void sortEntries(std::vector<Entry>& entries) {
    std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
        if (a.isDir != b.isDir) return a.isDir;
        return naturalLess(a.name, b.name);
    });
}

Summary summarize(const std::vector<Entry>& entries) {
    Summary out;
    for (const auto& entry : entries) {
        if (entry.isDir) {
            ++out.dirs;
        } else if (entry.kind != PackageKind::None) {
            ++out.packages;
            out.packageBytes += entry.size;
        } else {
            ++out.others;
        }
    }
    return out;
}

std::string shortName(std::string_view name, std::size_t maxCharacters) {
    std::vector<std::size_t> starts; // UTF-8 karakterlerin yeri
    for (std::size_t i = 0; i < name.size(); ++i) {
        if ((static_cast<unsigned char>(name[i]) & 0xC0) != 0x80) {
            starts.push_back(i);
        }
    }
    if (starts.size() <= maxCharacters || maxCharacters < 3) {
        return std::string(name);
    }
    const std::size_t tail = maxCharacters / 2 - 1;
    const std::size_t head = maxCharacters - tail - 1;
    return std::string(name.substr(0, starts[head])) + "…" + std::string(name.substr(starts[starts.size() - tail]));
}

std::string formatBytes(std::uint64_t bytes) {
    static constexpr std::array units{"B", "KB", "MB", "GB", "TB"};
    if (bytes < 1024) {
        return std::to_string(bytes) + " B";
    }
    double value = static_cast<double>(bytes);
    std::size_t unit = 0;
    // 1023,95 ve üstü "1024,0" diye yuvarlanmasın, bir üst birime geçsin.
    while (value >= 1023.95 && unit + 1 < units.size()) {
        value /= 1024.0;
        ++unit;
    }
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.1f %s", value, units[unit]);
    std::string out = buf;
    std::replace(out.begin(), out.end(), '.', ',');
    return out;
}

std::string joinPath(std::string_view dir, std::string_view name) {
    std::string out(dir);
    if (!out.empty() && out.back() != '/') {
        out += '/';
    }
    out += name;
    return out;
}

std::optional<std::string> parentPath(std::string_view path) {
    path = trimSlashes(path);
    const std::size_t root = rootLength(path);
    if (path.size() <= root) {
        return std::nullopt;
    }
    const auto slash = path.rfind('/');
    if (slash == std::string_view::npos) {
        return std::nullopt;
    }
    return std::string(path.substr(0, std::max(slash, root)));
}

std::string baseName(std::string_view path) {
    path = trimSlashes(path);
    if (path.size() <= rootLength(path)) {
        return std::string(path);
    }
    const auto slash = path.rfind('/');
    return std::string(slash == std::string_view::npos ? path : path.substr(slash + 1));
}

} // namespace core
