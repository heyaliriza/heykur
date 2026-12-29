// PC bağlantısı: ekran açıkken SD kart, USB kablosuyla bağlı PC'de görünür.
#pragma once

#include "core/transfer_rate.hpp"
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

    AppState& m_state;
    std::unique_ptr<mtp::Transport> m_transport;
    std::unique_ptr<mtp::Responder> m_responder;
    std::thread m_thread;
    mtp::Status m_status;
    core::TransferRate m_rate;
    std::uint64_t m_clock = 0; // ms
};

} // namespace ui
