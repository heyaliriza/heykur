// Ekranların paylaştığı durum: takılı diskler ve düzenleme modu.
// Bütün işlevler ana thread'den çağrılır.
#pragma once

#include "core/alert_settings.hpp"
#include "install/target.hpp"
#include "mtp/transport.hpp"
#include "platform/crash_report.hpp"
#include "platform/installed_games.hpp"
#include "platform/storage_space.hpp"
#include "platform/usb_drive.hpp"
#include "shortcut/installer.hpp"

#include <borealis.hpp>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace ui {

struct Scan; // ui/scan_activity.hpp

// Konsola bağlı işler; bilgisayardaki önizleme bunların sahtesini verir.
struct Services {
    bool appletMode = false;
    std::string cacheDir;
    std::string listsDir;    // SD karttaki listeler
    std::string missingFile; // bulunamayanların yazıldığı dosya
    std::string queueFile;   // yarım kalan kuyruk
    std::string contentsDir; // Atmosphère'in oyun yamalarını okuduğu klasör
    std::string reportFile;  // son kuyruğun sonucu
    std::string speedFile;   // ölçülen yükleme hızı
    std::string sdRoot;      // PC bağlantısında görünen klasör
    std::string settingsFile; // yükleme bitince ne olacağı
    std::string crashFile;    // uygulama çöktüyse kaydı
    std::string blockedFile;  // işlenirken uygulamanın çöktüğü paketler
    std::function<void(const std::string& path)> working = [](const std::string&) {}; // çökerse suçlanacak paket; boşsa yok
    long switchTimeoutMs = 20000; // disk bu sürede geri gelmezse vazgeçilir
    long sleepDelayMs = 30000;    // uykudan önce vazgeçme süresi
    // Arka plan thread'inde çağrılır. Diskleri ayırıp istenen kipte yeniden bağlar.
    std::function<std::uint32_t(bool writable)> remount;
    std::function<shortcut::InstallResult()> installShortcut;
    // Konsolu PC'ye USB aygıtı olarak açar; açılamazsa boş döner ve rc dolar.
    std::function<std::unique_ptr<mtp::Transport>(std::uint32_t& rc)> openPcLink;
    std::function<platform::StorageSpace()> storageSpace; // arka planda çağrılır
    // Arka planda çağrılır; açılamazsa boş döner ve rc dolar.
    std::function<std::unique_ptr<install::Target>(bool internal, install::Rc& rc)> openInstallTarget;
    // Taramada paketin CNMT'sini okumak için; kuyruk sürerken de çalışabilir. Açılamazsa boş.
    std::function<std::unique_ptr<install::Target>()> openScanTarget;
    // Konsolda kurulu olanlar; hepsi arka planda çağrılır, dönüş 0 ya da hata kodu.
    std::function<std::uint32_t(core::InstalledTitles& out)> listInstalledTitles;
    std::function<std::uint32_t(std::vector<platform::InstalledGame>& out, const std::atomic<bool>& cancel,
                                const std::function<void(std::size_t done, std::size_t total)>& progress)>
        listInstalledGames;
    std::function<install::RemovalResult(std::uint64_t id)> removeInstalledGame;
    std::function<std::uint32_t(std::uint64_t id, core::LaunchVersion& out)> repairLaunchVersion;
    std::function<void(bool ok, bool sound, bool rumble)> playAlert; // kendi thread'inde çağrılır
    std::function<std::uint32_t()> sleep;
    std::function<void(const std::string& title, const std::string& hint, const std::string& initial,
                       std::function<void(std::string)> done)>
        askText;
};

class AppState {
public:
    enum class SwitchResult { Ok, WriteProtected, DriveMissing, Error };
    using SwitchCallback = std::function<void(SwitchResult, std::uint32_t rc)>;

    explicit AppState(Services services);
    ~AppState();
    AppState(const AppState&) = delete;
    AppState& operator=(const AppState&) = delete;

    const Services services;
    brls::Event<> changed; // disk listesi ya da düzenleme modu değişti

    const std::vector<platform::UsbDrive>& drives() const { return m_drives; }
    const platform::UsbDrive* drive(const std::string& id) const;

    // writable: listeyi bildiren bağlantının kipi. Kip değişirken kuyrukta
    // kalmış eski bildirimler bununla ayırt edilir.
    void setDrives(std::vector<platform::UsbDrive> drives, bool writable);

    std::uint32_t usbError() const { return m_usbError; }
    void setUsbError(std::uint32_t rc);

    // Düzenleme modu yalnız bu disk için açık sayılır.
    bool isWritable(const std::string& id) const;
    // Aynı takılışta tekrar taramamak için son sonuç; disk listesi ya da kip değişince silinir.
    std::shared_ptr<const Scan> lastScan(const std::string& id) const { return id == m_scanDrive ? m_scan : nullptr; }
    void keepScan(const std::string& id, std::shared_ptr<const Scan> scan) {
        m_scanDrive = id;
        m_scan = std::move(scan);
    }
    // Son yüklemede ölçülen hız (bayt/sn); hiç ölçülmediyse varsayılan.
    struct InstallRate {
        std::uint64_t bytesPerSecond;
        bool measured;
    };
    InstallRate installRate(bool internal) const;
    void keepInstallRate(bool internal, std::uint64_t bytesPerSecond);

    const core::AlertSettings& alerts() const { return m_alerts; }
    void setAlerts(const core::AlertSettings& alerts);
    // Ayarlarda açık olanları çalar; bir öncekisi sürüyorsa bir şey yapmaz.
    void alert(bool ok) { alert(ok, m_alerts.sound, m_alerts.rumble); }
    void alert(bool ok, bool sound, bool rumble);

    // Geçen sefer uygulama çöktüyse; bir kez döner.
    std::optional<platform::Crash> takeCrash() { return std::exchange(m_crash, std::nullopt); }
    // Bunlar işlenirken uygulama çökmüştü; kullanıcı yeniden denemek isteyene kadar atlanır.
    const std::set<std::string>& blocked() const { return m_blocked; }
    void unblock();

    bool switching() const { return m_pending.has_value(); }
    void setWritable(bool writable, const std::string& id, SwitchCallback done);

private:
    struct Pending {
        bool writable;
        std::string id;
        SwitchCallback done;
        std::uint64_t ticket;
    };
    void finish(SwitchResult result, std::uint32_t rc);
    void forceReadOnly();

    std::vector<platform::UsbDrive> m_drives;
    std::uint32_t m_usbError = 0;
    std::string m_writableId; // boşsa düzenleme kapalı
    std::optional<Pending> m_pending;
    std::uint64_t m_ticket = 0;
    std::string m_scanDrive;
    std::shared_ptr<const Scan> m_scan;
    std::uint64_t m_rates[2]{}; // SD kart, dahili; 0: ölçülmedi
    core::AlertSettings m_alerts;
    std::optional<platform::Crash> m_crash;
    std::set<std::string> m_blocked;
    std::thread m_alertThread; // kuyruk sürerken de çalabilsin diye brls::async kullanılmaz
    std::atomic<bool> m_alerting = false;
};

} // namespace ui
