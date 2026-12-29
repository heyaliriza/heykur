// Tek NSP: inceleme, yükleme ve sonuç.
#pragma once

#include "core/library.hpp"
#include "install/installer.hpp"
#include "ui/app_state.hpp"
#include "ui/list_activity.hpp"

namespace ui {

class InstallActivity : public ListActivity {
public:
    InstallActivity(AppState& state, std::string driveId, core::Package package);
    ~InstallActivity() override;

private:
    void onReady() override;
    void onRow(std::size_t row) override;
    std::string rowAction(std::size_t row) const override;

    void inspect();
    void showInspection();
    void askStart();
    void start();
    void showReport(const install::Report& report);
    Row targetRow() const;
    Row failureRow(const install::Failure& failure) const;
    std::vector<std::string> warnings() const;

    AppState& m_state;
    const std::string m_driveId;
    const core::Package m_package;
    const std::string m_name;
    bool m_toInternal = false;
    bool m_canChangeTarget = false; // ilk satır hedef seçimi
    install::Inspection m_inspection;
    std::shared_ptr<std::atomic<bool>> m_cancel; // inceleme sürüyorsa dolu
};

} // namespace ui
