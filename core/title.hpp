// Title ID ve sürüm: dosya adından okuma, tür ve base hesabı.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace core {

enum class TitleType { Base, Update, Dlc };

TitleType titleType(std::uint64_t id);
// Update: id & ~0xFFF, DLC: (id - 0x1000) & ~0xFFF.
std::uint64_t baseTitleId(std::uint64_t id);
std::string formatTitleId(std::uint64_t id);

// Tam 16 hex hane; tüm metin olmalı.
std::optional<std::uint64_t> parseTitleId(std::string_view text);

struct NameInfo {
    std::optional<std::uint64_t> titleId;
    std::optional<std::uint32_t> version;
    bool conflicting = false; // adda birden çok farklı Title ID var
};
// "[0100XXXXXXXXXXXX][v65536]". "v1.0.2" gibi gösterim sürümleri sayı sayılmaz.
NameInfo parseName(std::string_view name);

// Köşeli parantezleri ve uzantıyı atar: "Zelda [0100..][v0].nsp" -> "Zelda".
std::string displayName(std::string_view fileName);

} // namespace core
