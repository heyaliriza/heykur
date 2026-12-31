#include "ui/match_activity.hpp"

#include "core/title.hpp"
#include "platform/text_file.hpp"
#include "ui/game_text.hpp"
#include "ui/icons.hpp"
#include "ui/summary_activity.hpp"
#include "ui/text.hpp"

#include <algorithm>

namespace ui {
namespace {

// Adaylardan birini seçtirir; ekran kapandıktan sonra seçilen satırı bildirir.
class ChoiceActivity : public ListActivity {
public:
    ChoiceActivity(std::string title, std::vector<Row> rows, std::function<void(std::size_t)> done)
        : m_title(std::move(title)), m_rows(std::move(rows)), m_done(std::move(done)) {}

private:
    void onReady() override {
        setHeader(m_title, tr("match/choose"));
        setRows(m_rows);
    }
    void onRow(std::size_t row) override {
        leave([done = m_done, row] { done(row); });
    }
    std::string rowAction(std::size_t) const override { return tr("app/select"); }

    const std::string m_title;
    const std::vector<Row> m_rows;
    const std::function<void(std::size_t)> m_done;
};

} // namespace

MatchActivity::MatchActivity(AppState& state, std::string driveId, std::string listName, std::vector<core::ListLine> lines)
    : ScanActivity(state, std::move(driveId), listName), m_listName(listName), m_lines(std::move(lines)) {}

void MatchActivity::onReady() {
    addAction(brls::BUTTON_X, tr("library/scan"), [this] { rescan(); });
    addAction(brls::BUTTON_Y, tr("match/summary"), [this] { openSummary(); });
    enableSearch(m_state.services.askText);
    scan();
}

void MatchActivity::onScanCleared() {
    m_matches.clear();
    m_order.clear();
    setAction(brls::BUTTON_Y, tr("match/summary"), false);
}

void MatchActivity::onScanned() {
    m_matches = core::matchList(m_lines, m_scan->library);
    brls::Logger::info("eşleşme: {} satır, {} bulundu, {} emin değil, {} bulunamadı", m_matches.size(),
                       count(core::MatchGroup::Found), count(core::MatchGroup::Unsure), count(core::MatchGroup::Missing));
    show(0);
    saveMissing(true);
}

std::size_t MatchActivity::count(core::MatchGroup group) const {
    return static_cast<std::size_t>(
        std::count_if(m_matches.begin(), m_matches.end(), [group](const auto& m) { return m.group == group; }));
}

void MatchActivity::show(std::size_t focus) {
    m_order.clear();
    std::vector<Row> rows;
    for (const auto group : {core::MatchGroup::Unsure, core::MatchGroup::Missing, core::MatchGroup::Found}) {
        for (std::size_t i = 0; i < m_matches.size(); ++i) {
            const auto& match = m_matches[i];
            if (match.group != group) {
                continue;
            }
            m_order.push_back(i);
            Row row{.title = match.line.text};
            if (group == core::MatchGroup::Unsure) {
                row.icon = icon::kHelp;
                row.subtitle = tr("match/candidates", match.candidates.size());
                row.detail = tr("match/unsure");
                row.tone = Tone::Warning;
            } else if (group == core::MatchGroup::Missing) {
                row.icon = icon::kClear;
                row.subtitle = tr(match.chosen          ? "match/none_chosen"
                                  : match.line.titleId ? "match/id_missing"
                                                       : "match/no_candidate");
                row.detail = tr("match/missing");
            } else {
                const auto& game = m_scan->library.games[*match.game];
                row.icon = icon::kCheck;
                row.keywords = gameTitle(game);
                row.subtitle = gameTitle(game) + "  ·  " + gameSummary(m_scan->library, game);
                row.detail = tr("match/found");
                row.tone = Tone::Accent;
            }
            rows.push_back(std::move(row));
        }
    }
    std::string counts = tr("match/counts", count(core::MatchGroup::Found), count(core::MatchGroup::Unsure),
                            count(core::MatchGroup::Missing));
    if (!m_scan->failedFolders.empty()) { // "bulunamadı" bu yüzden olabilir
        counts += "  ·  " + tr("library/failed_folders", m_scan->failedFolders.size());
    }
    setHeader(m_listName, counts);
    setAction(brls::BUTTON_Y, tr("match/summary"), true);
    setRows(std::move(rows), focus);
}

// Dosya hep yeniden yazılır; eksik kalmadıysa boşalır ki eski liste kalmasın.
void MatchActivity::saveMissing(bool notify) {
    const std::size_t missing = count(core::MatchGroup::Missing);
    brls::async([text = core::missingText(m_matches), file = m_state.services.missingFile, notify, missing] {
        const bool written = platform::writeTextFile(file, text);
        if (!written) {
            brls::Logger::warning("yazılamadı: {}", file);
        }
        if (!written || (notify && missing > 0)) {
            brls::sync([written, missing] {
                brls::Application::notify(written ? tr("match/missing_saved", missing) : tr("match/missing_failed"));
            });
        }
    });
}

std::string MatchActivity::rowAction(std::size_t row) const {
    if (!m_scan || row >= m_order.size()) {
        return {};
    }
    const auto& match = m_matches[m_order[row]];
    return match.game || !match.candidates.empty() ? tr("app/select") : std::string{};
}

void MatchActivity::onRow(std::size_t row) {
    if (!m_scan || row >= m_order.size()) {
        return;
    }
    const std::size_t index = m_order[row];
    const auto& match = m_matches[index];
    std::vector<std::size_t> games = match.candidates;
    if (games.empty() && match.game) {
        games.push_back(*match.game);
    }
    if (games.empty()) {
        brls::Application::notify(tr(match.line.titleId ? "match/id_missing" : "match/no_candidate"));
        return;
    }
    std::vector<Row> rows;
    for (const std::size_t i : games) {
        const auto& game = m_scan->library.games[i];
        rows.push_back({.icon = match.game == i ? icon::kCheck : icon::kGame,
                        .title = gameTitle(game),
                        .subtitle = core::formatTitleId(game.baseId) + "  ·  " + gameSummary(m_scan->library, game),
                        .detail = core::formatBytes(game.size),
                        .tone = Tone::Accent});
    }
    rows.push_back({.icon = icon::kClear, .title = tr("match/none"), .subtitle = tr("match/none_detail")});
    brls::Application::pushActivity(new ChoiceActivity(
        match.line.text, std::move(rows),
        [this, index, row, games, scan = m_scan, closed = closedFlag()](std::size_t chosen) {
            if (closed->load() || scan != m_scan) {
                return; // bu arada yeniden tarandı, sıralar değişmiş olabilir
            }
            core::choose(m_matches[index], chosen < games.size() ? std::optional(games[chosen]) : std::nullopt);
            const std::size_t unsure = count(core::MatchGroup::Unsure);
            show(row < unsure || unsure == 0 ? row : unsure - 1); // sıradaki "Emin değilim" satırı
            saveMissing(false);
        }));
}

void MatchActivity::openSummary() {
    if (!m_scan) {
        return;
    }
    const auto games = core::selectedGames(m_matches);
    if (games.empty()) {
        brls::Application::notify(tr("match/nothing"));
        return;
    }
    const auto open = [this, games, scan = m_scan, closed = closedFlag()] {
        if (!closed->load()) {
            brls::Application::pushActivity(new SummaryActivity(m_state, m_driveId, scan, games));
        }
    };
    if (const std::size_t unsure = count(core::MatchGroup::Unsure)) {
        confirm(tr("match/unsure_confirm", unsure), tr("match/continue"), open);
    } else {
        open();
    }
}

} // namespace ui
