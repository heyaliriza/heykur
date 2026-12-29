// Toplu yükleme: denetim, sırayla yükleme, duraklat/atla/iptal, sonuç.
#pragma once

#include "install/queue.hpp"
#include "ui/app_state.hpp"
#include "ui/list_activity.hpp"

namespace ui {

class QueueActivity : public ListActivity {
public:
    // saved: SD karttaki yarım kalmış kuyruk sürdürülüyor.
    // approved: son liste onaylandı; denetim sorunsuzsa yükleme kendiliğinden başlar.
    QueueActivity(AppState& state, install::Queue queue, bool saved, bool approved = false);
    ~QueueActivity() override;

    void willAppear(bool resetState) override;

private:
    enum class Phase {
        NoDrive,  // disk bekleniyor, denetim yapılmadı
        Checking,
        Ready,    // başlatmayı bekliyor
        Running,
        Stopped,  // iptal ya da disk koptu; kalanlar bekliyor
        Finished,
    };

    void onReady() override;
    void onRow(std::size_t row) override;
    std::string rowAction(std::size_t row) const override;
    void onBack() override;

    void onDrivesChanged();
    const platform::UsbDrive* usableDrive() const;
    install::QueueHooks makeHooks(const std::string& root) const;
    void setPhase(Phase phase);
    void onPrimary();   // Y
    void onSecondary(); // X
    void check();
    void askStart();
    void run();
    void finishRun(install::QueueStop stop, install::Rc targetError);
    void announce(install::QueueStop stop); // ses, titreşim, uyku
    void showRows(std::optional<std::size_t> focusGame = {}); // boşsa odak yerinde kalır
    void showPanel();
    Row gameRow(std::size_t index) const;
    void showRunningHeader();
    std::uint64_t estimatedMinutes() const; // bekleyenlerin hepsi, son ölçülen hızla
    bool fits() const { return install::waitingBytes(m_queue) <= m_free; }

    AppState& m_state;
    install::Queue m_queue;
    bool m_saved;                // SD karttaki kayıt bu kuyruğun
    bool m_replacesOther = false; // SD kartta başka bir yarım kuyruk var
    bool m_approved;
    std::uint64_t m_minutes = 0; // yükleme sürerken: baştan sona tahmini süre
    Phase m_phase = Phase::NoDrive;
    Phase m_shownPhase = Phase::NoDrive; // ekrandaki satırların aşaması
    brls::Event<>::Subscription m_subscription;
    std::shared_ptr<install::QueueControl> m_control; // denetim ya da yükleme sürüyorsa dolu
    std::string m_root;          // süren işin okuduğu disk kökü
    std::uint64_t m_free = 0;
    install::Rc m_targetError = 0;
    bool m_driveLost = false;
    std::size_t m_gameRows = 0;  // oyunlardan önceki satır sayısı
    std::size_t m_current = 0;   // yüklenen oyun
    Panel m_panel;
};

} // namespace ui
