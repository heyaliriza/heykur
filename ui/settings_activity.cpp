#include "ui/settings_activity.hpp"

#include "ui/icons.hpp"
#include "ui/text.hpp"

namespace ui {
namespace {

struct Option {
    const char* icon;
    const char* title;
    const char* detail;
    bool core::AlertSettings::*value;
};

constexpr Option kOptions[]{
    {icon::kSound, "settings/sound", "settings/sound_detail", &core::AlertSettings::sound},
    {icon::kRumble, "settings/rumble", "settings/rumble_detail", &core::AlertSettings::rumble},
    {icon::kSleep, "settings/sleep", "settings/sleep_detail", &core::AlertSettings::sleep},
};

} // namespace

void SettingsActivity::onReady() {
    setHeader(tr("settings/title"), tr("settings/subtitle"));
    std::vector<Row> rows;
    for (std::size_t i = 0; i < std::size(kOptions); ++i) {
        rows.push_back(optionRow(i));
    }
    setRows(std::move(rows));
}

Row SettingsActivity::optionRow(std::size_t row) const {
    const auto& option = kOptions[row];
    const bool on = m_state.alerts().*option.value;
    return {.icon = option.icon,
            .title = tr(option.title),
            .subtitle = tr(option.detail),
            .detail = tr(on ? "settings/on" : "settings/off"),
            .tone = on ? Tone::Accent : Tone::Neutral};
}

std::string SettingsActivity::rowAction(std::size_t row) const {
    return row < std::size(kOptions) ? tr("summary/change") : std::string{};
}

void SettingsActivity::onRow(std::size_t row) {
    if (row >= std::size(kOptions)) {
        return;
    }
    const auto value = kOptions[row].value;
    auto alerts = m_state.alerts();
    alerts.*value = !(alerts.*value);
    m_state.setAlerts(alerts);
    updateRow(row, optionRow(row));
    // Açılınca nasıl olduğu bir kez denenir.
    m_state.alert(true, value == &core::AlertSettings::sound && alerts.sound, value == &core::AlertSettings::rumble && alerts.rumble);
}

} // namespace ui
