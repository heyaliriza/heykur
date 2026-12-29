#include "core/matching.hpp"

#include "core/title.hpp"

#include <algorithm>
#include <array>
#include <cstdint>

namespace core {
namespace {

using Words = std::vector<std::string>;

constexpr std::size_t kMaxCandidates = 8;

// U+00C0..U+00DF ve U+0100..U+017F harflerinin aksansız hâli.
constexpr std::string_view kLatin1 = "aaaaaaaceeeeiiiidnooooo ouuuuyts";
constexpr std::string_view kLatinA =
    "aaaaaaccccccccddddeeeeeeeeeegggggggghhhhiiiiiiiiiiiijjkkkllllllllllnnnnnnnnnoooooooorrrrrrsssssssstttttt"
    "uuuuuuuuuuuuwwyyyzzzzzzs";
static_assert(kLatin1.size() == 32 && kLatinA.size() == 128);

// Geçerli UTF-8 beklenir; bozuk bayt boşluk sayılır.
char32_t nextCodepoint(std::string_view text, std::size_t& i) {
    const auto byte = [&text](std::size_t at) { return at < text.size() ? static_cast<unsigned char>(text[at]) : 0U; };
    const unsigned lead = byte(i);
    const std::size_t more = lead < 0x80 ? 0 : (lead & 0xE0) == 0xC0 ? 1 : (lead & 0xF0) == 0xE0 ? 2 : (lead & 0xF8) == 0xF0 ? 3 : 4;
    if (more == 0 || more == 4) {
        ++i;
        return more == 0 ? lead : U' ';
    }
    char32_t value = lead & (0x3FU >> more);
    for (std::size_t k = 1; k <= more; ++k) {
        if ((byte(i + k) & 0xC0) != 0x80) {
            ++i;
            return U' ';
        }
        value = value << 6 | (byte(i + k) & 0x3FU);
    }
    i += more + 1;
    return value;
}

void appendUtf8(std::string& out, char32_t c) {
    if (c < 0x800) {
        out += static_cast<char>(0xC0 | c >> 6);
    } else {
        if (c < 0x10000) {
            out += static_cast<char>(0xE0 | c >> 12);
        } else {
            out += static_cast<char>(0xF0 | c >> 18);
            out += static_cast<char>(0x80 | (c >> 12 & 0x3F));
        }
        out += static_cast<char>(0x80 | (c >> 6 & 0x3F));
    }
    out += static_cast<char>(0x80 | (c & 0x3F));
}

void fold(std::string& out, char32_t c) {
    if (c >= 0xFF01 && c <= 0xFF5E) { // tam genişlikte ASCII
        c -= 0xFEE0;
    }
    if (c < 0x80) {
        const char x = static_cast<char>(c);
        if (x >= 'A' && x <= 'Z') {
            out += static_cast<char>(x - 'A' + 'a');
        } else if ((x >= 'a' && x <= 'z') || (x >= '0' && x <= '9')) {
            out += x;
        } else if (x == '&') {
            out += " and ";
        } else if (x == '+') {
            out += " plus "; // "Complete+" ayrı bir sürümdür
        } else if (x != '\'' && x != '`') {
            out += ' ';
        }
        return;
    }
    const bool ignored = c == 0xA9 || c == 0xAE || c == 0x2122 || c == 0xB4 || c == 0x2018 || c == 0x2019 ||
                         c == 0x02BC || (c >= 0x0300 && c <= 0x036F) || (c >= 0x200B && c <= 0x200F) || c == 0x2060 ||
                         c == 0xFEFF;
    if (ignored) {
        return;
    }
    if (c == 0xDF) {
        out += "ss";
    } else if (c == 0xC6 || c == 0xE6) {
        out += "ae";
    } else if (c == 0x152 || c == 0x153) {
        out += "oe";
    } else if (c == 0xFF) {
        out += 'y';
    } else if (c >= 0xC0 && c < 0x100) {
        out += kLatin1[(c - 0xC0) % 32];
    } else if (c >= 0x100 && c < 0x180) {
        out += kLatinA[c - 0x100];
    } else if ((c >= 0x2160 && c <= 0x216B) || (c >= 0x2170 && c <= 0x217B)) { // Ⅰ..Ⅻ, ⅰ..ⅻ
        out += ' ' + std::to_string((c & 0xF) + 1) + ' ';
    } else if (c < 0xC0 || (c >= 0x2000 && c < 0x2070) || (c >= 0x3000 && c < 0x3040)) {
        out += ' ';
    } else {
        appendUtf8(out, c);
    }
}

bool isDigit(char c) {
    return c >= '0' && c <= '9';
}

bool isNumber(const std::string& word) {
    return !word.empty() && isDigit(word.front());
}

// Dosya türü ve sürüm ekleri: "nsp", "v1.0", "v.123543", "(v65536)".
bool isNoise(std::string_view word) {
    while (!word.empty() && std::string_view("(),;").find(word.front()) != std::string_view::npos) word.remove_prefix(1);
    while (!word.empty() && std::string_view("(),;.").find(word.back()) != std::string_view::npos) word.remove_suffix(1);
    if (packageKindFromName("x." + std::string(word)) != PackageKind::None) {
        return true;
    }
    if (word.size() < 2 || (word[0] != 'v' && word[0] != 'V')) {
        return false;
    }
    word.remove_prefix(word[1] == '.' ? 2 : 1);
    return !word.empty() && isDigit(word.front()) &&
           word.find_first_not_of("0123456789.") == std::string_view::npos;
}

// İlk kelime hiçbir zaman ek sayılmaz: "V.90" bir oyun adı olabilir.
std::string dropNoise(std::string_view text) {
    std::string out;
    std::size_t i = 0;
    while (i < text.size()) {
        const auto end = std::min(text.find_first_of(" \t", i), text.size());
        auto word = text.substr(i, end - i);
        if (packageKindFromName(word) != PackageKind::None) { // "Oyun.nsp v1.0"
            word = word.substr(0, word.rfind('.'));
        }
        if (!word.empty() && (out.empty() || !isNoise(word))) {
            out += out.empty() ? "" : " ";
            out += word;
        }
        i = end + 1;
    }
    return out;
}

// Harf ve rakam sınırında da böler: "Zelda2" ile "Zelda 2" aynıdır.
Words split(std::string_view text) {
    Words out;
    std::string word;
    const auto end = [&] {
        if (isNumber(word)) {
            word.erase(0, std::min(word.find_first_not_of('0'), word.size() - 1));
        }
        if (!word.empty()) {
            out.push_back(std::move(word));
        }
        word.clear();
    };
    for (const char c : text) {
        if (c == ' ' || (!word.empty() && isDigit(word.back()) != isDigit(c))) {
            end();
        }
        if (c != ' ') {
            word += c;
        }
    }
    end();
    return out;
}

// Tek harfliler (I, V, X) burada yok: "Mega Man X" ile "Mega Man 10" ayrı oyundur.
void convertRoman(Words& words) {
    static constexpr std::array<std::string_view, 21> roman{
        "", "", "ii", "iii", "iv", "", "vi", "vii", "viii", "ix", "",
        "xi", "xii", "xiii", "xiv", "xv", "xvi", "xvii", "xviii", "xix", "xx"};
    for (auto& word : words) {
        const auto it = std::find(roman.begin(), roman.end(), word);
        if (it != roman.end()) {
            word = std::to_string(it - roman.begin());
        }
    }
}

Words loosened(Words words) {
    for (std::size_t i = 1; i < words.size(); ++i) {
        if (words[i] == "i") words[i] = "1";
        if (words[i] == "v") words[i] = "5";
        if (words[i] == "x") words[i] = "10";
    }
    return words;
}

std::string join(const Words& words, std::string_view separator) {
    std::string out;
    for (const auto& word : words) {
        out += out.empty() ? "" : separator;
        out += word;
    }
    return out;
}

// Bir harf ekleme, silme ya da değiştirme farkı.
bool almostEqual(std::string_view a, std::string_view b) {
    if (a.size() > b.size()) std::swap(a, b);
    if (b.size() - a.size() > 1) return false;
    std::size_t i = 0;
    while (i < a.size() && a[i] == b[i]) ++i;
    return a.substr(a.size() == b.size() ? std::min(i + 1, a.size()) : i) == b.substr(std::min(i + 1, b.size()));
}

bool similar(const std::string& a, const std::string& b) {
    if (a == b) return true;
    if (isNumber(a) || isNumber(b)) return false; // "2" ile "3" asla benzemez
    const auto& [shorter, longer] = std::minmax(a, b, [](const auto& x, const auto& y) { return x.size() < y.size(); });
    return (shorter.size() >= 3 && longer.starts_with(shorter)) || (shorter.size() >= 5 && almostEqual(a, b));
}

double weight(const std::string& word) {
    static constexpr std::array<std::string_view, 8> common{"the", "of", "a", "an", "and", "in", "to", "for"};
    return std::find(common.begin(), common.end(), word) != common.end() ? 0.2 : 1.0;
}

double coverage(const Words& words, const Words& in) {
    double total = 0;
    double found = 0;
    for (const auto& word : words) {
        total += weight(word);
        if (std::any_of(in.begin(), in.end(), [&word](const auto& other) { return similar(word, other); })) {
            found += weight(word);
        }
    }
    return total > 0 ? found / total : 0;
}

// 0: aday değil. Listedeki her sayı oyunun adında da olmalı.
double score(const Words& wanted, const Words& name) {
    if (wanted.empty() || name.empty()) {
        return 0;
    }
    if (join(wanted, "") == join(name, "")) {
        return 2;
    }
    for (const auto& word : wanted) {
        if (isNumber(word) && std::find(name.begin(), name.end(), word) == name.end()) {
            return 0;
        }
    }
    const double covered = coverage(wanted, name);
    return covered < 0.6 ? 0 : covered + 0.3 * coverage(name, wanted);
}

} // namespace

std::string foldText(std::string_view text) {
    const std::string in(text);
    std::string folded;
    for (std::size_t i = 0; i < in.size();) {
        fold(folded, nextCodepoint(in, i));
    }
    return join(split(folded), " ");
}

std::string normalizeName(std::string_view text) {
    std::string cleaned = displayName(text);
    if (cleaned.empty()) {
        cleaned = text;
    }
    Words words = split(foldText(dropNoise(cleaned)));
    convertRoman(words);
    return join(words, " ");
}

std::vector<Match> matchList(const std::vector<ListLine>& lines, const Library& library) {
    std::vector<std::string> keys;
    std::vector<Words> names;
    for (const auto& game : library.games) {
        keys.push_back(normalizeName(game.name));
        names.push_back(loosened(split(keys.back())));
    }

    std::vector<Match> out;
    out.reserve(lines.size());
    for (const auto& line : lines) {
        Match match;
        match.line = line;
        if (line.titleId) {
            const auto id = baseTitleId(*line.titleId);
            const auto it = std::find_if(library.games.begin(), library.games.end(),
                                         [id](const Game& game) { return game.baseId == id; });
            if (it != library.games.end()) {
                match.group = MatchGroup::Found;
                match.game = static_cast<std::size_t>(it - library.games.begin());
            }
            out.push_back(std::move(match));
            continue;
        }

        const std::string key = normalizeName(line.name);
        std::vector<std::size_t> exact;
        for (std::size_t i = 0; i < keys.size() && !key.empty(); ++i) {
            if (keys[i] == key) {
                exact.push_back(i);
            }
        }
        if (exact.size() == 1 && !line.conflicting) {
            match.group = MatchGroup::Found;
            match.game = exact.front();
            out.push_back(std::move(match));
            continue;
        }
        const Words wanted = loosened(split(key));
        std::vector<std::pair<double, std::size_t>> scored;
        for (std::size_t i = 0; i < names.size(); ++i) {
            if (const double s = score(wanted, names[i]); s > 0) {
                scored.emplace_back(s, i);
            }
        }
        std::stable_sort(scored.begin(), scored.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        for (std::size_t i = 0; i < scored.size() && i < kMaxCandidates; ++i) {
            match.candidates.push_back(scored[i].second);
        }
        match.group = match.candidates.empty() ? MatchGroup::Missing : MatchGroup::Unsure;
        out.push_back(std::move(match));
    }
    return out;
}

void choose(Match& match, std::optional<std::size_t> game) {
    match.game = game;
    match.group = game ? MatchGroup::Found : MatchGroup::Missing;
    match.chosen = true;
}

std::vector<std::size_t> selectedGames(const std::vector<Match>& matches) {
    std::vector<std::size_t> out;
    for (const auto& match : matches) {
        if (match.group == MatchGroup::Found && match.game && std::find(out.begin(), out.end(), *match.game) == out.end()) {
            out.push_back(*match.game);
        }
    }
    return out;
}

std::string missingText(const std::vector<Match>& matches) {
    std::string out;
    for (const auto& match : matches) {
        if (match.group == MatchGroup::Missing) {
            out += match.line.text + '\n';
        }
    }
    return out;
}

} // namespace core
