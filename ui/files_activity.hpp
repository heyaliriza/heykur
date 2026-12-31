// Dosya gezgini: aç, ara, toplu seç, yeniden adlandır, taşı, sil. Seçim yalnız
// ekrandaki listededir; başka klasöre geçince bırakılır.
// Değişiklikler yalnız düzenleme modunda yapılır; ekrandan çıkınca mod kapanır.
#pragma once

#include "platform/directory_reader.hpp"
#include "platform/file_ops.hpp"
#include "ui/app_state.hpp"
#include "ui/list_activity.hpp"

#include <set>

namespace ui {

class FilesActivity : public ListActivity {
public:
    FilesActivity(AppState& state, std::string driveId);
    ~FilesActivity() override;

private:
    using Item = platform::FoundFile; // yol disk köküne göre
    using Items = std::vector<Item>;

    void onReady() override;
    void onRow(std::size_t row) override;
    std::string rowAction(std::size_t row) const override;
    void onBack() override;

    std::string fullPath(const std::string& relative) const;
    void open(const std::string& folder, const std::string& focusPath = {});
    void reload(const std::string& focusPath = {}); // klasörü ya da aramayı yeniler
    void show(platform::FindResult result, const std::string& focusPath);
    void askSearch();
    Row itemRow(const Item& item) const;
    void cancelRead();
    void onDrivesChanged();
    void updateControls();

    void toggle(std::size_t row);
    void selectAll(bool selected);
    void refreshSelection();
    Items targets() const; // seçilenler; seçim yoksa odaktaki
    std::vector<platform::Target> fullTargets(const Items& items) const;
    std::string pathAfter(const Items& removed) const; // silinenlerden sonra odağın gideceği satır

    void showMenu();
    void toggleEditing();
    void switchEditing(bool writable, std::function<void()> then);
    void withEditing(std::function<void()> action);
    void rename(const Item& item);
    void remove(const Items& items);
    void erase(const Items& items);
    void drop(); // taşınanları bu klasöre bırakır

    AppState& m_state;
    const std::string m_driveId;
    brls::Event<>::Subscription m_subscription;
    std::string m_root;   // son okunan diskin kökü
    std::string m_folder; // köke göre, kökte boş
    std::string m_search; // doluysa m_folder ve altındaki sonuçlar gösterilir
    Items m_items;
    std::set<std::string> m_selected; // Item::path
    Items m_moving;
    bool m_needsReload = false;
    std::shared_ptr<std::atomic<bool>> m_readCancel;
};

} // namespace ui
