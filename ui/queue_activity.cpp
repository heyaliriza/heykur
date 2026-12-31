#include "ui/queue_activity.hpp"

#include "core/plan.hpp"
#include "platform/directory_reader.hpp"
#include "platform/package_reader.hpp"
#include "platform/patch_copy.hpp"
#include "platform/queue_file.hpp"
#include "platform/text_file.hpp"
#include "ui/icons.hpp"
#include "ui/install_text.hpp"
#include "ui/text.hpp"

#include <algorithm>
#include <chrono>
#include <memory>
#include <thread>
#include <utility>

namespace ui {
namespace {

using Clock = std::chrono::steady_clock;
using install::JobState;

const char* jobIcon(install::JobKind kind) {
    return kind == install::JobKind::Base     ? icon::kGame
           : kind == install::JobKind::Update ? icon::kUpdate
           : kind == install::JobKind::Patch  ? icon::kPatch
                                              : icon::kExtension;
}

bool hasWarning(const install::QueueGame& game) {
    return std::any_of(game.jobs.begin(), game.jobs.end(), [](const auto& job) {
        return job.state == JobState::Waiting && (job.requiredSystem || job.baseMissing || job.gameCard);
    });
}

float fraction(std::uint64_t done, std::uint64_t total) {
    return total ? static_cast<float>(static_cast<double>(done) / static_cast<double>(total)) : 1.0F;
}

} // namespace

QueueActivity::QueueActivity(AppState& state, install::Queue queue, bool saved, bool approved)
    : m_state(state), m_queue(std::move(queue)), m_saved(saved), m_approved(approved) {
    m_subscription = m_state.changed.subscribe([this] {
        brls::sync([this, closed = closedFlag()] {
            if (!closed->load()) {
                onDrivesChanged();
            }
        });
    });
}

QueueActivity::~QueueActivity() {
    m_state.changed.unsubscribe(m_subscription);
    if (m_control) {
        m_control->cancel();
    }
    if (m_phase == Phase::Running || m_phase == Phase::Checking) {
        brls::Application::getPlatform()->disableScreenDimming(false);
    }
}

void QueueActivity::willAppear(bool resetState) {
    ListActivity::willAppear(resetState);
    // Çıkış tuşu ekran açılırken otomatik eklenir; yükleme sürerken çıkılmamalı.
    getContentView()->registerAction(tr("hints/exit"), brls::BUTTON_START, [this](brls::View*) {
        if (m_phase == Phase::Running) {
            brls::Application::notify(tr("queue/exit_blocked"));
        } else {
            brls::Application::quit();
        }
        return true;
    });
}

void QueueActivity::onReady() {
    addAction(brls::BUTTON_X, tr("queue/discard"), [this] { onSecondary(); });
    addAction(brls::BUTTON_Y, tr("queue/start"), [this] { onPrimary(); });
    enableSearch(m_state.services.askText, true); // alt çubukta yer yok, başlıkta yazar
    check();
}

// Yükleme yalnız salt okunur bağlı diskten yapılır.
const platform::UsbDrive* QueueActivity::usableDrive() const {
    const auto* drive = m_state.drive(m_queue.driveId);
    return drive && drive->readOnly && !m_state.switching() ? drive : nullptr;
}

void QueueActivity::onDrivesChanged() {
    const auto* drive = usableDrive();
    if (m_control) {
        if (!drive || drive->root != m_root) { // çıkıp başka adla geri gelmiş de olabilir
            m_control->loseDrive();
        }
    } else if (m_phase == Phase::NoDrive && drive) {
        check();
    } else if (m_phase == Phase::Stopped) {
        setPhase(m_phase);
        if (m_driveLost) {
            showRows(); // "çıkarıldı" / "geri geldi"
        }
    }
}

install::QueueHooks QueueActivity::makeHooks(const std::string& root) const {
    const auto& contents = m_state.services.contentsDir;
    return {.open =
                [root, working = m_state.services.working](const install::Job& job) -> core::ReadAt {
                    working(job.path);
                    brls::Logger::info("paket açılıyor: {}", job.path); // uygulama kapanırsa son satır hangi pakette kaldığını gösterir
                    const auto file = std::make_shared<platform::PackageReader>(core::joinPath(root, job.path));
                    return [file](std::uint64_t offset, void* out, std::size_t size) { return file->read(offset, out, size); };
                },
            .driveLost =
                [root, control = m_control] {
                    // Çıkarılma bildirimi okuma hatasından biraz sonra gelebilir.
                    const auto unreadable = [&root] { return platform::readDirectory(root, std::atomic<bool>{false}).error != 0; };
                    if (unreadable()) {
                        return true;
                    }
                    for (int i = 0; i < 30 && !control->driveLost(); ++i) {
                        std::this_thread::sleep_for(std::chrono::milliseconds(100));
                    }
                    return control->driveLost() || unreadable();
                },
            .measurePatch = [root, contents, working = m_state.services.working](const install::Job& job, const std::atomic<bool>& cancel) {
                working(job.path);
                return platform::measurePatchJob(job, root, contents, cancel);
            },
            .copyPatch = [root, contents, working = m_state.services.working](const install::Job& job, const std::atomic<bool>& cancel,
                                          const std::function<void(const install::Progress&)>& progress) {
                working(job.path);
                auto out = platform::runPatchJob(job, root, contents, cancel, progress);
                brls::Logger::info("yama {} -> {}: {} bayt, neden {}, iptal {}", job.path, core::formatTitleId(job.titleId), out.bytes,
                                   static_cast<int>(out.failure.reason), out.cancelled);
                return out;
            },
            .blocked = [paths = m_state.blocked()](const install::Job& job) { return paths.contains(job.path); }};
}

void QueueActivity::setPhase(Phase phase) {
    m_phase = phase;
    const bool failed = install::countJobs(m_queue).failed > 0;
    const bool waiting = install::countJobs(m_queue).waiting > 0;
    const char* primary = "queue/start";
    const char* secondary = "queue/discard";
    bool canPrimary = false;
    bool canSecondary = m_saved;
    switch (phase) {
    case Phase::NoDrive:
    case Phase::Checking:
        break;
    case Phase::Ready:
        primary = m_saved ? "queue/resume" : "queue/start";
        canPrimary = waiting && fits() && !m_targetError;
        break;
    case Phase::Running:
        primary = m_control && m_control->paused() ? "queue/unpause" : "queue/pause";
        secondary = "queue/skip";
        canPrimary = canSecondary = true;
        break;
    case Phase::Stopped:
        primary = "queue/resume";
        canPrimary = usableDrive() != nullptr;
        break;
    case Phase::Finished:
        secondary = "queue/retry";
        canSecondary = failed;
        break;
    }
    setAction(brls::BUTTON_Y, tr(primary), canPrimary);
    setAction(brls::BUTTON_X, tr(secondary), canSecondary);
    setAction(brls::BUTTON_B, tr(phase == Phase::Running ? "queue/cancel" : "app/back"));
}

void QueueActivity::check() {
    setHeader(tr("queue/title"), {});
    setChip({});
    setPanel({});
    m_targetError = 0;
    const auto* drive = usableDrive();
    if (!drive) {
        setPhase(Phase::NoDrive);
        setMessage({.icon = icon::kDisk, .title = tr("queue/drive_wait"), .subtitle = tr("app/drive_removed_detail")});
        return;
    }
    m_root = drive->root;
    m_control = std::make_shared<install::QueueControl>();
    setPhase(Phase::Checking);
    brls::Application::getPlatform()->disableScreenDimming(true); // çok oyunda denetim uzun sürer
    showLoading(tr("queue/checking"));

    struct Result {
        install::Queue queue;
        install::QueueStop stop = install::QueueStop::Finished;
        install::Rc targetError = 0;
        std::uint64_t free = 0;
        bool other = false;
    };
    auto result = std::make_shared<Result>();
    result->queue = m_queue;
    auto hooks = makeHooks(m_root);
    hooks.checked = [this, closed = closedFlag()](std::size_t done, std::size_t total) {
        brls::sync([this, closed, done, total] {
            if (!closed->load()) {
                setLoadingDetail(tr("queue/check_progress", done, total));
            }
        });
    };
    brls::async([this, closed = closedFlag(), control = m_control, hooks, result, saved = m_saved,
                 file = m_state.services.queueFile, open = m_state.services.openInstallTarget, working = m_state.services.working] {
        if (control->stop()) {
            result->stop = install::QueueStop::DriveLost; // ya da ekran kapandı, sonuca bakan yok
        } else if (const auto target = open(result->queue.internal, result->targetError)) {
            result->stop = install::checkQueue(result->queue, *target, *control, hooks);
            if (!result->targetError) {
                result->targetError = target->freeSpace(result->free);
            }
        }
        working({});
        result->other = !saved && platform::loadQueue(file).has_value();
        brls::sync([this, closed, result] {
            if (closed->load()) {
                return;
            }
            brls::Application::getPlatform()->disableScreenDimming(false);
            const bool lost = result->stop == install::QueueStop::DriveLost || m_control->driveLost();
            m_control.reset();
            if (lost) {
                check(); // disk yoksa bekler, geri geldiyse baştan denetler
                return;
            }
            m_queue = std::move(result->queue);
            m_free = result->free;
            m_targetError = result->targetError;
            m_replacesOther = result->other;
            const auto counts = install::countJobs(m_queue);
            brls::Logger::info("kuyruk denetimi: {} bekliyor, {} atlandı, {} hatalı, gereken {}, boş {}, hedef hatası 0x{:X}",
                               counts.waiting, counts.skipped, counts.failed, install::waitingBytes(m_queue), m_free,
                               m_targetError);
            if (counts.waiting || m_targetError) {
                setPhase(Phase::Ready);
                showRows();
                if (std::exchange(m_approved, false)) {
                    onPrimary(); // uyarı varsa yine sorar
                }
            } else {
                if (m_saved) { // kayıttakilerin hepsi bu arada yüklenmiş ya da yüklenemiyor
                    platform::removeQueue(m_state.services.queueFile);
                }
                platform::writeTextFile(m_state.services.reportFile, queueReport(m_queue));
                finishRun(install::QueueStop::Finished, 0);
            }
        });
    });
}

Row QueueActivity::gameRow(std::size_t index) const {
    const auto& game = m_queue.games[index];
    Row row{.icon = icon::kGame, .title = game.name, .tone = Tone::Accent};
    if (game.removed) {
        row.icon = icon::kClear;
        row.subtitle = tr("queue/removed");
        row.tone = Tone::Neutral;
        return row;
    }
    const install::Job* failed = nullptr;
    std::size_t installed = 0;
    std::size_t waiting = 0;
    std::uint64_t bytes = 0;
    std::size_t dlcs = 0;
    for (const auto& job : game.jobs) {
        failed = !failed && job.state == JobState::Failed ? &job : failed;
        installed += job.state == JobState::Installed;
        waiting += job.state == JobState::Waiting;
        bytes += job.state == JobState::Waiting ? job.bytes : 0;
        if (job.kind == install::JobKind::Dlc) {
            ++dlcs;
        }
    }
    const auto add = [&row](const std::string& text) { row.subtitle += (row.subtitle.empty() ? "" : "  ·  ") + text; };
    if (failed) {
        row.icon = icon::kWarning;
        row.tone = Tone::Warning;
        add(jobTitle(*failed) + ": " + reasonText(failed->failure));
    }
    for (const auto& job : game.jobs) {
        if (job.state == JobState::Waiting && m_phase == Phase::Ready) {
            if (job.requiredSystem) {
                add(tr("queue/warn_firmware", jobTitle(job), install::systemVersionText(job.requiredSystem)));
                row.tone = Tone::Warning;
            } else if (job.baseMissing) {
                add(tr("queue/warn_base"));
                row.tone = Tone::Warning;
            } else if (job.gameCard) {
                add(tr("queue/warn_card", jobTitle(job)));
                row.tone = Tone::Warning;
            }
        }
    }
    if (row.subtitle.empty()) {
        for (const auto& job : game.jobs) {
            if (job.kind != install::JobKind::Dlc || dlcs == 1) {
                add(jobTitle(job) + (job.state == JobState::Waiting ? "" : " " + jobResult(job)));
            }
        }
        if (dlcs > 1) {
            add(tr("library/dlc_count", dlcs));
        }
    }
    if (m_phase == Phase::Running && index == m_current && waiting) {
        row.icon = icon::kUpdate;
        row.detail = tr("queue/running");
    } else if (failed) {
        row.detail = tr("queue/failed");
    } else if (waiting) {
        row.detail = core::formatBytes(bytes);
        row.tone = m_phase == Phase::Ready ? row.tone : Tone::Neutral;
    } else if (installed) {
        row.icon = icon::kCheck;
        row.detail = tr("queue/done");
    } else {
        row.detail = tr("queue/skipped");
        row.tone = Tone::Neutral;
    }
    return row;
}

void QueueActivity::showRows(std::optional<std::size_t> focusGame) {
    const auto counts = install::countJobs(m_queue);
    const std::string target = tr("summary/target", tr(m_queue.internal ? "summary/internal" : "summary/sd"));
    std::vector<Row> rows;
    const std::size_t before = m_gameRows;
    // Üstte pencere açıkken odak bilinmez; yüklenen oyuna dönülür.
    std::size_t focus = focusedRow().value_or(m_phase == Phase::Running ? before + m_current : 0);
    if (m_phase == Phase::Ready) {
        const std::uint64_t needed = install::waitingBytes(m_queue);
        setHeader(tr("queue/title"),
                  (counts.waiting ? tr("queue/estimate", estimateText(estimatedMinutes())) + "  ·  " : "") + tr("queue/toggle_hint"));
        rows.push_back({.icon = icon::kStorage,
                        .title = target,
                        .subtitle = tr("install/space", core::formatBytes(needed), core::formatBytes(m_free)),
                        .tone = Tone::Accent});
        if (m_targetError) {
            rows.push_back({.icon = icon::kWarning,
                            .title = reasonText({install::Step::Target, install::Reason::System, m_targetError, {}}),
                            .subtitle = tr("queue/target_failed"),
                            .tone = Tone::Warning});
            setChip(tr("queue/failed"), Tone::Warning);
        } else if (!counts.waiting) {
            setChip(tr("install/nothing"));
        } else if (const auto missing = core::shortfall(needed, m_free)) {
            setChip(tr("summary/short", core::formatBytes(missing)), Tone::Warning);
        } else {
            setChip(tr("summary/fits"), Tone::Accent);
        }
    } else if (m_phase == Phase::Running) {
        showRunningHeader();
        setChip(countsText({0, counts.installed, counts.skipped, counts.failed}), counts.failed ? Tone::Warning : Tone::Neutral);
    } else {
        setHeader(tr(m_phase == Phase::Finished ? "queue/result" : "queue/title"), countsText(counts));
        if (m_phase == Phase::Finished) {
            setChip(tr(counts.failed ? "queue/failed" : "queue/done"), counts.failed ? Tone::Warning : Tone::Accent);
        } else {
            const bool back = m_driveLost && usableDrive();
            setChip(tr(m_targetError ? "queue/failed"
                       : back        ? "queue/drive_ready"
                       : m_driveLost ? "queue/drive_lost"
                                     : "queue/cancelled"),
                    back ? Tone::Accent : Tone::Warning);
        }
        if (m_targetError) {
            rows.push_back({.icon = icon::kWarning,
                            .title = reasonText({install::Step::Target, install::Reason::System, m_targetError, {}}),
                            .subtitle = tr("queue/target_failed"),
                            .tone = Tone::Warning});
        } else if (m_phase == Phase::Stopped && m_driveLost) {
            const bool back = usableDrive() != nullptr;
            rows.push_back({.icon = icon::kDisk,
                            .title = tr(back ? "queue/drive_back" : "queue/drive_lost"),
                            .subtitle = tr("queue/drive_lost_detail"),
                            .tone = back ? Tone::Accent : Tone::Warning});
        }
    }
    const bool patched = m_phase == Phase::Finished && std::any_of(m_queue.games.begin(), m_queue.games.end(), [](const auto& game) {
        return std::any_of(game.jobs.begin(), game.jobs.end(), [](const auto& job) {
            return job.kind == install::JobKind::Patch && job.state == JobState::Installed;
        });
    });
    if (patched) {
        rows.push_back({.icon = icon::kPatch, .title = tr("queue/patched"), .subtitle = tr("queue/patched_detail"), .tone = Tone::Accent});
    }
    for (auto& row : rows) {
        row.pinned = true;
    }
    m_gameRows = rows.size();
    for (std::size_t i = 0; i < m_queue.games.size(); ++i) {
        rows.push_back(gameRow(i));
    }
    // Odak aynı oyunda kalır; önceki satırların sayısı değişmiş olabilir.
    // Yama notu uzun listede yukarıda kalıp görünmesin diye sonuç ondan başlar.
    focus = focusGame ? m_gameRows + *focusGame : patched ? 0 : focus >= before ? focus - before + m_gameRows : focus;
    focus = std::min(focus, rows.size() - 1);
    if (m_phase == Phase::Running && m_shownPhase == Phase::Running && !focusGame) {
        refreshRows(std::move(rows), focus); // kullanıcı gezinirken liste baştan kurulup kaymasın
    } else {
        setRows(std::move(rows), focus);
    }
    m_shownPhase = m_phase;
}

std::uint64_t QueueActivity::estimatedMinutes() const {
    return core::estimatedMinutes(install::waitingBytes(m_queue), m_state.installRate(m_queue.internal).bytesPerSecond);
}

void QueueActivity::showRunningHeader() {
    const std::string target = tr("summary/target", tr(m_queue.internal ? "summary/internal" : "summary/sd"));
    setHeader(tr("queue/title"), tr("queue/position", m_current + 1, m_queue.games.size(), target) + "  ·  " +
                                     tr("queue/estimate", estimateText(m_minutes)));
}

std::string QueueActivity::rowAction(std::size_t row) const {
    if (row < m_gameRows || row - m_gameRows >= m_queue.games.size()) {
        return {};
    }
    const auto& game = m_queue.games[row - m_gameRows];
    if (m_phase == Phase::Ready) {
        return !install::isWaiting(game) ? std::string{} : tr(game.removed ? "app/restore" : "app/remove");
    }
    return m_phase == Phase::Stopped || m_phase == Phase::Finished ? tr("app/details") : std::string{};
}

void QueueActivity::onRow(std::size_t row) {
    if (row < m_gameRows || row - m_gameRows >= m_queue.games.size()) {
        return;
    }
    auto& game = m_queue.games[row - m_gameRows];
    if (m_phase == Phase::Ready) {
        if (install::isWaiting(game)) {
            game.removed = !game.removed;
            setPhase(Phase::Ready);
            showRows();
        }
    } else if (m_phase == Phase::Stopped || m_phase == Phase::Finished) {
        std::vector<Row> rows;
        for (const auto& job : game.jobs) {
            const bool failed = job.state == JobState::Failed;
            rows.push_back({.icon = failed ? icon::kWarning : jobIcon(job.kind),
                            .title = jobTitle(job) + "  ·  " + jobResult(job),
                            .subtitle = job.failure.content.empty() ? job.path : job.failure.content + "  ·  " + job.path,
                            .tone = failed                             ? Tone::Warning
                                    : job.state == JobState::Installed ? Tone::Accent
                                                                       : Tone::Neutral});
        }
        brls::Application::pushActivity(new InfoListActivity(game.name, core::formatTitleId(game.baseId), std::move(rows)));
    }
}

void QueueActivity::onPrimary() {
    if (m_phase == Phase::Ready) {
        if (install::countJobs(m_queue).waiting && fits() && !m_targetError) {
            askStart();
        }
    } else if (m_phase == Phase::Running) {
        m_control->setPaused(!m_control->paused());
        setPhase(m_phase);
        showPanel();
    } else if (m_phase == Phase::Stopped && usableDrive()) {
        run();
    }
}

void QueueActivity::onSecondary() {
    const auto closed = closedFlag();
    if (m_phase == Phase::Running) {
        const std::size_t game = m_current;
        confirm(tr("queue/confirm_skip", m_queue.games[game].name), tr("queue/skip"), [this, closed, game] {
            if (!closed->load() && m_control && m_phase == Phase::Running) {
                m_control->skip(game); // bu arada bittiyse etkisizdir
                setPhase(m_phase);
                showPanel();
            }
        });
    } else if (m_phase == Phase::Finished) {
        if (install::countJobs(m_queue).failed) {
            m_state.unblock();
            install::retryFailed(m_queue);
            check();
        }
    } else if (m_saved) {
        confirm(tr("queue/confirm_discard"), tr("queue/discard"), [this, closed] {
            if (!closed->load() && !m_control) {
                platform::removeQueue(m_state.services.queueFile); // yalnız bu uygulamanın sıra kaydı
                leave();
            }
        });
    }
}

void QueueActivity::onBack() {
    if (m_phase != Phase::Running) {
        leave(); // denetim sürüyorsa yıkıcı durdurur
        return;
    }
    confirm(tr("queue/confirm_cancel"), tr("queue/stop"), [this, closed = closedFlag()] {
        if (!closed->load() && m_control && m_phase == Phase::Running) {
            m_control->cancel();
            showPanel();
        }
    });
}

void QueueActivity::askStart() {
    const auto warned = std::count_if(m_queue.games.begin(), m_queue.games.end(),
                                      [](const auto& game) { return !game.removed && hasWarning(game); });
    std::string text;
    if (m_replacesOther) {
        text = tr("queue/confirm_replace");
    }
    if (warned) {
        text += (text.empty() ? "" : "\n\n") + tr("queue/confirm", warned);
    }
    if (text.empty()) {
        run();
        return;
    }
    confirm(text, tr("queue/start"), [this, closed = closedFlag()] {
        if (!closed->load() && m_phase == Phase::Ready) {
            run();
        }
    });
}

void QueueActivity::run() {
    const auto* drive = usableDrive();
    if (!drive) {
        check();
        return;
    }
    std::erase_if(m_queue.games, [](const auto& game) { return game.removed; });
    const auto first = std::find_if(m_queue.games.begin(), m_queue.games.end(), install::isWaiting);
    if (first == m_queue.games.end()) {
        return;
    }
    m_current = static_cast<std::size_t>(first - m_queue.games.begin());
    m_root = drive->root;
    m_driveLost = false;
    m_targetError = 0;
    m_saved = true;
    m_replacesOther = false;
    m_minutes = estimatedMinutes();
    m_control = std::make_shared<install::QueueControl>();
    m_panel = {.title = m_queue.games[m_current].name, .detail = {}, .total = tr("app/loading"), .speed = {}};
    brls::Application::getPlatform()->disableScreenDimming(true); // uyku ve kararma kapalı
    setPhase(Phase::Running);
    showPanel();
    showRows(m_current);
    brls::Logger::info("kuyruk başladı: {} oyun, {} bayt", m_queue.games.size(), install::waitingBytes(m_queue));

    auto hooks = makeHooks(m_root);
    const auto onScreen = [closed = closedFlag()](std::function<void()> action) {
        brls::sync([closed, action = std::move(action)] {
            if (!closed->load()) {
                action();
            }
        });
    };
    hooks.changed = [this, onScreen, file = m_state.services.queueFile](const install::Queue& queue) {
        if (!platform::saveQueue(file, queue)) {
            brls::Logger::warning("kuyruk yazılamadı: {}", file);
        }
        onScreen([this, queue] {
            const auto counts = install::countJobs(queue);
            if (counts.waiting && counts.failed > install::countJobs(m_queue).failed) {
                m_state.alert(false); // sonuncuysa bitiş sesi çalar
            }
            m_queue = queue;
            showRows();
        });
    };
    struct Meter {
        core::TransferRate rate;
        core::AverageRate average;
        Clock::time_point start = Clock::now();
        Clock::time_point last;
        std::size_t game = SIZE_MAX;
        std::size_t job = SIZE_MAX;
    };
    const auto meter = std::make_shared<Meter>(); // yalnız arka plan thread'i kullanır
    hooks.progress = [this, onScreen, meter, saved = m_state.installRate(m_queue.internal).bytesPerSecond](const install::QueueProgress& p) {
        const auto now = Clock::now();
        const auto clock = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(now - meter->start).count());
        meter->average.add(clock, p.transferred, p.resumed);
        if (p.resumed) {
            meter->rate = {}; // duraklama süresi hıza karışmasın
        }
        const bool newJob = p.game != meter->game || p.job != meter->job;
        if (!newJob && !p.resumed && now - meter->last < std::chrono::milliseconds(250) && p.jobDone != p.jobTotal) {
            return;
        }
        meter->last = now;
        meter->game = p.game;
        meter->job = p.job;
        meter->rate.add(clock, p.transferred);
        const auto rate = meter->average.bytesPerSecond().value_or(saved);
        const auto minutes = core::estimatedMinutes(p.total - p.done + meter->average.activeSeconds() * rate, rate);
        onScreen([this, p, minutes, speed = speedText(meter->rate, p.total - p.done)] {
            if (p.game >= m_queue.games.size() || p.job >= m_queue.games[p.game].jobs.size()) {
                return;
            }
            const auto& game = m_queue.games[p.game];
            m_panel = {.title = game.name + "  ·  " + jobTitle(game.jobs[p.job]),
                       .detail = tr("install/progress", core::formatBytes(p.jobDone), core::formatBytes(p.jobTotal)),
                       .fraction = fraction(p.jobDone, p.jobTotal),
                       .total = tr("queue/total", core::formatBytes(p.done), core::formatBytes(p.total),
                                   static_cast<int>(fraction(p.done, p.total) * 100)),
                       .speed = speed,
                       .totalFraction = fraction(p.done, p.total)};
            showPanel();
            if (p.game != m_current) {
                // Kullanıcı listede gezinmiyorsa odak yüklenen oyunu izler.
                const bool follow = focusedRow() == m_gameRows + m_current;
                m_current = p.game;
                showRows(follow ? std::optional(m_current) : std::nullopt);
            }
            if (minutes != m_minutes) {
                m_minutes = minutes;
                showRunningHeader();
            }
        });
    };
    brls::async([this, onScreen, meter, control = m_control, hooks, queue = m_queue, file = m_state.services.queueFile,
                 reportFile = m_state.services.reportFile, open = m_state.services.openInstallTarget, working = m_state.services.working]() mutable {
        // Kayıt işe başlamadan yazılır; uygulama ilk pakette kapanırsa da sürsün.
        if (!platform::saveQueue(file, queue)) {
            brls::Logger::warning("kuyruk yazılamadı: {}", file);
            onScreen([] { brls::Application::notify(tr("queue/save_failed")); });
        }
        install::Rc rc = 0;
        auto stop = install::QueueStop::Cancelled;
        if (const auto target = open(queue.internal, rc)) {
            try {
                stop = install::runQueue(queue, *target, *control, hooks);
            } catch (const std::exception& error) { // paket hataları içeride yakalanır; kalanlar "Devam" ile sürer
                brls::Logger::error("kuyruk beklenmedik biçimde durdu: {}", error.what());
            }
        }
        working({});
        if (install::countJobs(queue).waiting) {
            platform::saveQueue(file, queue);
        } else {
            platform::removeQueue(file);
        }
        platform::writeTextFile(reportFile, queueReport(queue));
        onScreen([this, queue, stop, rc, measured = meter->average.bytesPerSecond()] {
            if (measured) {
                m_state.keepInstallRate(queue.internal, *measured);
            }
            brls::Application::getPlatform()->disableScreenDimming(false);
            m_control.reset();
            m_queue = queue;
            finishRun(stop, rc);
            announce(stop);
        });
    });
}

void QueueActivity::showPanel() {
    Panel shown = m_panel;
    if (m_control && m_control->stop()) {
        shown.speed = tr("queue/stopping");
    } else if (m_control && m_control->paused()) {
        shown.speed = tr("queue/paused");
    }
    setPanel(shown);
}

void QueueActivity::finishRun(install::QueueStop stop, install::Rc targetError) {
    setPanel({});
    m_targetError = targetError;
    m_driveLost = stop == install::QueueStop::DriveLost;
    const auto counts = install::countJobs(m_queue);
    m_saved = counts.waiting > 0;
    for (const auto& game : m_queue.games) {
        for (const auto& job : game.jobs) {
            brls::Logger::info("sonuç: {} {}: {}", core::formatTitleId(game.baseId), jobTitle(job), jobResult(job));
            logFailure(job.failure);
        }
    }
    brls::Logger::info("kuyruk bitti: {}, durma {}, hedef hatası 0x{:X}", countsText(counts), static_cast<int>(stop), targetError);
    setPhase(counts.waiting ? Phase::Stopped : Phase::Finished);
    showRows();
    if (m_phase == Phase::Stopped) {
        onDrivesChanged(); // disk bu arada geri gelmiş olabilir
    }
}

void QueueActivity::announce(install::QueueStop stop) {
    if (stop == install::QueueStop::Cancelled && !m_targetError) {
        return; // kullanıcı zaten başında
    }
    const bool finished = m_phase == Phase::Finished;
    m_state.alert(finished && !install::countJobs(m_queue).failed);
    if (!finished || !m_state.alerts().sleep) {
        return;
    }
    const auto delay = m_state.services.sleepDelayMs;
    const auto cancelled = std::make_shared<bool>(false);
    auto* dialog = new brls::Dialog(tr("queue/sleep_soon", delay / 1000));
    dialog->setCancelable(false); // B kapatsaydı uyku iptal olmazdı
    dialog->addButton(tr("app/cancel"), [cancelled] { *cancelled = true; });
    dialog->open();
    brls::delay(delay, [dialog, cancelled, sleep = m_state.services.sleep] {
        // Üstünde başka pencere açıldıysa kullanıcı başındadır.
        if (*cancelled || brls::Application::getActivitiesStack().back()->getContentView() != dialog) {
            return;
        }
        *cancelled = true;
        dialog->close([sleep] {
            const auto rc = sleep();
            brls::Logger::info("uyku istendi: 0x{:X}", rc);
            if (rc) {
                brls::sync([rc] { showMessage(tr("queue/sleep_failed", rc)); });
            }
        });
    });
}

} // namespace ui
