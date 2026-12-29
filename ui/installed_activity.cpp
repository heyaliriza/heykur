#include "ui/installed_activity.hpp"

#include "core/listing.hpp"
#include "core/title.hpp"
#include "ui/busy_activity.hpp"
#include "ui/icons.hpp"
#include "ui/text.hpp"

#include <algorithm>

namespace ui {
namespace {

constexpr std::size_t kNamesInQuestion = 5;

std::string nameOf(const platform::InstalledGame& game) {
    return game.name.empty() ? core::formatTitleId(game.id) : game.name;
}

std::uint64_t totalBytes(const std::vector<platform::InstalledGame>& games) {
    std::uint64_t total = 0;
    for (const auto& game : games) total += game.bytes;
    return total;
}

} // namespace

InstalledActivity::~InstalledActivity() {
    if (m_cancel) {
        m_cancel->store(true);
    }
}

void InstalledActivity::onReady() {
    addAction(brls::BUTTON_X, tr("installed/by_name"), [this] {
        if (!m_games.empty()) {
            m_byName = !m_byName;
            show();
        }
    });
    addAction(brls::BUTTON_Y, tr("installed/remove"), [this] { askRemove(); });
    load();
}

void InstalledActivity::load() {
    setHeader(tr("installed/title"), {});
    m_games.clear();
    m_selected.clear();
    updateControls();
    showLoading(tr("installed/reading"));
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    m_cancel = cancel;
    brls::async([this, cancel, list = m_state.services.listInstalledGames] {
        auto games = std::make_shared<std::vector<platform::InstalledGame>>();
        const auto rc = list(*games, *cancel, [this, cancel](std::size_t done, std::size_t total) {
            if (done % 5 == 0 || done == total) {
                brls::sync([this, cancel, done, total] {
                    if (!cancel->load()) {
                        setLoadingDetail(tr("summary/progress", done, total));
                    }
                });
            }
        });
        brls::sync([this, cancel, games, rc] {
            if (cancel->load()) {
                return;
            }
            m_cancel.reset();
            brls::Logger::info("konsolda {} oyun, 0x{:X}", games->size(), rc);
            if (rc) {
                setRows({Row{.icon = icon::kWarning, .title = tr("installed/read_error", rc), .tone = Tone::Warning}});
                return;
            }
            m_games = std::move(*games);
            show();
        });
    });
}

Row InstalledActivity::gameRow(const platform::InstalledGame& game) const {
    const bool selected = m_selected.contains(game.id);
    std::string where = game.onSd ? tr("summary/sd") : std::string{};
    if (game.onInternal) {
        where += (where.empty() ? "" : " + ") + tr("summary/internal");
    }
    return {.icon = selected ? icon::kCheck : icon::kGame,
            .title = nameOf(game),
            .subtitle = game.running ? tr("installed/running") : where + "  ·  " + core::formatTitleId(game.id),
            .detail = (selected ? tr("library/selected") + "  ·  " : std::string{}) + core::formatBytes(game.bytes),
            .tone = selected ? Tone::Warning : Tone::Neutral};
}

void InstalledActivity::show() {
    std::sort(m_games.begin(), m_games.end(), [this](const auto& a, const auto& b) {
        return !m_byName && a.bytes != b.bytes ? a.bytes > b.bytes : core::naturalLess(nameOf(a), nameOf(b));
    });
    std::vector<Row> rows;
    for (const auto& game : m_games) {
        rows.push_back(gameRow(game));
    }
    setHeader(tr("installed/title"), tr("library/summary", m_games.size(), core::formatBytes(totalBytes(m_games))));
    if (rows.empty()) {
        rows.push_back({.icon = icon::kGame, .title = tr("installed/empty")});
    }
    setRows(std::move(rows));
    updateControls();
}

void InstalledActivity::updateControls() {
    std::uint64_t bytes = 0;
    for (const auto& game : m_games) {
        bytes += m_selected.contains(game.id) ? game.bytes : 0;
    }
    const auto count = m_selected.size();
    setChip(count ? tr("installed/selected", count, core::formatBytes(bytes)) : std::string{}, Tone::Warning);
    setAction(brls::BUTTON_X, tr(m_byName ? "installed/by_size" : "installed/by_name"), !m_games.empty());
    setAction(brls::BUTTON_Y, count ? tr("installed/remove_count", count) : tr("installed/remove"), count > 0);
}

void InstalledActivity::askRemove() {
    std::vector<platform::InstalledGame> games;
    std::copy_if(m_games.begin(), m_games.end(), std::back_inserter(games),
                 [this](const auto& game) { return m_selected.contains(game.id); });
    if (games.empty()) {
        return;
    }
    std::string names;
    for (std::size_t i = 0; i < std::min(games.size(), kNamesInQuestion); ++i) {
        names += (i ? "\n" : "") + nameOf(games[i]);
    }
    if (games.size() > kNamesInQuestion) {
        names += "\n" + tr("installed/more", games.size() - kNamesInQuestion);
    }
    confirm(tr("installed/confirm", games.size(), core::formatBytes(totalBytes(games)), names), tr("installed/remove"),
            [this, closed = closedFlag(), games] {
                if (!closed->load()) {
                    remove(games);
                }
            });
}

void InstalledActivity::remove(std::vector<platform::InstalledGame> games) {
    struct Outcome {
        std::size_t removed = 0;
        std::string failed; // ad ve hata kodu, satır satır
    };
    runBusy(
        tr("installed/removing"), true,
        [games, erase = m_state.services.removeInstalledGame](const std::atomic<bool>& cancel, const auto& report) {
            Outcome out;
            for (std::size_t i = 0; i < games.size() && !cancel.load(); ++i) {
                report(nameOf(games[i]), static_cast<float>(i) / static_cast<float>(games.size()));
                const auto rc = erase(games[i].id);
                brls::Logger::info("konsoldan kaldır: {} 0x{:X}", core::formatTitleId(games[i].id), rc);
                if (rc) {
                    out.failed += "\n" + tr("installed/failed_item", nameOf(games[i]), rc);
                } else {
                    ++out.removed;
                }
            }
            return out;
        },
        [this, closed = closedFlag()](const Outcome& out) {
            if (!out.failed.empty()) {
                showMessage(tr("installed/failed", out.removed) + "\n" + out.failed);
            } else {
                brls::Application::notify(tr("installed/removed", out.removed));
            }
            if (!closed->load()) {
                load();
            }
        });
}

std::string InstalledActivity::rowAction(std::size_t row) const {
    if (row >= m_games.size() || m_games[row].running) {
        return {};
    }
    return tr(m_selected.contains(m_games[row].id) ? "app/remove" : "app/select");
}

void InstalledActivity::onRow(std::size_t row) {
    if (row >= m_games.size() || m_games[row].running) {
        return;
    }
    const auto id = m_games[row].id;
    if (m_selected.erase(id) == 0) {
        m_selected.insert(id);
    }
    updateRow(row, gameRow(m_games[row]));
    updateControls();
}

} // namespace ui
