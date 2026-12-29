// Ayarlar: yükleme bitince ses, titreşim, uyku.
#pragma once

#include "ui/app_state.hpp"
#include "ui/list_activity.hpp"

namespace ui {

class SettingsActivity : public ListActivity {
public:
    explicit SettingsActivity(AppState& state) : m_state(state) {}

private:
    void onReady() override;
    void onRow(std::size_t row) override;
    std::string rowAction(std::size_t row) const override;
    Row optionRow(std::size_t row) const;

    AppState& m_state;
};

} // namespace ui
