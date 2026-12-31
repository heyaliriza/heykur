// Konsolda yüklü oyunlar: ne kadar yer kapladıkları, arama ve toplu kaldırma.
#pragma once

#include "ui/app_state.hpp"
#include "ui/list_activity.hpp"

#include <set>

namespace ui {

class InstalledActivity : public ListActivity {
public:
    explicit InstalledActivity(AppState& state) : m_state(state) {}
    ~InstalledActivity() override;

private:
    void onReady() override;
    void onRow(std::size_t row) override;
    std::string rowAction(std::size_t row) const override;
    void load();
    void show();
    void updateControls();
    void showMenu();
    void toggleAll();
    void repairVersions(); // seçili oyunlar, seçim yoksa hepsi
    void askRemove();
    void remove(std::vector<platform::InstalledGame> games);
    Row gameRow(const platform::InstalledGame& game) const;

    AppState& m_state;
    std::vector<platform::InstalledGame> m_games;
    std::set<std::uint64_t> m_selected;
    bool m_byName = false; // yer açmak için önce büyükler
    std::shared_ptr<std::atomic<bool>> m_cancel; // okuma sürüyorsa dolu
};

} // namespace ui
