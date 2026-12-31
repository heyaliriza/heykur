#include "ui/pc_link_activity.hpp"

#include "core/listing.hpp"
#include "ui/icons.hpp"
#include "ui/install_text.hpp"
#include "ui/text.hpp"

#include <algorithm>

namespace ui {
namespace {

constexpr long kPollMs = 250;

std::string direction(bool toConsole) {
    return tr(toConsole ? "pc/to_console" : "pc/to_pc");
}

// "Base yüklendi  ·  Update v65536 yüklendi"
std::string titlesText(const install::ReceivedItem& item) {
    std::string out;
    bool tooOld = false;
    for (const auto& title : item.titles) {
        if (title.outcome != install::Outcome::Installed) {
            continue;
        }
        tooOld = tooOld || title.info.systemTooOld;
        const auto& key = title.info.key;
        std::string part = tr(key.type == install::kApplication ? "library/base" : key.type == install::kPatch ? "library/update" : "install/dlc");
        part += key.version ? " v" + std::to_string(key.version) : "";
        out += (out.empty() ? "" : "  ·  ") + part + " " + tr("queue/installed");
    }
    return out + (tooOld ? "  ·  " + tr("pc/system_old") : "");
}

Row itemRow(const install::ReceivedItem& item) {
    using State = install::ReceivedItem::State;
    Row row{.icon = icon::kGame, .title = item.name, .detail = core::formatBytes(item.bytes)};
    switch (item.state) {
    case State::Receiving: row.subtitle = tr("pc/receiving"); break;
    case State::WaitingBase:
        row.subtitle = tr("pc/waiting_base");
        row.tone = Tone::Warning;
        break;
    case State::WaitingTurn: row.subtitle = tr("pc/waiting_turn"); break;
    case State::Installed:
        row.icon = icon::kCheck;
        row.subtitle = titlesText(item);
        row.tone = Tone::Accent;
        break;
    case State::Skipped:
        row.icon = icon::kCheck;
        row.subtitle = tr("pc/already");
        break;
    case State::Failed:
    case State::Dropped:
        row.icon = icon::kWarning;
        row.subtitle = reasonText(item.failure) + "  ·  " + stepText(item.failure.step);
        row.tone = Tone::Warning;
        break;
    }
    return row;
}

} // namespace

PcLinkActivity::~PcLinkActivity() {
    if (m_thread.joinable()) {
        m_transport->stop(); // süren aktarım kesilir, yarım dosya silinir
        m_thread.join();
        m_receiver.reset(); // sırası gelen DLC'ler kaydedilir, base'i gelmeyenler silinir
        brls::Application::getPlatform()->disableScreenDimming(false);
        brls::Logger::info("pc bağlantısı kapandı: {} dosya", m_responder->status().finished);
    }
}

void PcLinkActivity::willAppear(bool resetState) {
    ListActivity::willAppear(resetState);
    // Çıkış tuşu aktarımı sormadan kesmesin.
    getContentView()->registerAction(tr("hints/exit"), brls::BUTTON_START, [this](brls::View*) {
        if (m_status.file.empty() && !waitsForBase()) {
            brls::Application::quit();
        } else {
            brls::Application::notify(tr(m_status.file.empty() ? "pc/exit_waiting" : "pc/exit_blocked"));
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
    if (!m_state.services.appletMode) {
        m_receiver = std::make_unique<install::PackageReceiver>(install::PackageReceiver::Hooks{
            .openTarget = [open = m_state.services.openInstallTarget](install::Rc& error) { return open(false, error); },
            .log = [](const std::string& text) { brls::Logger::info("{}", text); }});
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
                                  },
                                  .packages = m_receiver.get(),
                                  .packagesName = tr("pc/install_storage")});
    m_thread = std::thread([responder = m_responder.get()] { responder->run(); });
    brls::Application::getPlatform()->disableScreenDimming(true); // uyku bağlantıyı keser
    show();
    poll();
}

void PcLinkActivity::onBack() {
    if (!m_status.file.empty()) {
        askStop(tr(m_status.package ? "pc/confirm_stop_install" : "pc/confirm_stop", m_status.file));
    } else if (waitsForBase()) {
        askStop(tr("pc/confirm_waiting"));
    } else {
        leave();
    }
}

bool PcLinkActivity::waitsForBase() const {
    return std::any_of(m_items.begin(), m_items.end(),
                       [](const auto& item) { return item.state == install::ReceivedItem::State::WaitingBase; });
}

void PcLinkActivity::askStop(const std::string& text) {
    confirm(text, tr("pc/stop"), [this, closed = closedFlag()] {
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
        auto items = m_receiver ? m_receiver->items() : std::vector<install::ReceivedItem>{};
        const bool sameItems = std::equal(items.begin(), items.end(), m_items.begin(), m_items.end(),
                                          [](const auto& a, const auto& b) { return a.state == b.state; });
        const bool changed = !sameItems || now.connected != m_status.connected || now.finished != m_status.finished ||
                             now.recent.size() != m_status.recent.size() || now.file != m_status.file;
        if (now.file.empty() != m_status.file.empty()) {
            m_rate = {};
        }
        m_rate.add(m_clock, now.moved);
        m_status = std::move(now);
        m_items = std::move(items);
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
            .subtitle = (m_status.package ? tr("pc/installing") : direction(m_status.toConsole)) + "  ·  " + text,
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
    } else {
        rows.push_back(m_receiver ? Row{.icon = icon::kGame, .title = tr("pc/install", tr("pc/install_storage")), .subtitle = tr("pc/install_detail")}
                                  : Row{.icon = icon::kGame, .title = tr("pc/install_off"), .subtitle = tr("pc/install_off_detail")});
    }
    if (m_status.file.empty() && m_status.recent.empty() && m_items.empty()) {
        rows.push_back({.icon = icon::kHelp, .title = tr("pc/mac"), .subtitle = tr("pc/mac_detail")});
    }
    for (const auto& item : m_items) {
        if (item.state != install::ReceivedItem::State::Receiving) { // süren, üstte ilerlemesiyle görünür
            rows.push_back(itemRow(item));
        }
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
