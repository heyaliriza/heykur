// Oyunlar ekranının görünümü: arama, sıralama ve seçimin liste dosyası.
#pragma once

#include "core/installed.hpp"

#include <cstddef>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace core {

enum class GameSort { Name, Size, Missing };

// Her sözcüğün herhangi bir parçası yeter: "zel wil" -> "Zelda Breath of the Wild".
bool matchesSearch(std::string_view name, std::string_view search);

// Library::games sıra numaraları. states boşsa konsolun durumu bilinmiyordur, Missing ada göre sıralar.
std::vector<std::size_t> viewGames(const Library& library, std::string_view search, GameSort sort,
                                   const std::vector<InstallState>& states);

// TXT liste: satır başına "Ad [Title ID]"; başka konsolda da aynı oyunları bulur.
std::string selectionText(const Library& library, const std::set<std::uint64_t>& baseIds);

} // namespace core
