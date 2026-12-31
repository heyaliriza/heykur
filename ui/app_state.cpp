#include "ui/app_state.hpp"

#include "platform/text_file.hpp"

#include <algorithm>
#include <cstdio>
#include <sstream>

namespace ui {
namespace {

// Ölçüm yokken: USB diskten SD karta, SHA-256 denetimiyle temkinli bir tahmin.
constexpr std::uint64_t kDefaultRate = 25'000'000;
constexpr const char* kRateFormat = "sd %llu\nnand %llu\n";

} // namespace

AppState::AppState(Services services) : services(std::move(services)) {
    unsigned long long sd = 0;
    unsigned long long nand = 0;
    if (std::sscanf(platform::readTextFile(this->services.speedFile, 256).text.c_str(), kRateFormat, &sd, &nand) == 2) {
        m_rates[0] = sd;
        m_rates[1] = nand;
    }
    m_alerts = core::parseAlerts(platform::readTextFile(this->services.settingsFile, 256).text);

    std::istringstream blocked(platform::readTextFile(this->services.blockedFile, 256 * 1024).text);
    for (std::string line; std::getline(blocked, line);) {
        m_blocked.insert(line);
    }
    m_crash = platform::parseCrash(platform::readTextFile(this->services.crashFile, 4096).text);
    if (m_crash) {
        brls::Logger::error("geçen sefer çöktü: {} / {}", m_crash->package, m_crash->code);
        const std::string old = this->services.crashFile + ".onceki"; // tanı için bir tanesi saklanır
        std::remove(old.c_str());
        std::rename(this->services.crashFile.c_str(), old.c_str());
        if (!m_crash->package.empty() && m_blocked.insert(m_crash->package).second) {
            std::string text;
            for (const auto& path : m_blocked) {
                text += path + "\n";
            }
            if (!platform::writeTextFile(this->services.blockedFile, text)) {
                brls::Logger::warning("sorunlu paket listesi yazılamadı");
            }
        }
    }
}

void AppState::unblock() {
    m_blocked.clear();
    std::remove(services.blockedFile.c_str());
}

AppState::~AppState() {
    if (m_alertThread.joinable()) {
        m_alertThread.join();
    }
}

void AppState::setAlerts(const core::AlertSettings& alerts) {
    m_alerts = alerts;
    if (!platform::writeTextFile(services.settingsFile, core::serializeAlerts(alerts))) {
        brls::Logger::warning("ayarlar kaydedilemedi: {}", services.settingsFile);
    }
}

void AppState::alert(bool ok, bool sound, bool rumble) {
    if ((!sound && !rumble) || m_alerting.exchange(true)) {
        return;
    }
    if (m_alertThread.joinable()) {
        m_alertThread.join(); // işi bitti, beklemez
    }
    m_alertThread = std::thread([this, ok, sound, rumble] {
        services.playAlert(ok, sound, rumble);
        m_alerting = false;
    });
}

AppState::InstallRate AppState::installRate(bool internal) const {
    const auto rate = m_rates[internal];
    return rate ? InstallRate{rate, true} : InstallRate{kDefaultRate, false};
}

void AppState::keepInstallRate(bool internal, std::uint64_t bytesPerSecond) {
    m_rates[internal] = bytesPerSecond;
    char text[64];
    std::snprintf(text, sizeof(text), kRateFormat, static_cast<unsigned long long>(m_rates[0]), static_cast<unsigned long long>(m_rates[1]));
    if (!platform::writeTextFile(services.speedFile, text)) {
        brls::Logger::warning("hız kaydedilemedi: {}", services.speedFile);
    }
}

const platform::UsbDrive* AppState::drive(const std::string& id) const {
    const auto it = std::find_if(m_drives.begin(), m_drives.end(), [&id](const auto& d) { return d.id == id; });
    return it == m_drives.end() ? nullptr : &*it;
}

bool AppState::isWritable(const std::string& id) const {
    const auto* found = drive(id);
    return found && !found->readOnly && !id.empty() && id == m_writableId;
}

void AppState::setUsbError(std::uint32_t rc) {
    m_usbError = rc;
    changed.fire();
}

void AppState::setDrives(std::vector<platform::UsbDrive> drives, bool writable) {
    m_scan.reset();
    if (m_pending) {
        if (writable != m_pending->writable) {
            return; // eski bağlantının bildirimi
        }
        m_drives = std::move(drives);
        if (const auto* found = drive(m_pending->id)) {
            const bool refused = m_pending->writable && found->readOnly;
            finish(refused ? SwitchResult::WriteProtected : SwitchResult::Ok, 0);
        }
        return;
    }
    if (writable && m_writableId.empty()) {
        return; // salt okunura dönülüyor, yeni liste birazdan gelecek
    }
    m_drives = std::move(drives);
    if (!m_writableId.empty() && !drive(m_writableId)) {
        // Düzenlenen disk çıkarıldı: sıradaki disk yazılabilir bağlanmamalı.
        forceReadOnly();
    }
    changed.fire();
}

void AppState::setWritable(bool writable, const std::string& id, SwitchCallback done) {
    const std::uint64_t ticket = ++m_ticket;
    m_pending = Pending{writable, id, std::move(done), ticket};
    m_scan.reset();
    m_writableId.clear();
    m_drives.clear(); // hepsi ayrılıyor; yeni bağlantı bulduklarını bildirir
    brls::async([this, writable, ticket] {
        const std::uint32_t rc = services.remount(writable);
        brls::sync([this, rc, ticket] {
            if (rc && m_pending && m_pending->ticket == ticket) {
                finish(SwitchResult::Error, rc);
            }
        });
    });
    brls::delay(services.switchTimeoutMs, [this, ticket] {
        if (m_pending && m_pending->ticket == ticket) {
            finish(SwitchResult::DriveMissing, 0);
        }
    });
}

void AppState::finish(SwitchResult result, std::uint32_t rc) {
    const Pending pending = std::move(*m_pending);
    m_pending.reset();
    if (pending.writable) {
        if (result == SwitchResult::Ok) {
            m_writableId = pending.id;
        } else {
            forceReadOnly();
        }
    }
    brls::Logger::info("düzenleme modu {}: sonuç {}, 0x{:X}", pending.writable, static_cast<int>(result), rc);
    changed.fire();
    pending.done(result, rc);
}

void AppState::forceReadOnly() {
    m_writableId.clear();
    brls::async([this] {
        const std::uint32_t rc = services.remount(false);
        if (rc) {
            brls::sync([this, rc] { setUsbError(rc); });
        }
    });
}

} // namespace ui
