#include "core/library.hpp"

#include <algorithm>
#include <charconv>
#include <map>

namespace core {
namespace {

constexpr std::string_view kCacheHeader = "toplu-yukleyici-onbellek 2";

template <typename T>
bool parseNumber(std::string_view text, T& out, int base = 10) {
    const auto result = std::from_chars(text.data(), text.data() + text.size(), out, base);
    return !text.empty() && result.ec == std::errc{} && result.ptr == text.data() + text.size();
}

// Yüksek sürüm önce; sürümü bilinmeyen sonda; eşitlikte yol sırası.
bool newerFirst(const Package& a, const Package& b) {
    if (a.version != b.version) {
        return a.version.has_value() != b.version.has_value() ? a.version.has_value() : *a.version > *b.version;
    }
    return naturalLess(a.path, b.path);
}

std::string gameName(const std::vector<Package>& packages, const Game& game) {
    for (const auto* list : {&game.bases, &game.updates, &game.dlcs}) {
        for (const std::size_t index : *list) {
            if (auto name = displayName(baseName(packages[index].path)); !name.empty()) {
                return name;
            }
        }
    }
    return formatTitleId(game.baseId);
}

} // namespace

void identify(Package& package, const std::vector<std::uint64_t>& tickets) {
    const NameInfo name = parseName(baseName(package.path));
    package.version = name.version;
    if (name.titleId) {
        package.titleId = *name.titleId;
        package.source = IdSource::FileName;
        return;
    }
    if (tickets.empty()) {
        package.problem = name.conflicting ? Problem::Conflicting : Problem::NoTitleId;
        return;
    }
    // Aynı oyunun birden çok içeriği tek pakette olabilir: base varsa base,
    // yoksa update, yoksa ilk DLC temsil eder. Farklı oyunlarda tahmin yok.
    std::uint64_t best = tickets.front();
    for (const std::uint64_t id : tickets) {
        if (baseTitleId(id) != baseTitleId(best)) {
            package.problem = Problem::Conflicting;
            return;
        }
        if (titleType(id) < titleType(best) || (titleType(id) == titleType(best) && id < best)) {
            best = id;
        }
    }
    package.titleId = best;
    package.source = IdSource::Ticket;
}

void identifyByContent(Package& package, const std::vector<TitleIdentity>& titles) {
    if (titles.empty()) {
        return;
    }
    const bool oneGame = std::all_of(titles.begin(), titles.end(), [&titles](const TitleIdentity& title) {
        return title.applicationId == titles.front().applicationId;
    });
    // Birden çok oyunlu kart ilk oyununun altında durur; yüklenince hepsi kurulur.
    // Oyunsuz, karışık update ya da DLC paketinin yeri belli değildir.
    const TitleIdentity* best = nullptr;
    for (const auto& title : titles) {
        const auto type = titleType(title.id);
        if (!oneGame && type != TitleType::Base) {
            continue;
        }
        if (!best || type < titleType(best->id) || (type == titleType(best->id) && title.id < best->id)) {
            best = &title;
        }
    }
    if (!best) {
        package.titleId = 0;
        package.source = IdSource::None;
        package.problem = Problem::Conflicting;
        return;
    }
    package.titleId = best->id;
    package.version = best->version;
    package.source = IdSource::Content;
    package.problem = Problem::None;
}

Library buildLibrary(std::vector<Package> packages) {
    Library out;
    out.packages = std::move(packages);
    const auto& all = out.packages;

    std::map<std::uint64_t, Game> games;
    for (std::size_t i = 0; i < all.size(); ++i) {
        const Package& package = all[i];
        if (package.problem != Problem::None) {
            out.unrecognized.push_back(i);
            continue;
        }
        Game& game = games[baseTitleId(package.titleId)];
        game.baseId = baseTitleId(package.titleId);
        switch (titleType(package.titleId)) {
            case TitleType::Base: game.bases.push_back(i); break;
            case TitleType::Update: game.updates.push_back(i); break;
            case TitleType::Dlc: game.dlcs.push_back(i); break;
        }
    }

    const auto order = [&all](std::size_t a, std::size_t b) { return newerFirst(all[a], all[b]); };
    for (auto& [id, game] : games) {
        std::sort(game.bases.begin(), game.bases.end(), order);
        std::sort(game.updates.begin(), game.updates.end(), order);
        game.updateUncertain =
            game.updates.size() > 1 && std::any_of(game.updates.begin(), game.updates.end(),
                                                   [&all](std::size_t i) { return !all[i].version.has_value(); });

        std::map<std::uint64_t, std::vector<std::size_t>> byDlc;
        for (const std::size_t i : game.dlcs) {
            byDlc[all[i].titleId].push_back(i);
        }
        game.dlcs.clear();
        for (auto& [dlcId, list] : byDlc) {
            game.dlcs.push_back(*std::min_element(list.begin(), list.end(), order));
        }

        game.name = gameName(all, game);
        if (!game.bases.empty()) {
            game.size += all[game.bases.front()].size;
        }
        if (!game.updates.empty()) {
            game.size += all[game.updates.front()].size;
        }
        for (const std::size_t i : game.dlcs) {
            game.size += all[i].size;
        }
        out.games.push_back(std::move(game));
    }
    std::sort(out.games.begin(), out.games.end(), [](const Game& a, const Game& b) {
        return a.name == b.name ? a.baseId < b.baseId : naturalLess(a.name, b.name);
    });
    std::sort(out.unrecognized.begin(), out.unrecognized.end(),
              [&all](std::size_t a, std::size_t b) { return naturalLess(all[a].path, all[b].path); });
    return out;
}

// Alanlar sekmeyle ayrılır; sekme ve satır sonu exFAT/FAT adlarında bulunamaz.
std::string serializeCache(const std::vector<Package>& packages) {
    std::string out(kCacheHeader);
    out += '\n';
    for (const auto& p : packages) {
        out += std::to_string(p.size) + '\t' + std::to_string(p.mtime) + '\t' + std::to_string(static_cast<int>(p.kind)) +
               '\t' + std::to_string(p.parts) + '\t' + formatTitleId(p.titleId) + '\t' +
               (p.version ? std::to_string(*p.version) : "-") + '\t' + std::to_string(static_cast<int>(p.source)) + '\t' +
               std::to_string(static_cast<int>(p.problem)) + '\t' + p.path + '\n';
    }
    return out;
}

std::unordered_map<std::string, Package> parseCache(std::string_view text) {
    std::unordered_map<std::string, Package> out;
    bool first = true;
    while (!text.empty()) {
        const auto end = text.find('\n');
        if (end == std::string_view::npos) {
            break; // yarım yazılmış son satır
        }
        std::string_view line = text.substr(0, end);
        text.remove_prefix(end + 1);
        if (first) {
            if (line != kCacheHeader) {
                return {};
            }
            first = false;
            continue;
        }
        std::string_view field[9];
        bool ok = true;
        for (int i = 0; i < 8 && ok; ++i) {
            const auto tab = line.find('\t');
            ok = tab != std::string_view::npos;
            if (ok) {
                field[i] = line.substr(0, tab);
                line.remove_prefix(tab + 1);
            }
        }
        field[8] = line;
        Package p;
        int kind = 0;
        int source = 0;
        int problem = 0;
        std::uint32_t version = 0;
        if (!ok || line.empty() || !parseNumber(field[0], p.size) || !parseNumber(field[1], p.mtime) ||
            !parseNumber(field[2], kind) || kind < 0 || kind > static_cast<int>(PackageKind::Xcz) ||
            !parseNumber(field[3], p.parts) || !parseNumber(field[4], p.titleId, 16) ||
            (field[5] != "-" && !parseNumber(field[5], version)) || !parseNumber(field[6], source) || source < 0 ||
            source > static_cast<int>(IdSource::Content) || !parseNumber(field[7], problem) || problem < 0 ||
            problem > static_cast<int>(Problem::NotPackage)) {
            continue;
        }
        if (field[5] != "-") {
            p.version = version;
        }
        p.kind = static_cast<PackageKind>(kind);
        p.source = static_cast<IdSource>(source);
        p.problem = static_cast<Problem>(problem);
        p.path = field[8];
        out[p.path] = std::move(p);
    }
    return out;
}

const Package* findUnchanged(const std::unordered_map<std::string, Package>& cache, const Package& found) {
    const auto it = cache.find(found.path);
    if (it == cache.end()) {
        return nullptr;
    }
    const Package& old = it->second;
    // Uzantısız bölünmüş klasörün türü yalnız başlıktan bilinir.
    const bool sameKind = found.kind == PackageKind::None || old.kind == found.kind;
    // Okuma hatası ve kimliğin bulunamaması geçici olabilir; o paket yeniden denenir.
    const bool settled = old.problem != Problem::Unreadable && old.problem != Problem::NoTitleId &&
                         old.problem != Problem::Conflicting;
    const bool same = old.size == found.size && old.mtime == found.mtime && sameKind && old.parts == found.parts && settled;
    return same ? &old : nullptr;
}

std::optional<std::uint32_t> splitPartIndex(std::string_view name) {
    std::uint32_t index = 0;
    if (name.size() != 2 || !parseNumber(name, index)) {
        return std::nullopt;
    }
    return index;
}

} // namespace core
