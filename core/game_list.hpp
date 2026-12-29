// Kullanıcının oyun listesi: TXT, CSV ve JSON (UTF-8, BOM olabilir).
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace core {

struct ListLine {
    std::string text; // ekranda ve missing.txt'de görünen hâli
    std::string name; // eşleştirilecek ad
    std::optional<std::uint64_t> titleId;
    bool conflicting = false; // satırda birden çok farklı Title ID var
};

enum class ListFormat { Txt, Csv, Json };
enum class ListError { None, NotUtf8, BadJson, Empty };

struct ParsedList {
    std::vector<ListLine> lines;
    ListError error = ListError::None;
};

std::optional<ListFormat> listFormatFromName(std::string_view fileName);
ParsedList parseList(std::string_view content, ListFormat format);

} // namespace core
