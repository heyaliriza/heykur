// Tek oyunun paketleri; A seçilen paketi yükleme ekranında açar.
#pragma once

#include "ui/scan_activity.hpp"

namespace ui {

class GameActivity : public ListActivity {
public:
    GameActivity(AppState& state, std::string driveId, std::shared_ptr<const Scan> scan, std::size_t game);

private:
    void onReady() override;
    void onRow(std::size_t row) override;
    std::string rowAction(std::size_t row) const override;

    AppState& m_state;
    const std::string m_driveId;
    const std::shared_ptr<const Scan> m_scan;
    const std::size_t m_game;
    std::vector<std::size_t> m_order; // satır -> Library::packages
};

} // namespace ui
