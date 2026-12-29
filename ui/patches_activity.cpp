#include "ui/patches_activity.hpp"

#include "ui/game_text.hpp"
#include "ui/icons.hpp"
#include "ui/patch_flow.hpp"
#include "ui/text.hpp"

#include <algorithm>
#include <map>

namespace ui {

PatchesActivity::PatchesActivity(AppState& state, std::string driveId)
    : ScanActivity(state, std::move(driveId), tr("patches/title")) {}

void PatchesActivity::onReady() {
    addAction(brls::BUTTON_X, tr("library/rescan"), [this] { rescan(); });
    addAction(brls::BUTTON_Y, tr("patches/copy"), [this] { copySelected(); });
    scan();
}

void PatchesActivity::onScanCleared() {
    m_selected.clear();
    setChip({});
    setAction(brls::BUTTON_Y, tr("patches/copy"), false);
}

Row PatchesActivity::patchRow(std::size_t index) const {
    const auto& patch = m_scan->patches[index];
    if (!patch.titleId) {
        return {.icon = icon::kHelp, .title = core::baseName(patch.path), .subtitle = tr("patches/no_id"), .tone = Tone::Warning};
    }
    const auto& games = m_scan->library.games;
    const auto game = std::find_if(games.begin(), games.end(), [&patch](const auto& g) { return g.baseId == core::patchGameId(patch.titleId); });
    const bool selected = m_selected.contains(index);
    return {.icon = selected ? icon::kCheck : icon::kPatch,
            .title = game != games.end() ? gameTitle(*game) : core::formatTitleId(patch.titleId),
            .subtitle = patch.path,
            .detail = selected ? tr("library/selected") : m_onSd.contains(patch.titleId) ? tr("patches/on_sd") : std::string{},
            .tone = selected ? Tone::Accent : Tone::Neutral};
}

void PatchesActivity::updateControls() {
    const std::size_t count = m_selected.size();
    setChip(count ? tr("library/selected_count", count) : std::string{}, Tone::Accent);
    setAction(brls::BUTTON_Y, count ? tr("patches/copy_count", count) : tr("patches/copy"), count > 0);
}

void PatchesActivity::onScanned() {
    showLoading(tr("app/loading"));
    brls::async([this, closed = closedFlag(), scan = m_scan, dir = m_state.services.contentsDir] {
        brls::sync([this, closed, scan, onSd = patchesOnSd(dir, scan->patches)] {
            if (!closed->load() && scan == m_scan) {
                m_onSd = onSd;
                showPatches();
            }
        });
    });
}

void PatchesActivity::showPatches() {
    const auto& patches = m_scan->patches;
    std::map<std::uint64_t, std::size_t> perGame;
    for (const auto& patch : patches) {
        ++perGame[patch.titleId];
    }
    m_selected.clear();
    std::vector<Row> rows;
    for (std::size_t i = 0; i < patches.size(); ++i) {
        const std::uint64_t id = patches[i].titleId;
        if (id && perGame[id] == 1 && !m_onSd.contains(id)) { // aynı oyunun iki yaması varsa seçim kullanıcının
            m_selected.insert(i);
        }
        rows.push_back(patchRow(i));
    }
    setHeader(tr("patches/title"), tr("patches/subtitle", patches.size()));
    if (rows.empty()) {
        rows.push_back({.icon = icon::kPatch, .title = tr("patches/empty"), .subtitle = tr("patches/empty_detail")});
    }
    setRows(std::move(rows), focusedRow().value_or(0));
    updateControls();
}

std::string PatchesActivity::rowAction(std::size_t row) const {
    if (!m_scan || row >= m_scan->patches.size() || !m_scan->patches[row].titleId) {
        return {};
    }
    return tr(m_selected.contains(row) ? "app/remove" : "app/select");
}

void PatchesActivity::onRow(std::size_t row) {
    if (rowAction(row).empty()) {
        return;
    }
    if (m_selected.erase(row) == 0) {
        // Aynı klasöre gidecek iki yama karışmasın: bir oyunun yalnız biri seçili kalır.
        for (std::size_t i = 0; i < m_scan->patches.size(); ++i) {
            if (m_scan->patches[i].titleId == m_scan->patches[row].titleId && m_selected.erase(i)) {
                updateRow(i, patchRow(i));
            }
        }
        m_selected.insert(row);
    }
    updateRow(row, patchRow(row));
    updateControls();
}

void PatchesActivity::copySelected() {
    if (!m_scan || m_selected.empty()) {
        return;
    }
    std::vector<core::Patch> patches;
    for (const std::size_t index : m_selected) {
        patches.push_back(m_scan->patches[index]);
    }
    copyPatches(m_state, m_driveId, patches, [this, closed = closedFlag(), patches, count = patches.size()] {
        if (!closed->load() && m_scan) {
            for (const auto& patch : patches) {
                m_onSd.insert(patch.titleId);
            }
            showPatches(); // pencereden önce, odak yerini bilsin
        }
        showMessage(tr("patches/done", count));
    });
}

} // namespace ui
