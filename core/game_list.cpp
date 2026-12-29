#include "core/game_list.hpp"

#include "core/listing.hpp"
#include "core/title.hpp"

#include <borealis/extern/nlohmann/json.hpp>

#include <algorithm>
#include <array>

namespace core {
namespace {

using Json = nlohmann::json;
using Cells = std::vector<std::string>;

std::string_view trim(std::string_view text) {
    constexpr std::string_view space = " \t\r\n";
    const auto first = text.find_first_not_of(space);
    return first == std::string_view::npos ? std::string_view{}
                                           : text.substr(first, text.find_last_not_of(space) - first + 1);
}

bool isUtf8(std::string_view text) {
    std::size_t i = 0;
    while (i < text.size()) {
        const auto lead = static_cast<unsigned char>(text[i]);
        const std::size_t more = lead < 0x80 ? 0 : lead >= 0xC2 && lead < 0xE0 ? 1 : (lead & 0xF0) == 0xE0 ? 2 : lead >= 0xF0 && lead < 0xF5 ? 3 : 4;
        if (more == 4 || more > text.size() - i - 1 || lead == 0) {
            return false;
        }
        for (std::size_t k = 1; k <= more; ++k) {
            if ((static_cast<unsigned char>(text[i + k]) & 0xC0) != 0x80) {
                return false;
            }
        }
        i += more + 1;
    }
    return true;
}

// Sütun ve alan adları: "Title_ID", "title id", "titleId" hepsi "titleid".
std::string fieldKey(std::string_view text) {
    std::string out;
    for (const char c : trim(text)) {
        if (c >= 'A' && c <= 'Z') {
            out += static_cast<char>(c - 'A' + 'a');
        } else if (c != '_' && c != '-' && c != ' ') {
            out += c;
        }
    }
    return out;
}

template <std::size_t N>
bool isOneOf(const std::string& key, const std::array<std::string_view, N>& names) {
    return std::find(names.begin(), names.end(), key) != names.end();
}

bool isIdField(const std::string& key) {
    return isOneOf(key, std::array<std::string_view, 3>{"titleid", "id", "tid"});
}

bool isNameField(const std::string& key) {
    return isOneOf(key, std::array<std::string_view, 7>{"name", "title", "game", "ad", "isim", "oyun", "oyunadı"});
}

std::optional<std::uint64_t> idFromCell(std::string_view cell) {
    cell = trim(cell);
    if (cell.starts_with("0x") || cell.starts_with("0X")) {
        cell.remove_prefix(2);
    }
    return parseTitleId(cell);
}

void addLine(ParsedList& out, std::string_view name, std::optional<std::uint64_t> id = std::nullopt) {
    name = trim(name);
    if (name.empty() && !id) {
        return;
    }
    const NameInfo info = parseName(name);
    ListLine line;
    line.name = name;
    line.titleId = id ? id : info.titleId;
    line.conflicting = !id && info.conflicting;
    line.text = name.empty() ? formatTitleId(*id) : std::string(name);
    out.lines.push_back(std::move(line));
}

// "1. Oyun" ve "2) Oyun": sıra numarası adın parçası değildir.
std::string_view dropNumbering(std::string_view line) {
    const auto digits = line.find_first_not_of("0123456789");
    if (digits != 0 && digits != std::string_view::npos && digits <= 4 && (line[digits] == '.' || line[digits] == ')') &&
        digits + 1 < line.size() && (line[digits + 1] == ' ' || line[digits + 1] == '\t')) {
        return trim(line.substr(digits + 1));
    }
    return line;
}

void parseTxt(std::string_view content, ParsedList& out) {
    while (!content.empty()) {
        const auto end = std::min(content.find('\n'), content.size());
        const auto line = trim(content.substr(0, end));
        content.remove_prefix(std::min(end + 1, content.size()));
        if (!line.starts_with('#')) {
            addLine(out, dropNumbering(line));
        }
    }
}

char csvSeparator(std::string_view content) {
    const auto first = content.substr(0, content.find('\n'));
    char best = ',';
    std::ptrdiff_t most = 0;
    for (const char c : {',', ';', '\t'}) {
        const auto count = std::count(first.begin(), first.end(), c);
        if (count > most) {
            most = count;
            best = c;
        }
    }
    return best;
}

std::vector<Cells> csvRows(std::string_view content) {
    const char separator = csvSeparator(content);
    std::vector<Cells> rows;
    Cells row;
    std::string cell;
    bool quoted = false;
    const auto endCell = [&] {
        row.emplace_back(trim(cell));
        cell.clear();
    };
    const auto endRow = [&] {
        endCell();
        rows.push_back(std::move(row));
        row.clear();
    };
    for (std::size_t i = 0; i < content.size(); ++i) {
        const char c = content[i];
        if (quoted) {
            if (c != '"') {
                cell += c;
            } else if (i + 1 < content.size() && content[i + 1] == '"') {
                cell += content[++i];
            } else {
                quoted = false;
            }
        } else if (c == '"' && trim(cell).empty()) {
            cell.clear();
            quoted = true;
        } else if (c == separator) {
            endCell();
        } else if (c == '\n') {
            endRow();
        } else {
            cell += c;
        }
    }
    endRow();
    return rows;
}

void parseCsv(std::string_view content, ParsedList& out) {
    const auto rows = csvRows(content);
    std::optional<std::size_t> idColumn;
    std::optional<std::size_t> nameColumn;
    for (std::size_t i = 0; i < rows.front().size(); ++i) {
        const std::string key = fieldKey(rows.front()[i]);
        if (!idColumn && isIdField(key)) {
            idColumn = i;
        } else if (!nameColumn && isNameField(key)) {
            nameColumn = i;
        }
    }
    const bool header = idColumn || nameColumn;
    const auto hasLetter = [](const std::string& text) {
        return std::any_of(text.begin(), text.end(), [](unsigned char c) {
            return c >= 0x80 || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
        });
    };
    for (std::size_t r = header ? 1 : 0; r < rows.size(); ++r) {
        const Cells& row = rows[r];
        if (row.front().starts_with('#')) {
            continue;
        }
        if (header) {
            const auto cell = [&row](std::optional<std::size_t> i) { return i && *i < row.size() ? row[*i] : std::string{}; };
            addLine(out, cell(nameColumn), idFromCell(cell(idColumn)));
            continue;
        }
        // Başlık satırı yok: Title ID'ye benzeyen hücre kimlik, harf içeren ilk hücre addır.
        std::optional<std::uint64_t> id;
        std::string name;
        for (const auto& cell : row) {
            if (const auto found = idFromCell(cell)) {
                id = id ? id : found;
            } else if (!cell.empty() && (name.empty() || (!hasLetter(name) && hasLetter(cell)))) {
                name = cell;
            }
        }
        addLine(out, name, id);
    }
}

void addJson(ParsedList& out, const Json& item) {
    if (item.is_string()) {
        const auto& text = item.get_ref<const std::string&>();
        addLine(out, text);
        return;
    }
    if (!item.is_object()) {
        return;
    }
    std::string name;
    std::optional<std::uint64_t> id;
    for (const auto& [key, value] : item.items()) {
        if (!value.is_string()) {
            continue;
        }
        const auto& text = value.get_ref<const std::string&>();
        const std::string field = fieldKey(key);
        if (isIdField(field)) {
            id = id ? id : idFromCell(text);
        } else if (isNameField(field) && name.empty()) {
            name = text;
        }
    }
    addLine(out, name, id);
}

bool parseJson(std::string_view content, ParsedList& out) {
    const Json root = Json::parse(content, nullptr, false, true);
    const Json* list = root.is_array() ? &root : nullptr;
    if (root.is_object()) { // {"games": [...]}: içindeki ilk dizi
        for (const auto& [key, value] : root.items()) {
            if (!list && value.is_array()) {
                list = &value;
            }
        }
    }
    if (!list) {
        return false;
    }
    for (const auto& item : *list) {
        addJson(out, item);
    }
    return true;
}

} // namespace

std::optional<ListFormat> listFormatFromName(std::string_view fileName) {
    const auto dot = fileName.rfind('.');
    if (dot == std::string_view::npos || isHiddenName(fileName)) {
        return std::nullopt;
    }
    const std::string extension = fieldKey(fileName.substr(dot + 1));
    if (extension == "txt") return ListFormat::Txt;
    if (extension == "csv") return ListFormat::Csv;
    if (extension == "json") return ListFormat::Json;
    return std::nullopt;
}

ParsedList parseList(std::string_view content, ListFormat format) {
    ParsedList out;
    if (content.starts_with("\xEF\xBB\xBF")) {
        content.remove_prefix(3);
    }
    if (!isUtf8(content)) {
        out.error = ListError::NotUtf8;
        return out;
    }
    if (format == ListFormat::Txt) {
        parseTxt(content, out);
    } else if (format == ListFormat::Csv) {
        parseCsv(content, out);
    } else if (!trim(content).empty() && !parseJson(content, out)) {
        out.error = ListError::BadJson;
        return out;
    }
    if (out.lines.empty()) {
        out.error = ListError::Empty;
    }
    return out;
}

} // namespace core
