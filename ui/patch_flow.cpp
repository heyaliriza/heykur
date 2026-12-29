#include "ui/patch_flow.hpp"

#include "core/title.hpp"
#include "platform/patch_copy.hpp"
#include "ui/busy_activity.hpp"
#include "ui/text.hpp"

#include <chrono>
#include <cstring>

namespace ui {
namespace {

using Clock = std::chrono::steady_clock;

void showError(int error, const std::string& path) {
    brls::Logger::warning("yama kopyalanamadı: {} ({}) {}", std::strerror(error), error, path);
    showMessage(tr("patches/failed", std::strerror(error), error, path));
}

void copy(std::shared_ptr<const platform::PatchPlan> plan, std::function<void()> done) {
    runBusy(
        tr("patches/copying"), true,
        [plan](const std::atomic<bool>& cancel, const auto& report) {
            return platform::copyPatches(*plan, cancel, [&, last = Clock::time_point{}](std::uint64_t bytes) mutable {
                if (const auto now = Clock::now(); now - last > std::chrono::milliseconds(150) || bytes == plan->bytes) {
                    last = now;
                    report(tr("install/progress", core::formatBytes(bytes), core::formatBytes(plan->bytes)),
                           plan->bytes ? static_cast<float>(static_cast<double>(bytes) / static_cast<double>(plan->bytes)) : 1.0F);
                }
            });
        },
        [done](const platform::PatchResult& result) {
            brls::Logger::info("yama: {} dosya kopyalandı, iptal: {}", result.copied, result.cancelled);
            if (result.error) {
                showError(result.error, result.failedPath);
            } else if (result.cancelled) {
                showMessage(tr("patches/cancelled"));
            } else {
                done();
            }
        });
}

} // namespace

std::set<std::uint64_t> patchesOnSd(const std::string& contentsDir, const std::vector<core::Patch>& patches) {
    std::set<std::uint64_t> out;
    for (const auto& patch : patches) {
        if (patch.titleId && !out.contains(patch.titleId) && platform::hasPatch(contentsDir + "/" + core::formatTitleId(patch.titleId))) {
            out.insert(patch.titleId);
        }
    }
    return out;
}

std::string patchTarget(const AppState& state, std::uint64_t titleId) {
    return state.services.contentsDir + "/" + core::formatTitleId(titleId);
}

void copyPatches(AppState& state, const std::string& driveId, const std::vector<core::Patch>& patches,
                 std::function<void()> done) {
    const auto* drive = state.drive(driveId);
    if (!drive) {
        return showMessage(tr("app/drive_removed"));
    }
    std::vector<platform::PatchJob> jobs;
    for (const auto& patch : patches) {
        if (patch.titleId) {
            jobs.push_back({core::joinPath(drive->root, patch.path), patchTarget(state, patch.titleId)});
        }
    }
    struct Checked {
        std::shared_ptr<platform::PatchPlan> plan;
        std::optional<std::uint64_t> free;
        bool cancelled;
    };
    runBusy(
        tr("patches/reading"), true,
        [jobs, space = state.services.storageSpace](const std::atomic<bool>& cancel, const auto&) {
            auto plan = std::make_shared<platform::PatchPlan>(platform::planPatches(jobs, cancel));
            return Checked{std::move(plan), space().sdCard, cancel.load()};
        },
        [done](const Checked& checked) {
            const auto& plan = checked.plan;
            if (checked.cancelled) {
                return;
            }
            if (plan->error) {
                return showError(plan->error, plan->failedPath);
            }
            if (!plan->empty.empty()) {
                return showMessage(tr("patches/nothing", plan->empty));
            }
            if (checked.free && plan->bytes > *checked.free) {
                return showMessage(tr("patches/no_space", core::formatBytes(plan->bytes), core::formatBytes(*checked.free)));
            }
            if (plan->existing) {
                return confirm(tr("patches/confirm_replace", plan->existing), tr("patches/replace"), [plan, done] { copy(plan, done); });
            }
            copy(plan, done);
        });
}

} // namespace ui
