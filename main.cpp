#include "platform/alert.hpp"
#include "platform/crash_guard.hpp"
#include "platform/installed_games.hpp"
#include "platform/keyboard.hpp"
#include "platform/ncm_target.hpp"
#include "platform/storage_space.hpp"
#include "platform/usb_device.hpp"
#include "platform/usb_monitor.hpp"
#include "shortcut/installer.hpp"
#include "ui/app_state.hpp"
#include "ui/frame.hpp"
#include "ui/home_activity.hpp"
#include "ui/text.hpp"
#include "ui/theme.hpp"

#include <borealis.hpp>
#include <switch.h>

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <string>
#include <sys/stat.h>

using namespace brls::literals;

namespace {

constexpr const char* kAppDir = "sdmc:/switch/toplu-yukleyici";
constexpr const char* kCacheDir = "sdmc:/switch/toplu-yukleyici/cache";
constexpr const char* kListsDir = "sdmc:/switch/toplu-yukleyici/lists";
constexpr const char* kMissingPath = "sdmc:/switch/toplu-yukleyici/missing.txt";
constexpr const char* kQueuePath = "sdmc:/switch/toplu-yukleyici/kuyruk.json";
constexpr const char* kReportPath = "sdmc:/switch/toplu-yukleyici/sonuc.txt";
constexpr const char* kSpeedPath = "sdmc:/switch/toplu-yukleyici/hiz.txt";
constexpr const char* kSettingsPath = "sdmc:/switch/toplu-yukleyici/ayarlar.txt";
constexpr const char* kJournalPath = "sdmc:/switch/toplu-yukleyici/yarim-kalanlar.txt";
// Ayrı dosya: tarama ile kuyruk aynı anda çalışırsa birbirinin geçici alanını silmesin.
constexpr const char* kScanJournalPath = "sdmc:/switch/toplu-yukleyici/tarama-kalanlar.txt";
constexpr const char* kCrashPath = "sdmc:/switch/toplu-yukleyici/kapanma.txt";
constexpr const char* kBlockedPath = "sdmc:/switch/toplu-yukleyici/sorunlu-paketler.txt";
constexpr const char* kLogPath = "sdmc:/switch/toplu-yukleyici/log.txt";
constexpr const char* kOldLogPath = "sdmc:/switch/toplu-yukleyici/log-onceki.txt";
constexpr const char* kContentsDir = "sdmc:/atmosphere/contents";
constexpr const char* kDefaultNro = "sdmc:/switch/toplu-yukleyici.nro";

bool isAppletMode() {
    const AppletType type = appletGetAppletType();
    return type != AppletType_Application && type != AppletType_SystemApplication;
}

std::FILE* openLog() {
    mkdir("sdmc:/switch", 0777);
    mkdir(kAppDir, 0777);
    mkdir(kCacheDir, 0777);
    mkdir(kListsDir, 0777);
    // Çökmeden sonra uygulama yeniden açılınca çökmenin kaydı kaybolmasın.
    std::remove(kOldLogPath);
    std::rename(kLogPath, kOldLogPath);
    std::FILE* file = std::fopen(kLogPath, "w");
    if (file) {
        std::setvbuf(file, nullptr, _IOLBF, 1024);
    }
    return file;
}

// Yakalanmamış istisna uygulamayı kapatmadan önce nedeni kayda geçsin.
[[noreturn]] void logAndAbort() {
    try {
        if (const auto error = std::current_exception()) {
            std::rethrow_exception(error);
        }
        brls::Logger::error("uygulama kapanıyor: bilinmeyen neden");
    } catch (const std::exception& error) {
        brls::Logger::error("uygulama kapanıyor: {}", error.what());
    } catch (...) {
        brls::Logger::error("uygulama kapanıyor: bilinmeyen istisna");
    }
    platform::recordAbort(0xABADu);
    std::abort();
}

// Kısayolun açacağı dosya: şu an çalışan .nro.
std::string ownPath(int argc, char** argv) {
    const std::string path = argc > 0 && argv[0] ? argv[0] : "";
    const bool usable = path.starts_with("sdmc:/") && path.ends_with(".nro") && path.size() < FS_MAX_PATH;
    return usable ? path : kDefaultNro;
}

} // namespace

int main(int argc, char** argv) {
    std::FILE* log = openLog();
    if (log) {
        brls::Logger::setLogOutput(log);
    }
    brls::Logger::setLogLevel(brls::LogLevel::LOG_INFO);
    std::set_terminate(logAndAbort);
    brls::Platform::APP_LOCALE_DEFAULT = "tr";
    ui::applyTheme();

    if (!brls::Application::init()) {
        brls::Logger::error("arayüz başlatılamadı");
        return EXIT_FAILURE;
    }
    brls::Application::createWindow("app/title"_i18n);
    brls::Application::setGlobalQuit(true);

    const bool appletMode = isAppletMode();
    const u32 hos = hosversionGet();
    brls::Logger::info("sürüm {}, firmware {}.{}.{}, applet modu: {}", APP_VERSION, HOSVER_MAJOR(hos), HOSVER_MINOR(hos),
                       HOSVER_MICRO(hos), appletMode);

    platform::UsbMonitor usb;
    ui::AppState state({
        .appletMode = appletMode,
        .cacheDir = kCacheDir,
        .listsDir = kListsDir,
        .missingFile = kMissingPath,
        .queueFile = kQueuePath,
        .contentsDir = kContentsDir,
        .reportFile = kReportPath,
        .speedFile = kSpeedPath,
        .sdRoot = "sdmc:/",
        .settingsFile = kSettingsPath,
        .crashFile = kCrashPath,
        .blockedFile = kBlockedPath,
        .working = platform::setCrashPackage,
        .remount = [&usb](bool writable) { return usb.restart(writable); },
        .installShortcut = [nro = ownPath(argc, argv)] { return shortcut::install(nro); },
        .openPcLink = [](std::uint32_t& rc) { return platform::openMtpDevice(rc); },
        .storageSpace = [] { return platform::storageSpace(); },
        .openInstallTarget =
            [](bool internal, install::Rc& rc) {
                using platform::InstallStorage;
                return platform::openNcmTarget(internal ? InstallStorage::Internal : InstallStorage::SdCard, kJournalPath, rc);
            },
        .openScanTarget =
            [] {
                using platform::InstallStorage;
                install::Rc rc = 0;
                auto target = platform::openNcmTarget(InstallStorage::SdCard, kScanJournalPath, rc);
                if (!target) {
                    target = platform::openNcmTarget(InstallStorage::Internal, kScanJournalPath, rc);
                }
                if (!target) {
                    brls::Logger::warning("taramada paket bilgisi okunamayacak: 0x{:X}", rc);
                }
                return target;
            },
        .listInstalledTitles = platform::listInstalledTitles,
        .listInstalledGames = platform::listInstalledGames,
        .removeInstalledGame = platform::removeInstalledGame,
        .repairLaunchVersion = platform::repairLaunchVersion,
        .playAlert = platform::playAlert,
        .sleep = platform::sleepConsole,
        .askText =
            [](const std::string& title, const std::string& hint, const std::string& initial, const auto& done) {
                if (const auto text = platform::askText(title, hint, initial)) {
                    done(*text);
                }
            },
    });
    platform::startCrashGuard(std::string(kCrashPath).substr(5)); // eskisi yukarıda okundu
    const ui::StorageWatch storage(state.services.storageSpace);
    ui::registerFrame(storage);
    brls::Application::pushActivity(new ui::HomeActivity(state));

    if (appletMode) {
        ui::showMessage("app/applet_dialog"_i18n);
    }

    brls::async([] {
        platform::cleanupLeftovers(kJournalPath);
        platform::cleanupLeftovers(kScanJournalPath);
    });

    const Result rc = usb.start([&state](std::vector<platform::UsbDrive> drives, bool writable) {
        brls::sync([&state, writable, drives = std::move(drives)] {
            brls::Logger::info("USB değişti: {} bölüm, yazılabilir kip: {}", drives.size(), writable);
            for (const auto& drive : drives) {
                brls::Logger::info("  {} {} {} salt okunur: {}", drive.root, drive.fsName, drive.capacity, drive.readOnly);
            }
            state.setDrives(drives, writable);
        });
    });
    if (R_FAILED(rc)) {
        brls::Logger::error("usbHsFsInitialize: 0x{:X}", rc);
        state.setUsbError(rc);
    }

    while (brls::Application::mainLoop()) {
    }

    // mainLoop bitince arka plan işleri de bitmiştir; disk burada güvenle ayrılır.
    usb.stop();
    if (log) {
        brls::Logger::setLogOutput(stdout);
        std::fclose(log);
    }
    return EXIT_SUCCESS;
}
