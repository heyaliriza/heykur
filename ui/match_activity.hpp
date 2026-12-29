// Eşleşme: liste satırları Emin değilim / Bulunamadı / Bulundu sırasıyla.
#pragma once

#include "core/matching.hpp"
#include "ui/scan_activity.hpp"

namespace ui {

class MatchActivity : public ScanActivity {
public:
    MatchActivity(AppState& state, std::string driveId, std::string listName, std::vector<core::ListLine> lines);

private:
    void onReady() override;
    void onRow(std::size_t row) override;
    std::string rowAction(std::size_t row) const override;
    void onScanCleared() override;
    void onScanned() override;

    void show(std::size_t focus);
    void saveMissing(bool notify);
    void openSummary();
    std::size_t count(core::MatchGroup group) const;

    const std::string m_listName;
    const std::vector<core::ListLine> m_lines;
    std::vector<core::Match> m_matches;
    std::vector<std::size_t> m_order; // satır -> m_matches
};

} // namespace ui
