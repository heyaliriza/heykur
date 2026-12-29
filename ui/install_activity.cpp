#include "ui/install_activity.hpp"

#include "core/plan.hpp"
#include "platform/package_reader.hpp"
#include "ui/busy_activity.hpp"
#include "ui/icons.hpp"
#include "ui/install_text.hpp"
#include "ui/text.hpp"

#include <algorithm>
#include <chrono>

namespace ui {
namespace {

using Clock = std::chrono::steady_clock;

std::string titleText(const install::TitleInfo& info) {
    const char* name = info.key.type == install::kApplication ? "library/base"
                       : info.key.type == install::kPatch     ? "library/update"
                                                              : "install/dlc";
    return tr(name) + "  ·  v" + std::to_string(info.key.version);
}

const char* titleIcon(const install::TitleInfo& info) {
    return info.key.type == install::kApplication ? icon::kGame
           : info.key.type == install::kPatch     ? icon::kUpdate
                                                  : icon::kExtension;
}

const char* stateText(install::TitleState state) {
    switch (state) {
    case install::TitleState::AlreadyInstalled:
        return "install/state_same";
    case install::TitleState::NewerInstalled:
        return "install/state_newer";
    case install::TitleState::New:
        break;
    }
    return "install/state_new";
}

} // namespace

InstallActivity::InstallActivity(AppState& state, std::string driveId, core::Package package)
    : m_state(state), m_driveId(std::move(driveId)), m_package(std::move(package)),
      m_name(core::baseName(m_package.path)) {}

InstallActivity::~InstallActivity() {
    if (m_cancel) {
        m_cancel->store(true);
    }
}

void InstallActivity::onReady() {
    addAction(brls::BUTTON_X, tr("install/recheck"), [this] { inspect(); });
    addAction(brls::BUTTON_Y, tr("install/start"), [this] { askStart(); });
    inspect();
}

Row InstallActivity::targetRow() const {
    return {.icon = icon::kStorage,
            .title = tr("summary/target", tr(m_toInternal ? "summary/internal" : "summary/sd")),
            .subtitle = tr("install/space", core::formatBytes(m_inspection.needed), core::formatBytes(m_inspection.free)),
            .detail = tr("summary/change"),
            .tone = Tone::Accent};
}

Row InstallActivity::failureRow(const install::Failure& failure) const {
    std::string where = stepText(failure.step);
    if (!failure.content.empty()) {
        where += "  ·  " + failure.content;
    }
    const bool unplugged = failure.reason == install::Reason::ReadFailed && !m_state.drive(m_driveId);
    return {.icon = icon::kWarning,
            .title = unplugged ? tr("app/drive_removed") : reasonText(failure),
            .subtitle = where,
            .tone = Tone::Warning};
}

void InstallActivity::inspect() {
    setHeader(tr("install/title"), m_name);
    setChip({});
    setAction(brls::BUTTON_Y, tr("install/start"), false);
    m_canChangeTarget = false;
    m_inspection = {};
    const auto* drive = m_state.drive(m_driveId);
    if (!drive || !drive->readOnly || m_state.switching()) { // yükleme yalnız salt okunur diskten yapılır
        setRows({Row{.icon = icon::kDisk, .title = tr(drive ? "install/disk_busy" : "app/drive_removed"),
                     .subtitle = tr("install/recheck_hint")}});
        return;
    }
    showLoading(tr("install/inspecting"));
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    m_cancel = cancel;
    brls::async([this, cancel, path = core::joinPath(drive->root, m_package.path), internal = m_toInternal,
                 open = m_state.services.openInstallTarget] {
        auto result = std::make_shared<install::Inspection>();
        install::Rc rc = 0;
        if (const auto target = open(internal, rc)) {
            const platform::PackageReader file(path);
            *result = install::inspect(file.reader(), *target, *cancel);
        } else {
            result->failure = {install::Step::Target, install::Reason::System, rc, {}};
        }
        brls::sync([this, cancel, result] {
            if (!cancel->load()) {
                m_cancel.reset();
                m_inspection = std::move(*result);
                showInspection();
            }
        });
    });
}

std::vector<std::string> InstallActivity::warnings() const {
    std::vector<std::string> out;
    const auto pending = [](const auto& t) { return t.state == install::TitleState::New; };
    std::uint32_t required = 0;
    bool baseMissing = false;
    bool ownGame = false; // çok oyunlu kartta aranan oyunun bulunması yeter
    bool any = false;
    bool gameCard = false;
    for (const auto& title : m_inspection.titles) {
        if (pending(title)) {
            required = title.systemTooOld ? std::max(required, title.requiredSystem) : required;
            baseMissing = baseMissing || title.baseMissing;
            gameCard = gameCard || title.gameCard;
            any = true;
        }
        ownGame = ownGame || title.applicationId == core::baseTitleId(m_package.titleId);
    }
    if (required) {
        out.push_back(tr("install/warn_firmware", install::systemVersionText(required),
                         install::systemVersionText(m_inspection.systemVersion)));
    }
    if (baseMissing) {
        out.push_back(tr("install/warn_base"));
    }
    if (any && !ownGame) {
        out.push_back(tr("install/warn_other"));
    }
    if (gameCard) {
        out.push_back(tr("install/warn_card"));
    }
    return out;
}

void InstallActivity::showInspection() {
    logFailure(m_inspection.failure);
    m_canChangeTarget = true;
    std::vector<Row> rows{targetRow()};
    if (m_inspection.failure.reason != install::Reason::None) {
        rows.front().subtitle.clear();
        rows.push_back(failureRow(m_inspection.failure));
        setChip(tr("install/failed"), Tone::Warning);
        setRows(std::move(rows), 1);
        return;
    }
    for (const auto& text : warnings()) {
        rows.push_back({.icon = icon::kWarning, .title = text, .tone = Tone::Warning});
    }
    bool any = false;
    for (const auto& title : m_inspection.titles) {
        const bool fresh = title.state == install::TitleState::New;
        any = any || fresh;
        brls::Logger::info("inceleme: {} tür 0x{:X} v{}, durum {}, {} bayt", core::formatTitleId(title.key.id), title.key.type,
                           title.key.version, static_cast<int>(title.state), title.bytes);
        rows.push_back({.icon = titleIcon(title),
                        .title = titleText(title),
                        .subtitle = core::formatTitleId(title.key.id) + "  ·  " + tr(stateText(title.state)),
                        .detail = fresh ? core::formatBytes(title.bytes) : std::string{},
                        .tone = fresh ? Tone::Accent : Tone::Neutral});
    }
    const auto missing = core::shortfall(m_inspection.needed, m_inspection.free);
    if (!any) {
        setChip(tr("install/nothing"));
    } else if (missing) {
        setChip(tr("summary/short", core::formatBytes(missing)), Tone::Warning);
    } else {
        setChip(tr("summary/fits"), Tone::Accent);
    }
    setAction(brls::BUTTON_Y, tr("install/start"), any && !missing);
    setRows(std::move(rows));
}

std::string InstallActivity::rowAction(std::size_t row) const {
    return row == 0 && m_canChangeTarget ? tr("summary/change") : std::string{};
}

void InstallActivity::onRow(std::size_t row) {
    if (row == 0 && m_canChangeTarget) {
        m_toInternal = !m_toInternal;
        inspect();
    }
}

void InstallActivity::askStart() {
    std::string text = tr("install/confirm", m_name, tr(m_toInternal ? "summary/internal" : "summary/sd"));
    for (const auto& warning : warnings()) {
        text += "\n\n" + warning;
    }
    confirm(text, tr("install/start"), [this, closed = closedFlag()] {
        if (!closed->load()) {
            start();
        }
    });
}

void InstallActivity::start() {
    const auto* drive = m_state.drive(m_driveId);
    if (!drive || !drive->readOnly || m_state.switching()) {
        inspect();
        return;
    }
    auto* platform = brls::Application::getPlatform();
    platform->disableScreenDimming(true); // uyku ve kararma kapalı
    brls::Logger::info("yükleme başladı: {}", m_package.path);
    runBusy(
        tr("install/running"), true,
        [path = core::joinPath(drive->root, m_package.path), internal = m_toInternal,
         open = m_state.services.openInstallTarget](const std::atomic<bool>& cancel, const auto& report) {
            install::Rc rc = 0;
            const auto target = open(internal, rc);
            if (!target) {
                install::Report failed;
                failed.failure = {install::Step::Target, install::Reason::System, rc, {}};
                return failed;
            }
            const platform::PackageReader file(path);
            core::TransferRate rate;
            const auto start = Clock::now();
            auto last = start;
            auto out = install::install(file.reader(), *target, cancel, [&](const install::Progress& progress) {
                const auto now = Clock::now();
                if (now - last < std::chrono::milliseconds(250) && progress.done != progress.total) {
                    return;
                }
                last = now;
                rate.add(static_cast<std::uint64_t>(
                             std::chrono::duration_cast<std::chrono::milliseconds>(now - start).count()),
                         progress.done);
                const std::string speed = speedText(rate, progress.total - progress.done);
                report(tr("install/progress", core::formatBytes(progress.done), core::formatBytes(progress.total)) +
                           (speed.empty() ? "" : "\n" + speed),
                       static_cast<float>(progress.done) / static_cast<float>(progress.total));
            });
            brls::Logger::info("yükleme bitti: {} ms",
                               std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count());
            return out;
        },
        [this, platform, closed = closedFlag()](const install::Report& report) {
            platform->disableScreenDimming(false);
            if (!closed->load()) {
                showReport(report);
                if (!report.cancelled) {
                    m_state.alert(report.failure.reason == install::Reason::None &&
                                  std::none_of(report.titles.begin(), report.titles.end(),
                                               [](const auto& title) { return title.outcome == install::Outcome::Failed; }));
                }
            }
        },
        tr("install/cancel_again"));
}

void InstallActivity::showReport(const install::Report& report) {
    logFailure(report.failure);
    m_canChangeTarget = false;
    setAction(brls::BUTTON_Y, tr("install/start"), false);
    std::vector<Row> rows;
    bool failed = report.failure.reason != install::Reason::None;
    bool installed = false;
    if (failed) {
        rows.push_back(failureRow(report.failure));
    }
    for (const auto& title : report.titles) {
        logFailure(title.failure);
        brls::Logger::info("sonuç: {} v{}: {}", core::formatTitleId(title.info.key.id), title.info.key.version,
                           static_cast<int>(title.outcome));
        Row row{.icon = titleIcon(title.info), .title = titleText(title.info)};
        switch (title.outcome) {
        case install::Outcome::Installed:
            installed = true;
            row.icon = icon::kCheck;
            row.subtitle = tr("install/installed_detail");
            row.detail = tr("install/installed");
            row.tone = Tone::Accent;
            break;
        case install::Outcome::Skipped:
            row.subtitle = tr(stateText(title.info.state));
            row.detail = tr("install/skipped");
            break;
        case install::Outcome::Cancelled:
            row.subtitle = tr("install/undone");
            row.detail = tr("install/cancelled");
            break;
        case install::Outcome::Failed:
            failed = true;
            row = failureRow(title.failure);
            row.detail = titleText(title.info);
            break;
        case install::Outcome::NotAttempted:
            row.detail = tr("install/not_attempted");
            break;
        }
        rows.push_back(std::move(row));
    }
    if (failed) {
        rows.push_back({.icon = icon::kHelp, .title = tr("install/undone"), .subtitle = tr("install/undone_detail")});
    } else if (rows.empty()) {
        rows.push_back({.icon = icon::kClear, .title = tr("install/cancelled"), .subtitle = tr("install/undone")});
    }
    setHeader(tr("install/result"), m_name);
    setChip(tr(failed ? "install/failed" : report.cancelled ? "install/cancelled" : installed ? "install/installed" : "install/skipped"),
            failed ? Tone::Warning : installed && !report.cancelled ? Tone::Accent : Tone::Neutral);
    setRows(std::move(rows));
}

} // namespace ui
