// Liste satırlarını diskteki oyunlarla eşleştirir. Yalnız kesin eşleşme
// "Bulundu" olur; benzerler aday gösterilir, seçim kullanıcınındır.
#pragma once

#include "core/game_list.hpp"
#include "core/library.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace core {

// Büyük/küçük harf, noktalama, ™/®, aksan ve Türkçe harf, fazla boşluk ve
// II-XX Roma rakamı farkını siler; "nsp", "v1.0" gibi ekleri atar.
std::string normalizeName(std::string_view text);
// Yalnız harf farklarını siler (büyük/küçük, aksan, noktalama); sayılar ve ekler kalır.
std::string foldText(std::string_view text);

enum class MatchGroup { Found, Unsure, Missing };

struct Match {
    ListLine line;
    MatchGroup group = MatchGroup::Missing;
    std::optional<std::size_t> game;     // Library::games sırası
    std::vector<std::size_t> candidates; // en benzer önce
    bool chosen = false;                 // kullanıcı seçti ya da "hiçbiri" dedi
};

std::vector<Match> matchList(const std::vector<ListLine>& lines, const Library& library);

// Kullanıcının seçimi; boşsa "hiçbiri" (satır Bulunamadı'ya geçer).
void choose(Match& match, std::optional<std::size_t> game);

// Bulunan oyunlar liste sırasıyla, her oyun bir kez.
std::vector<std::size_t> selectedGames(const std::vector<Match>& matches);

// missing.txt içeriği: satır başına bir ad; yeniden liste olarak kullanılabilir.
std::string missingText(const std::vector<Match>& matches);

} // namespace core
