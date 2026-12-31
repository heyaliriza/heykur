// Türkçe yamalar: diskteki yama klasörleri. SD kartta olmayanlar seçili gelir,
// Y hepsini kendi oyununun atmosphere/contents klasörüne kopyalar.
#pragma once

#include "ui/scan_activity.hpp"

#include <set>

namespace ui {

class PatchesActivity : public ScanActivity {
public:
    PatchesActivity(AppState& state, std::string driveId);

private:
    void onReady() override;
    void onRow(std::size_t row) override;
    std::string rowAction(std::size_t row) const override;
    void onScanCleared() override;
    void onScanned() override;
    void showPatches();
    void showMenu();
    void toggleAll();
    void copySelected();
    void updateControls();
    Row patchRow(std::size_t index) const;

    std::set<std::size_t> m_selected; // Scan::patches
    std::set<std::uint64_t> m_onSd;
};

} // namespace ui
