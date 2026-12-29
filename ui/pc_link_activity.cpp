#include "ui/pc_link_activity.hpp"

#include "core/listing.hpp"
#include "ui/icons.hpp"
#include "ui/text.hpp"

#include <algorithm>

namespace ui {
namespace {

constexpr long kPollMs = 250;

std::string direction(bool toConsole) {
    return tr(toConsole ? "pc/to_console" : "pc/to_pc");
}

} // namespace

PcLinkActivity::~PcLinkActivity() {
    if (m_thread.joinable()) {
        m_transport->stop(); // süren aktarım kesilir, yarım dosya silinir
        m_thread.join();
        brls::Application::getPlatform()->disableScreenDimming(false);
        brls::Logger::info("pc bağlantısı kapandı: {} dosya", m_responder->status().finished);
    }
}

void PcLinkActivity::willAppear(bool resetState) {
    ListActivity::willAppear(resetState);
    // Çıkış tuşu aktarımı sormadan kesmesin.
    getContentView()->registerAction(tr("hints/exit"), brls::BUTTON_START, [this](brls::View*) {
        if (m_status.file.empty()) {
            brls::Application::quit();
        } else {
            brls::Application::notify(tr("pc/exit_blocked"));
        }
        return true;
    });
}

void PcLinkActivity::onReady() {
    setHeader(tr("home/pc"), tr("pc/subtitle"));
    std::uint32_t rc = 0;
    m_transport = m_state.services.openPcLink(rc);
    brls::Logger::info("pc bağlantısı: 0x{:X}", rc);
    if (!m_transport) {
        setChip(tr("queue/failed"), Tone::Warning);
        setRows({Row{.icon = icon::kWarning, .title = tr("pc/failed", rc), .subtitle = tr("pc/failed_detail"), .tone = Tone::Warning}});
        return;
    }
    m_responder = std::make_unique<mtp::Responder>(
        *m_transport, mtp::Config{.root = m_state.services.sdRoot,
                                  .storageName = tr("summary/sd"),
                                  .version = APP_VERSION,
                                  .space = [read = m_state.services.storageSpace] {
                                      const auto now = read();
                                      // Okunamayan boş alan aktarımı engellemesin; yer biterse yazma hata verir.
                                      const auto free = now.sdCard.value_or(1ULL << 40);
                                      return mtp::Space{free, std::max(now.sdCardTotal, free)};
                                  }});
    m_thread = std::thread([responder = m_responder.get()] { responder->run(); });
    brls::Application::getPlatform()->disableScreenDimming(true); // uyku bağlantıyı keser
    show();
    poll();
}

void PcLinkActivity::onBack() {
    if (m_status.file.empty()) {
        leave();
        return;
    }
    confirm(tr("pc/confirm_stop", m_status.file), tr("pc/stop"), [this, closed = closedFlag()] {
        if (!closed->load()) {
            leave();
        }
    });
}

void PcLinkActivity::poll() {
    brls::delay(kPollMs, [this, closed = closedFlag()] {
        if (closed->load()) {
            return;
        }
        m_clock += kPollMs;
        auto now = m_responder->status();
        const bool changed = now.connected != m_status.connected || now.finished != m_status.finished ||
                             now.recent.size() != m_status.recent.size() || now.file != m_status.file;
        if (now.file.empty() != m_status.file.empty()) {
            m_rate = {};
        }
        m_rate.add(m_clock, now.moved);
        m_status = std::move(now);
        if (changed) {
            show();
        } else if (!m_status.file.empty()) {
            updateRow(1, transferRow());
        }
        poll();
    });
}

Row PcLinkActivity::transferRow() const {
    const auto done = core::formatBytes(m_status.done);
    std::string text = m_status.total ? tr("install/progress", done, core::formatBytes(m_status.total)) : done;
    if (const auto speed = m_rate.bytesPerSecond()) {
        text += "  ·  " + tr("install/speed", core::formatBytes(*speed));
    }
    return {.icon = icon::kUpdate,
            .title = m_status.file,
            .subtitle = direction(m_status.toConsole) + "  ·  " + text,
            .detail = m_status.total ? "%" + std::to_string(std::min<std::uint64_t>(m_status.done * 100 / m_status.total, 100)) : "",
            .tone = Tone::Accent};
}

void PcLinkActivity::show() {
    setChip(tr(m_status.connected ? "pc/connected" : "pc/waiting"), m_status.connected ? Tone::Accent : Tone::Neutral);
    std::vector<Row> rows;
    if (m_status.connected) {
        rows.push_back({.icon = icon::kPc, .title = tr("pc/ready"), .subtitle = tr("pc/ready_detail"), .tone = Tone::Accent});
    } else {
        rows.push_back({.icon = icon::kPc, .title = tr("pc/plug"), .subtitle = tr("pc/plug_detail")});
    }
    if (!m_status.file.empty()) {
        rows.push_back(transferRow());
    } else if (m_status.recent.empty()) {
        rows.push_back({.icon = icon::kHelp, .title = tr("pc/mac"), .subtitle = tr("pc/mac_detail")});
    }
    for (const auto& item : m_status.recent) {
        rows.push_back({.icon = item.ok ? icon::kCheck : icon::kWarning,
                        .title = item.name,
                        .subtitle = direction(item.toConsole) + (item.ok ? "" : "  ·  " + tr("pc/incomplete")),
                        .detail = core::formatBytes(item.bytes),
                        .tone = item.ok ? Tone::Neutral : Tone::Warning});
    }
    const std::size_t focus = std::min(focusedRow().value_or(0), rows.size() - 1);
    setRows(std::move(rows), focus);
}

} // namespace ui
