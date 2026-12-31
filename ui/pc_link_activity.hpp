// PC bağlantısı: ekran açıkken SD kart, USB kablosuyla bağlı PC'de görünür.
// Yanındaki "SD karta yükle" deposuna atılan oyunlar kurulur.
#pragma once

#include "core/transfer_rate.hpp"
#include "install/package_receiver.hpp"
#include "mtp/responder.hpp"
#include "ui/app_state.hpp"
#include "ui/list_activity.hpp"

#include <thread>

namespace ui {

class PcLinkActivity : public ListActivity {
public:
    explicit PcLinkActivity(AppState& state) : m_state(state) {}
    ~PcLinkActivity() override;

    void willAppear(bool resetState) override;

private:
    void onReady() override;
    void onBack() override;
    void poll(); // ekran kapanana dek kendini yineler
    void show();
    Row transferRow() const;
    bool waitsForBase() const;
    void askStop(const std::string& text);

    AppState& m_state;
    std::unique_ptr<mtp::Transport> m_transport;
    std::unique_ptr<install::PackageReceiver> m_receiver; // applet modunda boş
    std::unique_ptr<mtp::Responder> m_responder;
    std::thread m_thread;
    mtp::Status m_status;
    std::vector<install::ReceivedItem> m_items; // en yenisi başta
    core::TransferRate m_rate;
    std::uint64_t m_clock = 0; // ms
};

} // namespace ui
