#include "ui/install_text.hpp"

#include "ui/text.hpp"

namespace ui {
namespace {

std::string timeText(std::uint64_t seconds) {
    if (seconds >= 3600) {
        return tr("install/hours", seconds / 3600, seconds % 3600 / 60);
    }
    return seconds >= 60 ? tr("install/minutes", seconds / 60, seconds % 60) : tr("install/seconds", seconds);
}

} // namespace

std::string stepText(install::Step step) {
    switch (step) {
    case install::Step::Target: return tr("install/step_target");
    case install::Step::Open: return tr("install/step_open");
    case install::Step::Meta: return tr("install/step_meta");
    case install::Step::Space: return tr("install/step_space");
    case install::Step::Copy: return tr("install/step_copy");
    case install::Step::Ticket: return tr("install/step_ticket");
    case install::Step::Register: return tr("install/step_register");
    case install::Step::Record: return tr("install/step_record");
    }
    return tr("install/step_open");
}

std::string reasonText(const install::Failure& failure) {
    switch (failure.reason) {
    case install::Reason::System: // konsolun kendi gösterimi: 2002-4633
        return tr("install/reason_system", 2000 + (failure.rc & 0x1FF), failure.rc >> 9 & 0x1FFF, failure.rc);
    case install::Reason::ReadFailed: return tr("install/reason_read");
    case install::Reason::BadPackage: return tr("install/reason_package");
    case install::Reason::DecodeFailed: return tr("install/reason_decode");
    case install::Reason::MissingContent: return tr("install/reason_missing");
    case install::Reason::HashMismatch: return tr("install/reason_hash");
    case install::Reason::TicketMissing: return tr("install/reason_ticket");
    case install::Reason::NoSpace: return tr("install/reason_space");
    case install::Reason::WrongGame: return tr("install/reason_wrong_game");
    case install::Reason::WriteFailed: return tr("install/reason_write", static_cast<int>(failure.rc));
    case install::Reason::Unexpected: return tr("install/reason_unexpected", failure.content);
    case install::Reason::Crashed: return tr("install/reason_crashed");
    case install::Reason::None: break;
    }
    return {};
}

std::string speedText(const core::TransferRate& rate, std::uint64_t left) {
    const auto speed = rate.bytesPerSecond();
    if (!speed || *speed == 0) {
        return {};
    }
    return tr("install/speed", core::formatBytes(*speed)) + "  ·  " + tr("install/left", timeText((left + *speed - 1) / *speed));
}

std::string estimateText(std::uint64_t minutes) {
    return minutes < 60 ? tr("install/estimate", minutes) : tr("install/estimate_long", minutes, minutes / 60, minutes % 60);
}

void logFailure(const install::Failure& failure) {
    if (failure.reason != install::Reason::None) {
        brls::Logger::error("yükleme hatası: adım {}, neden {}, 0x{:X}, {}", static_cast<int>(failure.step),
                            static_cast<int>(failure.reason), failure.rc, failure.content);
    }
}

std::string jobTitle(const install::Job& job) {
    if (job.kind == install::JobKind::Base) {
        return tr("library/base");
    }
    if (job.kind == install::JobKind::Patch) {
        return tr("queue/patch");
    }
    const std::string name = tr(job.kind == install::JobKind::Update ? "library/update" : "install/dlc");
    return job.version ? name + " v" + std::to_string(job.version) : name;
}

std::string jobResult(const install::Job& job) {
    switch (job.state) {
    case install::JobState::Waiting:
        return tr("queue/waiting");
    case install::JobState::Installed:
        return tr("queue/installed");
    case install::JobState::Failed:
        return reasonText(job.failure) + "  ·  " + stepText(job.failure.step);
    case install::JobState::Skipped:
        break;
    }
    switch (job.skip) {
    case install::SkipReason::NewerInstalled:
        return tr("queue/skip_newer");
    case install::SkipReason::BaseFailed:
        return tr("queue/skip_base");
    case install::SkipReason::UpdateFailed:
        return tr("queue/skip_update");
    case install::SkipReason::User:
        return tr("queue/skip_user");
    default:
        return tr("queue/skip_same");
    }
}

std::string countsText(const install::QueueCounts& counts) {
    std::string out;
    const auto add = [&out](const char* key, std::size_t count) {
        if (count) {
            out += (out.empty() ? "" : "  ·  ") + tr(key, count);
        }
    };
    add("queue/count_installed", counts.installed);
    add("queue/count_skipped", counts.skipped);
    add("queue/count_failed", counts.failed);
    add("queue/count_waiting", counts.waiting);
    return out;
}

std::string queueReport(const install::Queue& queue) {
    std::string out = tr("summary/target", tr(queue.internal ? "summary/internal" : "summary/sd")) + "\n" +
                      countsText(install::countJobs(queue)) + "\n";
    for (const auto& game : queue.games) {
        out += "\n" + game.name + "  [" + core::formatTitleId(game.baseId) + "]\n";
        for (const auto& job : game.jobs) {
            out += "  " + jobTitle(job) + ": " + jobResult(job) + "\n    " + job.path + (job.titleId ? " -> atmosphere/contents/" + core::formatTitleId(job.titleId) : "") + "\n";
            if (!job.failure.content.empty()) {
                out += "    " + job.failure.content + "\n";
            }
        }
    }
    return out;
}

} // namespace ui
