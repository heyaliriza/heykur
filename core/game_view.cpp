#include "core/game_view.hpp"

#include "core/matching.hpp"
#include "core/title.hpp"

#include <algorithm>
#include <sstream>

namespace core {
namespace {

bool containsWords(const std::string& text, const std::string& words) {
    std::istringstream in(words);
    std::string word;
    bool any = false;
    while (in >> word) {
        if (text.find(word) == std::string::npos) {
            return false;
        }
        any = true;
    }
    return any;
}

} // namespace

bool matchesSearch(std::string_view name, std::string_view search) {
    if (search.find_first_not_of(' ') == std::string_view::npos) {
        return true;
    }
    // İkinci deneme "final fantasy vii" ile "Final Fantasy 7"yi buluşturur.
    return containsWords(foldText(name), foldText(search)) || containsWords(normalizeName(name), normalizeName(search));
}

std::vector<std::size_t> viewGames(const Library& library, std::string_view search, GameSort sort,
                                   const std::vector<InstallState>& states) {
    std::vector<std::size_t> out;
    for (std::size_t i = 0; i < library.games.size(); ++i) {
        const auto& game = library.games[i];
        if (matchesSearch(game.name.empty() ? formatTitleId(game.baseId) : game.name, search)) {
            out.push_back(i);
        }
    }
    // Library::games zaten ada göre sıralıdır; eşitler o sırada kalır.
    if (sort == GameSort::Size) {
        std::stable_sort(out.begin(), out.end(),
                         [&](std::size_t a, std::size_t b) { return library.games[a].size > library.games[b].size; });
    } else if (sort == GameSort::Missing && states.size() == library.games.size()) {
        std::stable_sort(out.begin(), out.end(), [&](std::size_t a, std::size_t b) { return states[a] < states[b]; });
    }
    return out;
}

std::string selectionText(const Library& library, const std::set<std::uint64_t>& baseIds) {
    std::string out;
    for (const auto& game : library.games) {
        if (baseIds.contains(game.baseId)) {
            // '#' ile başlayan satır listede yorumdur.
            const auto start = game.name.find_first_not_of("# ");
            const std::string name = start == std::string::npos ? std::string{} : game.name.substr(start) + " ";
            out += name + "[" + formatTitleId(game.baseId) + "]\n";
        }
    }
    return out;
}

} // namespace core
