#include "ui/library_activity.hpp"

#include "ui/error_text.hpp"
#include "ui/game_activity.hpp"
#include "ui/game_text.hpp"
#include "ui/icons.hpp"
#include "ui/list_save.hpp"
#include "ui/summary_activity.hpp"
#include "ui/text.hpp"

#include <algorithm>

namespace ui {
namespace {

std::string problemText(core::Problem problem) {
    switch (problem) {
    case core::Problem::NoTitleId:
        return tr("library/problem_no_id");
    case core::Problem::Conflicting:
        return tr("library/problem_conflicting");
    case core::Problem::Unreadable:
        return tr("library/problem_unreadable");
    case core::Problem::NotPackage:
        return tr("library/problem_not_package");
    case core::Problem::MissingPart:
        return tr("library/problem_missing_part");
    case core::Problem::None:
        break;
    }
    return {};
}

std::string stateText(core::InstallState state) {
    switch (state) {
    case core::InstallState::Missing:
        return tr("library/state_missing");
    case core::InstallState::UpdateMissing:
        return tr("library/state_update");
    case core::InstallState::DlcMissing:
        return tr("library/state_dlc");
    case core::InstallState::Complete:
        break;
    }
    return tr("library/state_installed");
}

} // namespace

LibraryActivity::LibraryActivity(AppState& state, std::string driveId)
    : ScanActivity(state, std::move(driveId), tr("library/title")) {}

void LibraryActivity::onReady() {
    addAction(brls::BUTTON_X, tr("library/scan"), [this] {
        if (m_scan) {
            showMenu();
        } else {
            rescan();
        }
    });
    addAction(brls::BUTTON_Y, tr("library/install"), [this] { installSelected(); });
    addAction(brls::BUTTON_RB, tr("library/missing"), [this] { selectMissing(); });
    addAction(brls::BUTTON_BACK, tr("library/search"), [this] { search(); }, true);
    scan();
}

void LibraryActivity::onScanCleared() {
    m_view.clear();
    m_states.clear();
    setChip({});
    setAction(brls::BUTTON_X, tr("library/scan"));
    setAction(brls::BUTTON_Y, tr("library/install"), false);
    setAction(brls::BUTTON_RB, tr("library/missing"), false);
    setAction(brls::BUTTON_BACK, tr("library/search"), false);
}

const core::Game* LibraryActivity::gameAt(std::size_t row) const {
    return m_scan && row < m_view.size() ? &m_scan->library.games[m_view[row]] : nullptr;
}

Row LibraryActivity::gameRow(std::size_t row) const {
    const auto& game = *gameAt(row);
    const bool selected = m_selected.contains(game.baseId);
    const std::string state = m_states.empty() ? std::string{} : stateText(m_states[m_view[row]]) + "  ·  ";
    return {.icon = selected ? icon::kCheck : icon::kGame,
            .title = gameTitle(game),
            .subtitle = gameSummary(m_scan->library, game) + (m_patched.contains(game.baseId) ? "  ·  " + tr("library/patch") : std::string{}),
            .detail = state + (selected ? tr("library/selected") : core::formatBytes(game.size)),
            .tone = selected ? Tone::Accent : game.bases.empty() ? Tone::Warning : Tone::Neutral};
}

void LibraryActivity::updateControls() {
    const std::size_t count = m_selected.size();
    std::uint64_t bytes = 0; // aramada görünmeyen seçililer de sayılır
    for (const auto& game : m_scan->library.games) {
        bytes += m_selected.contains(game.baseId) ? game.size : 0;
    }
    setChip(count ? tr("library/selected_total", count, core::formatBytes(bytes)) : std::string{}, Tone::Accent);
    setAction(brls::BUTTON_X, tr("library/menu"));
    setAction(brls::BUTTON_Y, tr("library/install"), count || !m_view.empty());
    setAction(brls::BUTTON_RB, tr("library/missing"), !m_states.empty() && !m_view.empty());
    setAction(brls::BUTTON_BACK, tr("library/search"), !m_scan->library.games.empty());
}

void LibraryActivity::onScanned() {
    std::set<std::uint64_t> present;
    for (const auto& game : m_scan->library.games) {
        present.insert(game.baseId);
    }
    m_patched.clear();
    for (const auto& patch : m_scan->patches) {
        m_patched.insert(core::patchGameId(patch.titleId));
    }
    std::erase_if(m_selected, [&present](std::uint64_t id) { return !present.contains(id); });
    refreshView(false);
    readInstalled();
}

// Görünümü baştan kurar: tarama, arama, sıralama ya da konsol değişti.
void LibraryActivity::refreshView(bool keepFocus) {
    const auto& library = m_scan->library;
    const auto focused = focusedRow();
    const auto* game = keepFocus && focused ? gameAt(*focused) : nullptr;
    m_view = core::viewGames(library, m_search, m_sort, m_states);
    std::uint64_t total = 0;
    std::size_t focus = 0;
    std::vector<Row> rows;
    rows.reserve(m_view.size());
    for (std::size_t i = 0; i < m_view.size(); ++i) {
        total += gameAt(i)->size;
        focus = gameAt(i) == game ? i : focus;
        rows.push_back(gameRow(i));
    }
    std::string subtitle = tr("library/summary", m_view.size(), core::formatBytes(total));
    if (!m_search.empty()) {
        subtitle = tr("library/searching", m_search) + "  ·  " + subtitle;
    }
    if (m_sort != core::GameSort::Name) {
        subtitle += "  ·  " + tr(m_sort == core::GameSort::Size ? "library/sorted_size" : "library/sorted_missing");
    }
    if (!m_scan->failedFolders.empty()) {
        subtitle += "  ·  " + tr("library/failed_folders", m_scan->failedFolders.size());
    }
    setHeader(tr("library/title"), subtitle);
    if (rows.empty()) {
        rows.push_back(library.games.empty()
                           ? Row{.icon = icon::kGame, .title = tr("library/empty"), .subtitle = tr("library/empty_detail")}
                           : Row{.icon = icon::kGame, .title = tr("library/no_match"), .subtitle = tr("library/no_match_detail")});
    }
    setRows(std::move(rows), focus);
    updateControls();
}

void LibraryActivity::refreshGames() {
    for (std::size_t i = 0; i < m_view.size(); ++i) {
        updateRow(i, gameRow(i));
    }
    updateControls();
}

// Kuyruktan ya da "Yüklü oyunlar"dan dönünce de okunur; konsol okunamazsa durumlar yazılmaz.
void LibraryActivity::readInstalled() {
    brls::async([this, closed = closedFlag(), ticket = ++m_installedTicket, scan = m_scan, list = m_state.services.listInstalledTitles] {
        core::InstalledTitles installed;
        const auto rc = list(installed);
        std::vector<core::InstallState> states;
        for (const auto& game : scan->library.games) {
            if (!rc) {
                states.push_back(core::installState(scan->library, game, installed));
            }
        }
        brls::sync([this, closed, ticket, scan, rc, states = std::move(states)] {
            if (closed->load() || ticket != m_installedTicket || scan != m_scan) {
                return;
            }
            if (rc) {
                brls::Logger::warning("yüklü oyunlar okunamadı: 0x{:X}", rc);
            }
            if (states == m_states) {
                return;
            }
            m_states = states;
            if (m_sort == core::GameSort::Missing) {
                refreshView(true); // sıra değişebilir
            } else {
                refreshGames();
            }
        });
    });
}

void LibraryActivity::onResume() {
    ScanActivity::onResume();
    if (m_scan) {
        readInstalled();
    }
}

void LibraryActivity::onBack() {
    if (m_scan && !m_search.empty()) {
        m_search.clear();
        refreshView(true);
        return;
    }
    ScanActivity::onBack();
}

void LibraryActivity::search() {
    if (!m_scan) {
        return;
    }
    m_state.services.askText(tr("library/search_title"), tr("library/search_hint"), m_search,
                             [this, closed = closedFlag()](const std::string& typed) {
                                 if (closed->load() || !m_scan) {
                                     return;
                                 }
                                 m_search = trim(typed);
                                 refreshView(false);
                             });
}

void LibraryActivity::chooseSort() {
    std::vector<std::string> names{tr("library/sort_name"), tr("library/sort_size")};
    if (!m_states.empty()) {
        names.push_back(tr("library/sort_missing"));
    }
    const auto selected = static_cast<int>(m_sort) < static_cast<int>(names.size()) ? static_cast<int>(m_sort) : 0;
    brls::Application::pushActivity(new brls::Activity(new brls::Dropdown(
        tr("library/sort"), names, [](int) {}, selected, [this, closed = closedFlag()](int index) {
            brls::sync([this, closed, index] {
                if (!closed->load() && m_scan && index >= 0) {
                    m_sort = static_cast<core::GameSort>(index);
                    refreshView(false);
                }
            });
        })));
}

void LibraryActivity::saveSelection() {
    if (m_selected.empty()) {
        return showMessage(tr("library/save_empty"));
    }
    saveList(m_state, m_driveId, core::selectionText(m_scan->library, m_selected));
}

void LibraryActivity::showMenu() {
    const auto& library = m_scan->library;
    std::vector<std::string> names;
    std::vector<std::function<void()>> actions;
    const auto add = [&](const std::string& name, std::function<void()> action) {
        names.push_back(name);
        actions.push_back(std::move(action));
    };
    if (!library.games.empty()) {
        add(tr("library/search_menu"), [this] { search(); });
        add(tr(m_selected.empty() ? "library/select_all" : "library/select_none"), [this] { toggleAll(); });
        add(tr("library/save"), [this] { saveSelection(); });
        add(tr("library/sort"), [this] { chooseSort(); });
    }
    if (const auto row = focusedRow(); row && gameAt(*row)) {
        add(tr("library/packages"), [this, game = m_view[*row]] {
            brls::Application::pushActivity(new GameActivity(m_state, m_driveId, m_scan, game));
        });
    }
    add(tr("library/rescan"), [this] { rescan(); });
    if (const std::size_t unknown = library.unrecognized.size()) {
        add(tr("library/unrecognized_count", unknown), [this] { showUnrecognized(); });
    }
    auto* menu = new brls::Dropdown(
        tr("library/menu"), names, [](int) {}, -1,
        [scan = m_scan, this, actions, closed = closedFlag()](int index) {
            // Menü kapandıktan sonra çalışır; bu arada disk çıkmışsa liste değişmiştir.
            brls::sync([scan, this, actions, index, closed] {
                if (!closed->load() && index >= 0 && m_scan == scan) {
                    actions.at(static_cast<std::size_t>(index))();
                }
            });
        });
    brls::Application::pushActivity(new brls::Activity(menu));
}

// Arama açıkken yalnız görünenler seçilir.
void LibraryActivity::toggleAll() {
    if (m_selected.empty()) {
        for (std::size_t i = 0; i < m_view.size(); ++i) {
            m_selected.insert(gameAt(i)->baseId);
        }
    } else {
        m_selected.clear();
    }
    refreshGames();
}

void LibraryActivity::selectMissing() {
    if (m_states.empty() || m_view.empty()) {
        return;
    }
    m_selected.clear();
    for (const auto index : m_view) {
        const auto& game = m_scan->library.games[index];
        if (core::canComplete(game, m_states[index])) {
            m_selected.insert(game.baseId);
        }
    }
    refreshGames();
    brls::Application::notify(m_selected.empty() ? tr("library/nothing_missing") : tr("library/missing_selected", m_selected.size()));
}

// Kuyruk her oyunda önce base'i, sonra en yeni update'i yükler.
void LibraryActivity::installSelected() {
    if (!m_scan) {
        return;
    }
    const auto& library = m_scan->library;
    std::vector<std::size_t> games;
    for (std::size_t i = 0; i < library.games.size(); ++i) {
        if (m_selected.contains(library.games[i].baseId)) {
            games.push_back(i);
        }
    }
    if (const auto row = focusedRow(); games.empty() && row && gameAt(*row)) {
        games.push_back(m_view[*row]);
    }
    if (!games.empty()) {
        brls::Application::pushActivity(new SummaryActivity(m_state, m_driveId, m_scan, std::move(games)));
    }
}

void LibraryActivity::showUnrecognized() {
    if (!m_scan || m_scan->library.unrecognized.empty()) {
        return;
    }
    std::vector<Row> rows;
    for (const std::size_t index : m_scan->library.unrecognized) {
        const auto& package = m_scan->library.packages[index];
        rows.push_back({.icon = icon::kHelp,
                        .title = core::baseName(package.path),
                        .subtitle = problemText(package.problem),
                        .detail = core::formatBytes(package.size),
                        .tone = Tone::Warning});
    }
    brls::Application::pushActivity(
        new InfoListActivity(tr("library/unrecognized"), tr("library/unrecognized_detail"), std::move(rows), m_state.services.askText));
}

std::string LibraryActivity::rowAction(std::size_t row) const {
    const auto* game = gameAt(row);
    return game ? tr(m_selected.contains(game->baseId) ? "app/remove" : "app/select") : std::string{};
}

void LibraryActivity::onRow(std::size_t row) {
    const auto* game = gameAt(row);
    if (!game) {
        return;
    }
    if (m_selected.erase(game->baseId) == 0) {
        m_selected.insert(game->baseId);
    }
    updateRow(row, gameRow(row));
    updateControls();
}

} // namespace ui
