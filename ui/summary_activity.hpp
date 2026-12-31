// Son liste: yüklenecek oyunlar, boyutları ve hedefteki boş yer. Yükleme buradaki
// onayla başlar.
#pragma once

#include "core/plan.hpp"
#include "ui/scan_activity.hpp"

#include <set>

namespace ui {

class SummaryActivity : public ListActivity {
public:
    SummaryActivity(AppState& state, std::string driveId, std::shared_ptr<const Scan> scan, std::vector<std::size_t> games);
    ~SummaryActivity() override;

private:
    enum class Special { Target, Dlc, Patches, PatchesLeft };

    void onReady() override;
    void onRow(std::size_t row) override;
    std::string rowAction(std::size_t row) const override;
    void onResume() override;
    void measure();
    void show(std::size_t focus);
    void showMenu();
    void setAllRemoved(bool removed); // aramada yalnız görünenler
    bool canContinue() const;
    std::uint64_t missingSpace() const;
    // Çıkarılmamış oyunların yamaları; kendiliğinden seçilemeyenler sessizce atlanmaz, sayılır.
    struct PatchChoice {
        std::vector<core::Patch> chosen;
        std::size_t left = 0; // SD kartta zaten olan ya da birden çok seçeneği olanlar (hedef klasör sayısı)
    };
    PatchChoice patches() const;
    void openQueue();
    void pushQueue();
    std::string sizeLine(const core::PlanItem& item) const;

    AppState& m_state;
    const std::string m_driveId;
    const std::shared_ptr<const Scan> m_scan;
    const std::vector<std::size_t> m_games;
    brls::Event<>::Subscription m_subscription;

    std::shared_ptr<std::atomic<bool>> m_cancel; // ölçüm sürüyorsa dolu
    std::vector<core::PlanItem> m_items;         // ölçüm bitince dolar
    platform::StorageSpace m_space;
    std::vector<Special> m_special; // oyunlardan önceki satırlar
    bool m_toInternal = false;
    bool m_includeDlc = false;
    bool m_includePatches = true;
    std::vector<core::Patch> m_patches; // bütün listenin yamaları
    std::set<std::uint64_t> m_patchesOnSd;
};

} // namespace ui
