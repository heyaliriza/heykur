// Ana sayfa: disk kartı ve sekiz kutu.
#pragma once

#include "ui/app_state.hpp"

namespace ui {

class HomeActivity : public brls::Activity {
public:
    explicit HomeActivity(AppState& state);
    ~HomeActivity() override;

    CONTENT_FROM_XML_RES("home.xml");
    void onContentAvailable() override;

private:
    void showCrash();
    void refresh();
    void measureSpace(const platform::UsbDrive& drive);
    void chooseDrive();
    void openWithDrive(std::function<brls::Activity*(const std::string& driveId)> make);
    void addShortcut();
    void offerResume();
    void bindTile(brls::Box* tile, std::function<void()> action);

    BRLS_BIND(brls::Box, m_chip, "home/chip");
    BRLS_BIND(brls::Label, m_chipText, "home/chip_text");
    BRLS_BIND(brls::Box, m_card, "home/card");
    BRLS_BIND(brls::Label, m_driveTitle, "home/drive_title");
    BRLS_BIND(brls::Label, m_driveDetail, "home/drive_detail");
    BRLS_BIND(brls::Box, m_track, "home/track");
    BRLS_BIND(brls::Box, m_used, "home/used");
    BRLS_BIND(brls::Label, m_space, "home/space");
    BRLS_BIND(brls::Box, m_lists, "home/lists");
    BRLS_BIND(brls::Box, m_games, "home/games");
    BRLS_BIND(brls::Box, m_files, "home/files");
    BRLS_BIND(brls::Box, m_shortcut, "home/shortcut");
    BRLS_BIND(brls::Box, m_patches, "home/patches");
    BRLS_BIND(brls::Box, m_pc, "home/pc");
    BRLS_BIND(brls::Box, m_installed, "home/installed");
    BRLS_BIND(brls::Box, m_settings, "home/settings");

    AppState& m_state;
    brls::Event<>::Subscription m_subscription;
    std::string m_driveId;
    std::uint64_t m_spaceTicket = 0;
    bool m_resumeAsked = false; // açılış başına bir kez
    std::shared_ptr<std::atomic<bool>> m_closed = std::make_shared<std::atomic<bool>>(false);
};

} // namespace ui
