// Oyunlar: diskteki paketler, Title ID'ye göre gruplanmış. A oyunları işaretler,
// Y işaretlileri (yoksa odaktakini) base, update sırasıyla yüklemeye götürür.
// Konsolda olanlar yanında yazar; − arar, R eksikleri seçer.
#pragma once

#include "core/game_view.hpp"
#include "ui/scan_activity.hpp"

#include <set>

namespace ui {

class LibraryActivity : public ScanActivity {
public:
    LibraryActivity(AppState& state, std::string driveId);

private:
    void onReady() override;
    void onRow(std::size_t row) override;
    std::string rowAction(std::size_t row) const override;
    void onResume() override;
    void onBack() override;
    void onScanCleared() override;
    void onScanned() override;
    void showUnrecognized();
    void showMenu();
    void toggleAll();
    void selectMissing();
    void search();
    void chooseSort();
    void saveSelection();
    void readInstalled();
    void refreshView(bool keepFocus);
    void refreshGames();
    const core::Game* gameAt(std::size_t row) const;
    void installSelected();
    void updateControls();
    Row gameRow(std::size_t row) const;

    std::set<std::uint64_t> m_selected; // base Title ID; yeniden taramada ve aramada korunur
    std::vector<std::size_t> m_view;    // satır -> Library::games
    std::vector<core::InstallState> m_states; // games sırasında; boşsa konsol okunmadı
    std::set<std::uint64_t> m_patched; // yaması olan oyunlar
    std::string m_search;
    core::GameSort m_sort = core::GameSort::Name;
    std::uint64_t m_installedTicket = 0;
};

} // namespace ui
