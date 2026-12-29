#include "core/installed.hpp"

#include <algorithm>

namespace core {
namespace {

bool isMissing(const Package& package, const InstalledTitles& installed) {
    const auto it = installed.find(package.titleId);
    return it == installed.end() || package.version.value_or(0) > it->second;
}

} // namespace

InstallState installState(const Library& library, const Game& game, const InstalledTitles& installed) {
    const auto missing = [&](std::size_t i) { return isMissing(library.packages[i], installed); };
    if (!installed.contains(game.baseId)) {
        return InstallState::Missing;
    }
    if (!game.updates.empty() && missing(game.updates.front())) {
        return InstallState::UpdateMissing;
    }
    return std::any_of(game.dlcs.begin(), game.dlcs.end(), missing) ? InstallState::DlcMissing : InstallState::Complete;
}

bool canComplete(const Game& game, InstallState state) {
    return state == InstallState::Missing ? !game.bases.empty() : state == InstallState::UpdateMissing;
}

} // namespace core
