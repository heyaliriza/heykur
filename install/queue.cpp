#include "install/queue.hpp"

#include <borealis/extern/nlohmann/json.hpp>

#include <algorithm>

namespace install {
namespace {

using Json = nlohmann::json;
constexpr int kFormat = 3; // 3: yama işleri

void skipJob(Job& job, SkipReason reason) {
    job.state = JobState::Skipped;
    job.skip = reason;
}

void failJob(Job& job, Failure failure) {
    job.state = JobState::Failed;
    job.failure = std::move(failure);
}

void skipWaiting(QueueGame& game, SkipReason reason) {
    for (auto& job : game.jobs) {
        if (job.state == JobState::Waiting) {
            skipJob(job, reason);
        }
    }
}

// Oyun eksik kurulduysa yama ona uymaz; eski sürümle açılıp çökebilir.
void skipOrphanPatches(QueueGame& game) {
    bool baseFailed = false;
    bool updateFailed = false;
    bool updateFine = false; // base konsoldaysa diskteki base'in bozuk olması önemsizdir
    for (const auto& job : game.jobs) {
        const bool failed = job.state == JobState::Failed;
        baseFailed = baseFailed || (job.kind == JobKind::Base && failed);
        updateFailed = updateFailed || (job.kind == JobKind::Update && failed);
        updateFine = updateFine || (job.kind == JobKind::Update && !failed && job.skip != SkipReason::BaseFailed);
    }
    if (!updateFailed && (!baseFailed || updateFine)) {
        return;
    }
    for (auto& job : game.jobs) {
        if (job.kind == JobKind::Patch && job.state == JobState::Waiting) {
            skipJob(job, updateFailed ? SkipReason::UpdateFailed : SkipReason::BaseFailed);
        }
    }
}

bool hasBase(const QueueGame& game, JobState state) {
    return std::any_of(game.jobs.begin(), game.jobs.end(),
                       [state](const Job& job) { return job.kind == JobKind::Base && job.state == state; });
}

// Disk gidince okuma hatası paketin suçu değildir.
bool driveGone(const Failure& failure, const Job& job, const QueueControl& control, const QueueHooks& hooks) {
    if (failure.reason != Reason::ReadFailed && failure.reason != Reason::BadPackage) {
        return false;
    }
    // driveLost bildirimi bekleyebilir. Yeniden açılan dosya okunuyorsa disk
    // yerindedir, paket gerçekten bozuktur; her bozuk pakette beklenmez.
    char first;
    if (failure.reason == Reason::BadPackage && !control.driveLost() && hooks.open(job)(0, &first, 1)) {
        return false;
    }
    return hooks.driveLost();
}

QueueStop stopReason(const QueueControl& control) {
    return control.driveLost() ? QueueStop::DriveLost : control.cancelled() ? QueueStop::Cancelled : QueueStop::Finished;
}

// Dosya adı yerine CNMT'deki tür ve sürüm geçerli olur.
void applyInspection(Job& job, std::uint64_t baseId, const Inspection& seen) {
    if (seen.failure.reason != Reason::None) {
        return failJob(job, seen.failure);
    }
    bool fresh = false;
    bool newer = false;
    job.bytes = 0;
    job.requiredSystem = 0;
    job.baseMissing = false;
    job.gameCard = false;
    // Birden çok oyunlu kartta kuyruktaki oyunun bulunması yeter; hepsi kurulur.
    const auto own = std::find_if(seen.titles.begin(), seen.titles.end(),
                                  [baseId](const TitleInfo& title) { return title.applicationId == baseId; });
    if (own == seen.titles.end()) {
        return failJob(job, {Step::Meta, Reason::WrongGame, 0, core::formatTitleId(seen.titles.front().key.id)});
    }
    for (const auto& title : seen.titles) {
        newer = newer || title.state == TitleState::NewerInstalled;
        if (title.state != TitleState::New) {
            continue;
        }
        fresh = true;
        job.bytes += title.bytes;
        job.baseMissing = job.baseMissing || title.baseMissing;
        job.gameCard = job.gameCard || title.gameCard;
        if (title.systemTooOld) {
            job.requiredSystem = std::max(job.requiredSystem, title.requiredSystem);
        }
    }
    const auto& first = own->key;
    job.version = first.version;
    job.kind = first.type == kApplication ? JobKind::Base : first.type == kPatch ? JobKind::Update : JobKind::Dlc;
    if (!fresh) {
        skipJob(job, newer ? SkipReason::NewerInstalled : SkipReason::AlreadyInstalled);
    }
}

// Sürümü adından bilinmeyen update'lerden yalnız en yenisi kalır.
void pickNewest(QueueGame& game) {
    const Job* best = nullptr;
    for (const auto& job : game.jobs) {
        if (job.candidate && job.state != JobState::Failed && (!best || job.version > best->version)) {
            best = &job;
        }
    }
    const std::string keep = best ? best->path : std::string{};
    std::erase_if(game.jobs, [&keep](const Job& job) {
        return job.candidate && job.state != JobState::Failed && job.path != keep;
    });
    for (auto& job : game.jobs) {
        job.candidate = false;
    }
}

Failure firstFailure(const Report& report) {
    if (report.failure.reason != Reason::None) {
        return report.failure;
    }
    for (const auto& title : report.titles) {
        if (title.failure.reason != Reason::None) {
            return title.failure;
        }
    }
    return {};
}

bool baseReady(const Report& report) {
    return std::any_of(report.titles.begin(), report.titles.end(), [](const TitleReport& title) {
        return title.info.key.type == kApplication &&
               (title.outcome == Outcome::Installed || title.outcome == Outcome::Skipped);
    });
}

void applyReport(Job& job, const Report& report) {
    if (auto failure = firstFailure(report); failure.reason != Reason::None) {
        return failJob(job, std::move(failure));
    }
    const bool installed = std::any_of(report.titles.begin(), report.titles.end(),
                                       [](const auto& title) { return title.outcome == Outcome::Installed; });
    if (installed) {
        job.state = JobState::Installed;
        return;
    }
    const bool newer = std::any_of(report.titles.begin(), report.titles.end(),
                                   [](const auto& title) { return title.info.state == TitleState::NewerInstalled; });
    skipJob(job, newer ? SkipReason::NewerInstalled : SkipReason::AlreadyInstalled);
}

template <typename E>
E readEnum(const Json& from, const char* name, E last) {
    const int value = from.at(name).get<int>();
    if (value < 0 || value > static_cast<int>(last)) {
        throw Json::other_error::create(501, "enum", &from);
    }
    return static_cast<E>(value);
}

} // namespace

Queue buildQueue(const core::Library& library, const std::vector<std::size_t>& games, bool includeDlc) {
    Queue out;
    for (const std::size_t index : games) {
        const auto& game = library.games[index];
        QueueGame item;
        item.baseId = game.baseId;
        item.name = game.name.empty() ? core::formatTitleId(game.baseId) : game.name;
        const auto add = [&](std::size_t i, JobKind kind, bool candidate = false) {
            const auto& package = library.packages[i];
            Job job;
            job.kind = kind;
            job.path = package.path;
            job.package = package.kind;
            job.candidate = candidate;
            job.version = package.version.value_or(0);
            item.jobs.push_back(std::move(job));
        };
        if (!game.bases.empty()) {
            add(game.bases.front(), JobKind::Base);
        }
        for (std::size_t i = 0; i < (game.updateUncertain ? game.updates.size() : std::min<std::size_t>(game.updates.size(), 1)); ++i) {
            add(game.updates[i], JobKind::Update, game.updateUncertain);
        }
        if (includeDlc) {
            for (const std::size_t dlc : game.dlcs) {
                add(dlc, JobKind::Dlc);
            }
        }
        if (!item.jobs.empty()) {
            out.games.push_back(std::move(item));
        }
    }
    return out;
}

QueueCounts countJobs(const Queue& queue) {
    QueueCounts out;
    for (const auto& game : queue.games) {
        for (const auto& job : game.jobs) {
            if (!game.removed) {
                ++(job.state == JobState::Waiting     ? out.waiting
                   : job.state == JobState::Installed ? out.installed
                   : job.state == JobState::Skipped   ? out.skipped
                                                      : out.failed);
            }
        }
    }
    return out;
}

std::uint64_t waitingBytes(const Queue& queue) {
    std::uint64_t out = 0;
    for (const auto& game : queue.games) {
        for (const auto& job : game.jobs) {
            out += !game.removed && job.state == JobState::Waiting ? job.bytes : 0;
        }
    }
    return out;
}

bool isWaiting(const QueueGame& game) {
    return std::any_of(game.jobs.begin(), game.jobs.end(), [](const Job& job) { return job.state == JobState::Waiting; });
}

void retryFailed(Queue& queue) {
    for (auto& game : queue.games) {
        for (auto& job : game.jobs) {
            if (job.state == JobState::Failed || (job.state == JobState::Skipped && (job.skip == SkipReason::BaseFailed || job.skip == SkipReason::UpdateFailed))) {
                job.state = JobState::Waiting;
                job.skip = SkipReason::None;
                job.failure = {};
            }
        }
    }
}

std::string serializeQueue(const Queue& queue) {
    Json games = Json::array();
    for (const auto& game : queue.games) {
        Json jobs = Json::array();
        for (const auto& job : game.jobs) {
            jobs.push_back({{"kind", static_cast<int>(job.kind)},
                            {"path", job.path},
                            {"package", static_cast<int>(job.package)},
                            {"title", core::formatTitleId(job.titleId)},
                            {"candidate", job.candidate},
                            {"version", job.version},
                            {"state", static_cast<int>(job.state)},
                            {"skip", static_cast<int>(job.skip)},
                            {"step", static_cast<int>(job.failure.step)},
                            {"reason", static_cast<int>(job.failure.reason)},
                            {"rc", job.failure.rc},
                            {"content", job.failure.content}});
        }
        if (!game.removed) {
            games.push_back({{"id", core::formatTitleId(game.baseId)}, {"name", game.name}, {"jobs", std::move(jobs)}});
        }
    }
    const Json out{{"format", kFormat}, {"drive", queue.driveId}, {"internal", queue.internal}, {"games", std::move(games)}};
    return out.dump(1, ' ', false, Json::error_handler_t::replace); // bozuk UTF-8 ad istisna fırlatmasın
}

std::optional<Queue> parseQueue(std::string_view text) {
    try {
        const Json in = Json::parse(text.begin(), text.end());
        const int format = in.at("format").get<int>();
        if (format < 1 || format > kFormat) {
            return std::nullopt;
        }
        Queue out;
        out.driveId = in.at("drive").get<std::string>();
        out.internal = in.at("internal").get<bool>();
        for (const auto& g : in.at("games")) {
            QueueGame game;
            const auto id = core::parseTitleId(g.at("id").get<std::string>());
            if (!id) {
                return std::nullopt;
            }
            game.baseId = *id;
            game.name = g.at("name").get<std::string>();
            for (const auto& j : g.at("jobs")) {
                Job job;
                job.kind = readEnum(j, "kind", JobKind::Patch);
                job.path = j.at("path").get<std::string>();
                job.package = readEnum(j, "package", core::PackageKind::Xcz);
                job.titleId = core::parseTitleId(j.value("title", std::string{})).value_or(0);
                job.candidate = j.at("candidate").get<bool>();
                job.version = j.at("version").get<std::uint32_t>();
                job.state = readEnum(j, "state", JobState::Failed);
                job.skip = readEnum(j, "skip", SkipReason::UpdateFailed);
                job.failure = {readEnum(j, "step", Step::Record), readEnum(j, "reason", Reason::Crashed),
                               j.at("rc").get<Rc>(), j.at("content").get<std::string>()};
                game.jobs.push_back(std::move(job));
            }
            out.games.push_back(std::move(game));
        }
        if (format == 1) { // 0.5.0 yalnız NSP yüklüyordu; diğerleri yeniden denensin
            for (auto& game : out.games) {
                const bool refused = std::any_of(game.jobs.begin(), game.jobs.end(), [](const Job& job) {
                    return job.state == JobState::Failed && job.package != core::PackageKind::Nsp;
                });
                for (auto& job : game.jobs) {
                    if (refused && (job.state == JobState::Failed || job.skip == SkipReason::BaseFailed)) {
                        job.state = JobState::Waiting;
                        job.skip = SkipReason::None;
                        job.failure = {};
                    }
                }
            }
        }
        return out;
    } catch (const Json::exception&) {
        return std::nullopt;
    }
}

void QueueControl::cancel() {
    const std::lock_guard lock(m_mutex);
    m_cancelled = true;
    m_stop = true;
    m_changed.notify_all();
}

void QueueControl::loseDrive() {
    const std::lock_guard lock(m_mutex);
    m_driveLost = true;
    m_stop = true;
    m_changed.notify_all();
}

void QueueControl::skip(std::size_t game) {
    const std::lock_guard lock(m_mutex);
    if (game == m_game) {
        m_skipped = true;
        m_paused = false;
        m_stop = true;
        m_changed.notify_all();
    }
}

void QueueControl::setPaused(bool paused) {
    const std::lock_guard lock(m_mutex);
    m_paused = paused;
    m_changed.notify_all();
}

bool QueueControl::cancelled() const {
    const std::lock_guard lock(m_mutex);
    return m_cancelled;
}
bool QueueControl::driveLost() const {
    const std::lock_guard lock(m_mutex);
    return m_driveLost;
}
bool QueueControl::paused() const {
    const std::lock_guard lock(m_mutex);
    return m_paused;
}
bool QueueControl::skipped() const {
    const std::lock_guard lock(m_mutex);
    return m_skipped;
}

void QueueControl::beginGame(std::size_t game) {
    const std::lock_guard lock(m_mutex);
    m_game = game;
    m_skipped = false;
    m_stop = m_cancelled || m_driveLost;
}

bool QueueControl::waitWhilePaused() {
    std::unique_lock lock(m_mutex);
    const bool waited = m_paused && !m_stop;
    m_changed.wait(lock, [this] { return !m_paused || m_stop; });
    return waited;
}

QueueStop checkQueue(Queue& queue, Target& target, QueueControl& control, const QueueHooks& hooks) {
    const std::size_t total = countJobs(queue).waiting;
    std::size_t done = 0;
    for (std::size_t g = 0; g < queue.games.size(); ++g) {
        auto& game = queue.games[g];
        if (game.removed || !isWaiting(game)) {
            continue;
        }
        control.beginGame(g);
        for (auto& job : game.jobs) {
            if (job.state != JobState::Waiting) {
                continue;
            }
            if (control.stop()) {
                return stopReason(control);
            }
            if (hooks.blocked && hooks.blocked(job)) {
                failJob(job, {Step::Open, Reason::Crashed, 0, job.path});
                if (hooks.checked) {
                    hooks.checked(++done, total);
                }
                continue;
            }
            if (job.kind == JobKind::Patch) {
                const auto seen = hooks.measurePatch(job, control.stop());
                if (seen.cancelled) {
                    return stopReason(control);
                }
                if (driveGone(seen.failure, job, control, hooks)) {
                    return QueueStop::DriveLost;
                }
                job.bytes = seen.bytes;
                if (seen.failure.reason != Reason::None) {
                    failJob(job, seen.failure);
                }
                if (hooks.checked) {
                    hooks.checked(++done, total);
                }
                continue;
            }
            const auto seen = inspect(hooks.open(job), target, control.stop());
            if (seen.cancelled) {
                return stopReason(control);
            }
            if (driveGone(seen.failure, job, control, hooks)) {
                return QueueStop::DriveLost;
            }
            applyInspection(job, game.baseId, seen);
            if (hooks.checked) {
                hooks.checked(++done, total);
            }
        }
        pickNewest(game);
        std::stable_sort(game.jobs.begin(), game.jobs.end(), [](const Job& a, const Job& b) { return a.kind < b.kind; });
        const bool baseWaiting = hasBase(game, JobState::Waiting);
        const bool baseFailed = hasBase(game, JobState::Failed);
        for (auto& job : game.jobs) {
            if (job.state != JobState::Waiting || !job.baseMissing) {
                continue;
            }
            if (baseWaiting) {
                job.baseMissing = false; // önce base yüklenecek
            } else if (baseFailed) {
                skipJob(job, SkipReason::BaseFailed);
            }
        }
        skipOrphanPatches(game);
    }
    return QueueStop::Finished;
}

QueueStop runQueue(Queue& queue, Target& target, QueueControl& control, const QueueHooks& hooks) {
    QueueProgress progress;
    progress.total = waitingBytes(queue);
    const auto report = [&] {
        if (hooks.progress) {
            hooks.progress(progress);
        }
        progress.resumed = false;
    };
    const auto changed = [&] {
        if (hooks.changed) {
            hooks.changed(queue);
        }
    };
    for (std::size_t g = 0; g < queue.games.size(); ++g) {
        auto& game = queue.games[g];
        if (game.removed || !isWaiting(game)) {
            continue;
        }
        control.beginGame(g);
        for (std::size_t j = 0; j < game.jobs.size(); ++j) {
            auto& job = game.jobs[j];
            if (job.state != JobState::Waiting) {
                continue;
            }
            const std::uint64_t before = progress.total - waitingBytes(queue);
            progress.done = before;
            progress.game = g;
            progress.job = j;
            progress.jobDone = 0;
            progress.jobTotal = job.bytes;
            report();
            progress.resumed = control.waitWhilePaused() || progress.resumed;

            const auto advance = [&](const Progress& p) {
                progress.transferred += p.done - progress.jobDone;
                progress.jobDone = p.done;
                progress.jobTotal = p.total;
                progress.done = before + std::min(p.done, job.bytes);
                report();
                progress.resumed = control.waitWhilePaused();
            };
            Report result;
            if (control.stop()) {
                result.cancelled = true;
            } else if (job.kind == JobKind::Patch) {
                auto copied = hooks.copyPatch(job, control.stop(), advance);
                result.cancelled = copied.cancelled;
                result.failure = std::move(copied.failure);
            } else {
                result = install(hooks.open(job), target, control.stop(), advance, game.baseId);
            }
            if (result.cancelled) {
                if (const auto stop = stopReason(control); stop != QueueStop::Finished) {
                    return stop; // iş "bekliyor" kalır, sonra baştan yüklenir
                }
                skipWaiting(game, SkipReason::User);
            } else {
                const auto failure = firstFailure(result);
                if (driveGone(failure, job, control, hooks)) {
                    return QueueStop::DriveLost;
                }
                if (job.kind == JobKind::Patch && failure.reason == Reason::None) {
                    job.state = JobState::Installed;
                } else {
                    applyReport(job, result);
                }
                if (job.state == JobState::Failed && job.kind == JobKind::Base && !baseReady(result)) {
                    skipWaiting(game, SkipReason::BaseFailed);
                }
                skipOrphanPatches(game);
            }
            progress.done = progress.total - waitingBytes(queue); // atlananlar da düşer
            report();
            changed();
        }
    }
    return QueueStop::Finished;
}

} // namespace install
