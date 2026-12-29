// Diski tarayıp sonucu gösteren ekranların ortak yapısı. Diske yazmaz.
#pragma once

#include "core/library.hpp"
#include "core/patch.hpp"
#include "ui/app_state.hpp"
#include "ui/list_activity.hpp"

namespace ui {

struct Scan {
    core::Library library;
    std::vector<core::Patch> patches;
    std::vector<std::string> failedFolders;
    std::size_t reused = 0;
    int rootError = 0;
    long milliseconds = 0;
};

class ScanActivity : public ListActivity {
public:
    ScanActivity(AppState& state, std::string driveId, std::string title);
    ~ScanActivity() override;

protected:
    virtual void onScanCleared() {} // eski sonuç artık yok
    virtual void onScanned() = 0;   // m_scan dolu
    void onBack() override;
    void scan();   // bu takılışta tarandıysa o sonucu gösterir
    void rescan(); // diski yeniden okur

    AppState& m_state;
    const std::string m_driveId;
    std::shared_ptr<const Scan> m_scan;

private:
    void cancelScan();
    void clear();
    void onDrivesChanged();
    void show(std::shared_ptr<const Scan> scan);

    const std::string m_screenTitle;
    brls::Event<>::Subscription m_subscription;
    std::shared_ptr<std::atomic<bool>> m_cancel; // tarama sürüyorsa dolu
};

} // namespace ui
