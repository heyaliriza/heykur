#include "core/file_name.hpp"

#include "core/listing.hpp"

#include <algorithm>

namespace core {
namespace {

// UTF-16 birim sayısı; exFAT ad sınırı (255) bununla ölçülür.
std::size_t utf16Length(std::string_view text) {
    std::size_t units = 0;
    for (const char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        if ((byte & 0xC0) != 0x80) {
            units += byte >= 0xF0 ? 2 : 1;
        }
    }
    return units;
}

// exFAT'ın büyük/küçük ayırmadığı Latin harfleri (Ç/ç, Ş/ş...). I, İ, ı ve i
// Türkçe kurala göre değil, exFAT'taki gibi: yalnız I ile i eşittir.
unsigned lowerLatin(unsigned c) {
    if (c >= 0xC0 && c <= 0xDE && c != 0xD7) {
        return c + 0x20;
    }
    const bool evenUpper = (c >= 0x100 && c <= 0x12F) || (c >= 0x132 && c <= 0x137) || (c >= 0x14A && c <= 0x177);
    const bool oddUpper = (c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E);
    return (evenUpper && c % 2 == 0) || (oddUpper && c % 2 == 1) ? c + 1 : c;
}

std::string lowered(std::string_view text) {
    std::string out(text);
    for (std::size_t i = 0; i < out.size(); ++i) {
        const auto lead = static_cast<unsigned char>(out[i]);
        if (lead >= 'A' && lead <= 'Z') {
            out[i] = static_cast<char>(lead - 'A' + 'a');
        } else if (lead >= 0xC3 && lead <= 0xC5 && i + 1 < out.size()) { // U+00C0..U+017F
            const unsigned c = lowerLatin((lead & 0x1FU) << 6 | (static_cast<unsigned char>(out[i + 1]) & 0x3FU));
            out[i] = static_cast<char>(0xC0 | c >> 6);
            out[++i] = static_cast<char>(0x80 | (c & 0x3F));
        }
    }
    while (out.size() > 1 && out.back() == '/') {
        out.pop_back();
    }
    return out;
}

} // namespace

NameError checkFileName(std::string_view name) {
    if (name.find_first_not_of(' ') == std::string_view::npos) {
        return NameError::Empty;
    }
    if (utf16Length(name) > 255) {
        return NameError::TooLong;
    }
    for (const char c : name) {
        const auto byte = static_cast<unsigned char>(c);
        if (byte < 0x20 || byte == 0x7F || std::string_view("\\/:*?\"<>|").find(c) != std::string_view::npos) {
            return NameError::BadCharacter;
        }
    }
    if (name.back() == '.' || name.back() == ' ' || name.front() == ' ') {
        return NameError::BadEnding;
    }
    return NameError::None;
}

SplitName splitPackageName(std::string_view name, bool isDir) {
    if (!isDir && packageKindFromName(name) != PackageKind::None) {
        const auto dot = name.rfind('.');
        return {std::string(name.substr(0, dot)), std::string(name.substr(dot))};
    }
    return {std::string(name), {}};
}

bool isSameOrInside(std::string_view path, std::string_view dir) {
    const std::string p = lowered(path);
    std::string d = lowered(dir);
    if (p == d) {
        return true;
    }
    if (d.back() != '/') {
        d += '/';
    }
    return p.starts_with(d);
}

bool isModifiablePath(std::string_view path) {
    const bool absolute = path.starts_with('/') || path.find(":/") != std::string_view::npos;
    if (!absolute || !parentPath(path)) {
        return false;
    }
    std::size_t start = 0;
    while (start <= path.size()) {
        const auto end = std::min(path.find('/', start), path.size());
        const auto part = path.substr(start, end - start);
        if (part == "." || part == "..") {
            return false;
        }
        start = end + 1;
    }
    return true;
}

PathSet::PathSet(const std::vector<std::string>& paths) {
    for (const auto& path : paths) {
        m_paths.insert(lowered(path));
    }
}

bool PathSet::covers(std::string_view path) const {
    return m_paths.contains(lowered(path)) || coversParent(path);
}

bool PathSet::coversParent(std::string_view path) const {
    const std::string full = lowered(path);
    for (auto slash = full.rfind('/'); slash != std::string::npos && slash > 0; slash = full.rfind('/', slash - 1)) {
        if (m_paths.contains(std::string_view(full).substr(0, slash))) {
            return true;
        }
    }
    return false;
}

} // namespace core
