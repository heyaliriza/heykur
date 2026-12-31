// Liste seç: SD karttaki ve USB kökündeki /lists klasörlerinin listeleri.
// Birkaç liste seçilip tek listeymiş gibi birlikte açılabilir.
#pragma once

#include "core/game_list.hpp"
#include "install/queue.hpp"
#include "ui/app_state.hpp"
#include "ui/list_activity.hpp"

#include <set>

namespace ui {

class ListsActivity : public ListActivity {
public:
    ListsActivity(AppState& state, std::string driveId);
    ~ListsActivity() override;

private:
    struct Item {
        std::string name;
        bool onUsb = false;
        int readError = 0; // errno
        core::ParsedList list;
    };

    void onReady() override;
    void onRow(std::size_t row) override;
    std::string rowAction(std::size_t row) const override;
    void onResume() override;
    void load();
    void show(std::vector<Item> items);
    void resume();
    std::optional<std::size_t> itemAt(std::size_t row) const;
    Row itemRow(std::size_t index) const;
    void showMenu();
    void toggle();
    void toggleAll();
    void openSelected();
    void openLists(const std::vector<std::size_t>& items);
    void updateControls();

    AppState& m_state;
    const std::string m_driveId;
    brls::Event<>::Subscription m_subscription;
    bool m_drivePresent = false;
    bool m_loaded = false;
    std::uint64_t m_ticket = 0;
    std::vector<Item> m_items;
    std::set<std::size_t> m_selected; // m_items
    std::optional<install::Queue> m_queue; // yarım kalan; varsa ilk satır
};

} // namespace ui
