// Dosya gezgini: aç, yeniden adlandır, taşı, sil.
// Değişiklikler yalnız düzenleme modunda yapılır; ekrandan çıkınca mod kapanır.
#pragma once

#include "platform/directory_reader.hpp"
#include "ui/app_state.hpp"
#include "ui/list_activity.hpp"

namespace ui {

class FilesActivity : public ListActivity {
public:
    FilesActivity(AppState& state, std::string driveId);
    ~FilesActivity() override;

private:
    struct Item {
        std::string path; // disk köküne göre
        std::string name;
        bool isDir = false;
    };

    void onReady() override;
    void onRow(std::size_t row) override;
    std::string rowAction(std::size_t row) const override;
    void onBack() override;

    std::string fullPath(const std::string& relative) const;
    void open(const std::string& folder, const std::string& focusName = {});
    void show(const platform::ReadResult& result, const std::string& focusName);
    void cancelRead();
    void onDrivesChanged();
    void updateControls();

    void showMenu();
    void toggleEditing();
    void switchEditing(bool writable, std::function<void()> then);
    void withEditing(std::function<void()> action);
    void rename(const Item& item);
    void remove(const Item& item);
    void drop(); // taşınan öğeyi bu klasöre bırakır
    void applyRename(const std::string& from, const std::string& to, const std::string& busyText, const std::string& doneText);

    AppState& m_state;
    const std::string m_driveId;
    brls::Event<>::Subscription m_subscription;
    std::string m_root;   // son okunan diskin kökü
    std::string m_folder; // köke göre, kökte boş
    std::vector<core::Entry> m_entries;
    std::optional<Item> m_moving;
    bool m_needsReload = false;
    std::shared_ptr<std::atomic<bool>> m_readCancel;
};

} // namespace ui
