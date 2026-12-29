#include "ui/game_text.hpp"

#include "core/title.hpp"
#include "ui/text.hpp"

namespace ui {

std::string versionText(const core::Package& package) {
    return package.version ? "v" + std::to_string(*package.version) : tr("library/version_unknown");
}

std::string gameTitle(const core::Game& game) {
    return game.name.empty() ? core::formatTitleId(game.baseId) : game.name;
}

std::string gameSummary(const core::Library& library, const core::Game& game) {
    std::string text = tr(game.bases.empty() ? "library/no_base" : "library/base");
    if (!game.updates.empty()) {
        text += "  ·  " + tr("library/update") + " " + versionText(library.packages[game.updates.front()]);
    }
    if (!game.dlcs.empty()) {
        text += "  ·  " + tr("library/dlc_count", game.dlcs.size());
    }
    return text;
}

} // namespace ui
