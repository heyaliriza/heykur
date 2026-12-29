#include "ui/game_activity.hpp"

#include "ui/game_text.hpp"
#include "ui/icons.hpp"
#include "ui/install_activity.hpp"
#include "ui/summary_activity.hpp"
#include "ui/text.hpp"

namespace ui {
namespace {

Row packageRow(const core::Package& package, const char* icon, const std::string& title, Tone tone) {
    std::string where = package.path;
    if (package.parts > 1) {
        where = tr("library/parts", package.parts) + "  ·  " + where;
    }
    return {.icon = icon, .title = title, .subtitle = where, .detail = core::formatBytes(package.size), .tone = tone};
}

} // namespace

GameActivity::GameActivity(AppState& state, std::string driveId, std::shared_ptr<const Scan> scan, std::size_t game)
    : m_state(state), m_driveId(std::move(driveId)), m_scan(std::move(scan)), m_game(game) {}

void GameActivity::onReady() {
    addAction(brls::BUTTON_Y, tr("install/whole_game"), [this] {
        brls::Application::pushActivity(new SummaryActivity(m_state, m_driveId, m_scan, {m_game}));
    });
    const auto& library = m_scan->library;
    const auto& game = library.games[m_game];
    std::vector<Row> rows;
    for (const std::size_t i : game.bases) {
        rows.push_back(packageRow(library.packages[i], icon::kGame, tr("library/base"), Tone::Accent));
        m_order.push_back(i);
    }
    for (std::size_t n = 0; n < game.updates.size(); ++n) {
        const auto& package = library.packages[game.updates[n]];
        std::string title = tr("library/update") + " " + versionText(package);
        if (game.updates.size() > 1) {
            title += "  ·  " + tr(n > 0 ? "library/older" : game.updateUncertain ? "library/uncertain" : "library/newest");
        }
        rows.push_back(packageRow(package, icon::kUpdate, title, n == 0 ? Tone::Accent : Tone::Neutral));
        m_order.push_back(game.updates[n]);
    }
    for (const std::size_t i : game.dlcs) {
        const auto& package = library.packages[i];
        rows.push_back(packageRow(package, icon::kExtension, "DLC  ·  " + core::formatTitleId(package.titleId), Tone::Neutral));
        m_order.push_back(i);
    }
    setHeader(gameTitle(game), core::formatTitleId(game.baseId) + "  ·  " + tr("install/pick"));
    setRows(std::move(rows));
}

std::string GameActivity::rowAction(std::size_t row) const {
    return row < m_order.size() ? tr("app/select") : std::string{};
}

void GameActivity::onRow(std::size_t row) {
    if (row >= m_order.size()) {
        return;
    }
    const auto& package = m_scan->library.packages[m_order[row]];
    if (m_state.services.appletMode) {
        return showMessage(tr("install/applet"));
    }
    if (!m_state.drive(m_driveId)) {
        return brls::Application::notify(tr("home/plug_first"));
    }
    brls::Application::pushActivity(new InstallActivity(m_state, m_driveId, package));
}

} // namespace ui
