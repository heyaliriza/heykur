#include "ui/scan_activity.hpp"

#include "install/installer.hpp"
#include "platform/scanner.hpp"
#include "ui/icons.hpp"
#include "ui/text.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstring>
#include <utility>

namespace ui {
namespace {

using Clock = std::chrono::steady_clock;

std::string cacheFile(const std::string& dir, const std::string& driveId) {
    std::string name = driveId;
    std::replace_if(name.begin(), name.end(), [](unsigned char c) { return !std::isalnum(c) && c != '-'; }, '_');
    return dir + "/" + name + ".tsv";
}

} // namespace

ScanActivity::ScanActivity(AppState& state, std::string driveId, std::string title)
    : m_state(state), m_driveId(std::move(driveId)), m_screenTitle(std::move(title)) {
    m_subscription = m_state.changed.subscribe([this] {
        brls::sync([this, closed = closedFlag()] {
            if (!closed->load()) {
                onDrivesChanged();
            }
        });
    });
}

ScanActivity::~ScanActivity() {
    m_state.changed.unsubscribe(m_subscription);
    cancelScan();
}

void ScanActivity::onDrivesChanged() {
    const bool present = m_state.drive(m_driveId) != nullptr;
    if (!present && (m_cancel || !m_scan)) {
        clear();
        setRows({Row{.icon = icon::kDisk, .title = tr("app/drive_removed"), .subtitle = tr("app/drive_removed_detail")}});
    } else if (present && !m_cancel && !m_scan) {
        scan();
    }
}

void ScanActivity::cancelScan() {
    if (m_cancel) {
        m_cancel->store(true);
        m_cancel.reset();
    }
}

void ScanActivity::clear() {
    cancelScan();
    m_scan.reset();
    setHeader(m_screenTitle, {});
    onScanCleared();
}

void ScanActivity::scan() {
    if (auto last = m_state.lastScan(m_driveId); last && m_state.drive(m_driveId)) {
        clear();
        m_scan = std::move(last);
        onScanned();
        return;
    }
    rescan();
}

void ScanActivity::rescan() {
    clear();
    const auto* drive = m_state.drive(m_driveId);
    if (!drive) {
        onDrivesChanged();
        return;
    }
    showLoading(tr("library/scanning"));

    auto cancel = std::make_shared<std::atomic<bool>>(false);
    m_cancel = cancel;
    brls::async([this, cancel, root = drive->root, file = cacheFile(m_state.services.cacheDir, m_driveId),
                 openTarget = m_state.services.openScanTarget] {
        const auto start = Clock::now();
        auto lastReport = start;
        // Yalnız gerekirse açılır: çoğu diskte bütün kimlikler adlardadır.
        std::unique_ptr<install::Target> target;
        bool opened = false;
        const auto readTitles = [&](const core::ReadAt& read) -> std::vector<core::TitleIdentity> {
            if (!std::exchange(opened, true)) {
                target = openTarget ? openTarget() : nullptr;
            }
            return target ? install::readTitles(read, *target, *cancel) : std::vector<core::TitleIdentity>{};
        };
        auto found = platform::scanDrive(root, platform::loadCache(file), *cancel, [&](const platform::ScanProgress& p) {
            const auto now = Clock::now();
            if (now - lastReport < std::chrono::milliseconds(150)) {
                return;
            }
            lastReport = now;
            brls::sync([this, cancel, folders = p.folders, packages = p.packages] {
                if (!cancel->load()) {
                    setLoadingDetail(tr("library/progress", folders, packages));
                }
            });
        }, readTitles);
        if (found.cancelled || cancel->load()) {
            return;
        }
        if (!found.rootError && !platform::saveCache(file, found.packages)) {
            brls::Logger::warning("önbellek yazılamadı: {}", file);
        }
        auto scan = std::make_shared<Scan>();
        scan->failedFolders = std::move(found.failedFolders);
        scan->reused = found.reused;
        scan->rootError = found.rootError;
        scan->patches = std::move(found.patches);
        scan->library = core::buildLibrary(std::move(found.packages));
        scan->milliseconds =
            static_cast<long>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count());
        brls::sync([this, cancel, scan] {
            if (!cancel->load()) {
                m_cancel.reset();
                show(scan);
            }
        });
    });
}

void ScanActivity::show(std::shared_ptr<const Scan> scan) {
    brls::Logger::info("tarama: {} paket, {} oyun, {} tanınmayan, {} önbellekten, {} yama, {} klasör okunamadı, {} ms",
                       scan->library.packages.size(), scan->library.games.size(), scan->library.unrecognized.size(),
                       scan->reused, scan->patches.size(), scan->failedFolders.size(), scan->milliseconds);
    for (const std::size_t index : scan->library.unrecognized) {
        const auto& package = scan->library.packages[index];
        brls::Logger::info("  tanınmayan ({}): {}", static_cast<int>(package.problem), package.path);
    }
    if (scan->rootError) {
        setRows({Row{.icon = icon::kWarning,
                     .title = tr("files/read_error", scan->rootError, std::strerror(scan->rootError)),
                     .subtitle = tr("library/rescan_hint"),
                     .tone = Tone::Warning}});
        return;
    }
    m_scan = std::move(scan);
    m_state.keepScan(m_driveId, m_scan);
    onScanned();
}

void ScanActivity::onBack() {
    cancelScan();
    leave();
}

} // namespace ui
