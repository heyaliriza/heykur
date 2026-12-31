#include "ui/summary_activity.hpp"

#include "core/listing.hpp"
#include "platform/package_reader.hpp"
#include "ui/game_text.hpp"
#include "ui/icons.hpp"
#include "ui/install_text.hpp"
#include "ui/patch_flow.hpp"
#include "ui/queue_activity.hpp"
#include "ui/text.hpp"

#include <algorithm>
#include <set>

namespace ui {
namespace {

// Ölçerken uygulama kapanırsa suçlu paket bilinsin; daha önce kapatan paket açılmaz.
struct Watched {
    std::set<std::string> blocked;
    std::function<void(const std::string&)> working;
};

core::SizePair measurePackage(const std::string& root, const core::Package& package, const Watched& watched) {
    if (watched.blocked.contains(package.path)) {
        return core::packageSize(package, std::nullopt);
    }
    watched.working(package.path);
    brls::Logger::info("boyut ölçülüyor: {}", package.path);
    const platform::PackageReader file(core::joinPath(root, package.path));
    const auto files = core::listContainer(file.reader());
    const auto installed = files ? core::installedBytes(file.reader(), *files) : std::nullopt;
    if (!installed) {
        brls::Logger::warning("kurulu boyut okunamadı, tahmin edildi: {}", package.path);
    }
    return core::packageSize(package, installed);
}

core::PlanItem measureGame(const std::string& root, const core::Library& library, std::size_t index, const Watched& watched) {
    const auto& game = library.games[index];
    core::PlanItem item;
    item.game = index;
    if (!game.bases.empty()) {
        item.base = measurePackage(root, library.packages[game.bases.front()], watched);
    }
    if (!game.updates.empty()) {
        item.update = measurePackage(root, library.packages[game.updates.front()], watched);
    }
    for (const std::size_t dlc : game.dlcs) {
        item.dlc += measurePackage(root, library.packages[dlc], watched);
    }
    return item;
}

std::string installedText(const core::SizePair& size) {
    const std::string text = core::formatBytes(size.installed);
    return size.estimated ? tr("summary/estimated", text) : text;
}

std::string freeText(const std::optional<std::uint64_t>& free) {
    return free ? tr("home/free", core::formatBytes(*free)) : tr("summary/unknown");
}

} // namespace

SummaryActivity::SummaryActivity(AppState& state, std::string driveId, std::shared_ptr<const Scan> scan,
                                 std::vector<std::size_t> games)
    : m_state(state), m_driveId(std::move(driveId)), m_scan(std::move(scan)), m_games(std::move(games)) {
    m_subscription = m_state.changed.subscribe([this] {
        brls::sync([this, closed = closedFlag()] {
            if (!closed->load() && m_items.empty()) {
                measure();
            }
        });
    });
}

SummaryActivity::~SummaryActivity() {
    m_state.changed.unsubscribe(m_subscription);
    if (m_cancel) {
        m_cancel->store(true);
    }
}

void SummaryActivity::onReady() {
    setHeader(tr("summary/title"), {});
    addAction(brls::BUTTON_Y, tr("summary/next"), [this] { openQueue(); });
    addAction(brls::BUTTON_X, tr("library/menu"), [this] { showMenu(); });
    enableSearch(m_state.services.askText, true);
    setAction(brls::BUTTON_X, tr("library/menu"), false);
    setAction(brls::BUTTON_Y, tr("summary/next"), false);
    measure();
}

void SummaryActivity::showMenu() {
    if (m_items.empty()) {
        return;
    }
    std::vector<MenuItem> items{{tr("app/search_menu"), [this] { search(); }}};
    if (canContinue()) {
        items.push_back({tr("summary/remove_all"), [this] { setAllRemoved(true); }});
    }
    if (std::any_of(m_items.begin(), m_items.end(), [](const auto& item) { return item.removed; })) {
        items.push_back({tr("summary/restore_all"), [this] { setAllRemoved(false); }});
    }
    openMenu(tr("library/menu"), std::move(items));
}

void SummaryActivity::setAllRemoved(bool removed) {
    for (const std::size_t row : visibleRows()) {
        if (row >= m_special.size() && row - m_special.size() < m_items.size()) {
            m_items[row - m_special.size()].removed = removed;
        }
    }
    show(focusedRow().value_or(0));
}

void SummaryActivity::measure() {
    if (m_cancel) {
        m_cancel->store(true);
        m_cancel.reset();
    }
    const auto* drive = m_state.drive(m_driveId);
    if (!drive) {
        setMessage({.icon = icon::kDisk, .title = tr("app/drive_removed"), .subtitle = tr("app/drive_removed_detail")});
        return;
    }
    showLoading(tr("summary/measuring"));
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    m_cancel = cancel;
    brls::async([this, cancel, root = drive->root, scan = m_scan, games = m_games, space = m_state.services.storageSpace,
                 contents = m_state.services.contentsDir, watched = Watched{m_state.blocked(), m_state.services.working}] {
        auto items = std::make_shared<std::vector<core::PlanItem>>();
        for (const std::size_t game : games) {
            if (cancel->load()) {
                watched.working({});
                return;
            }
            items->push_back(measureGame(root, scan->library, game, watched));
            brls::sync([this, cancel, done = items->size(), total = games.size()] {
                if (!cancel->load()) {
                    setLoadingDetail(tr("summary/progress", done, total));
                }
            });
        }
        watched.working({});
        auto patches = std::make_shared<std::vector<core::Patch>>();
        for (const std::size_t game : games) {
            for (const auto& patch : scan->patches) {
                if (patch.titleId && core::patchGameId(patch.titleId) == scan->library.games[game].baseId) {
                    patches->push_back(patch);
                }
            }
        }
        brls::sync([this, cancel, items, free = space(), patches, onSd = patchesOnSd(contents, *patches)] {
            // Disk ölçüm sürerken çıktıysa sayılar yanlıştır; geri gelince yeniden ölçülür.
            if (cancel->load() || !m_state.drive(m_driveId)) {
                return;
            }
            m_cancel.reset();
            m_items = std::move(*items);
            m_space = free;
            m_patches = std::move(*patches);
            m_patchesOnSd = onSd;
            m_toInternal = !m_space.sdCard && m_space.internal;
            const auto total = core::planTotal(m_items, true);
            brls::Logger::info("özet: {} oyun, okunacak {}, kurulu {}, tahmini: {}, SD boş {}, dahili boş {}", m_items.size(),
                               total.read, total.installed, total.estimated, m_space.sdCard.value_or(0),
                               m_space.internal.value_or(0));
            show(0);
        });
    });
}

// Kuyruktan dönünce yama kurulmuş, boş alan değişmiş olabilir.
void SummaryActivity::onResume() {
    ListActivity::onResume();
    if (m_items.empty()) {
        return;
    }
    brls::async([this, closed = closedFlag(), patches = m_patches, space = m_state.services.storageSpace, contents = m_state.services.contentsDir] {
        brls::sync([this, closed, free = space(), onSd = patchesOnSd(contents, patches)] {
            if (closed->load() || m_items.empty() || (free == m_space && onSd == m_patchesOnSd)) {
                return;
            }
            const auto row = focusedRow();
            m_space = free;
            m_patchesOnSd = onSd;
            show(row.value_or(0));
        });
    });
}

std::string SummaryActivity::sizeLine(const core::PlanItem& item) const {
    const auto& game = m_scan->library.games[item.game];
    std::string text = game.bases.empty() ? tr("summary/no_base")
                                          : tr("library/base") + " " + core::formatBytes(item.base.read);
    if (!game.updates.empty()) {
        text += "  ·  " + tr("library/update") + " " + core::formatBytes(item.update.read);
        if (game.updateUncertain) {
            text += " (" + tr("summary/version_unsure") + ")";
        }
    }
    if (!game.dlcs.empty()) {
        text += "  ·  DLC " + core::formatBytes(item.dlc.read);
        if (!m_includeDlc) {
            text += " (" + tr("summary/off") + ")";
        }
    }
    return text;
}

void SummaryActivity::show(std::size_t focus) {
    const auto total = core::planTotal(m_items, m_includeDlc);
    const auto& free = m_toInternal ? m_space.internal : m_space.sdCard;
    const auto count = std::count_if(m_items.begin(), m_items.end(), [](const auto& item) { return !item.removed; });
    const bool any = count > 0;
    setHeader(tr("summary/title"), tr("summary/games", count) + "  ·  " + tr("summary/totals", core::formatBytes(total.read), installedText(total)) +
                                       (any ? "  ·  " + tr("summary/estimate", estimateText(core::estimatedMinutes(
                                                            total.installed, m_state.installRate(m_toInternal).bytesPerSecond)))
                                            : ""));
    if (!any) {
        setChip(tr("summary/nothing"));
    } else if (!free) {
        setChip(tr("summary/space_unknown"), Tone::Warning);
    } else if (const auto missing = missingSpace()) {
        setChip(tr("summary/short", core::formatBytes(missing)), Tone::Warning);
    } else {
        setChip(tr("summary/fits"), Tone::Accent);
    }

    setAction(brls::BUTTON_Y, tr("summary/next"), canContinue());
    setAction(brls::BUTTON_X, tr("library/menu"));

    std::vector<Row> rows;
    m_special = {Special::Target};
    rows.push_back({.icon = icon::kStorage,
                    .title = tr("summary/target", tr(m_toInternal ? "summary/internal" : "summary/sd")),
                    .subtitle = tr("summary/sd") + ": " + freeText(m_space.sdCard) + "  ·  " + tr("summary/internal") + ": " +
                                freeText(m_space.internal),
                    .detail = tr("summary/change"),
                    .tone = Tone::Accent});
    core::SizePair dlc;
    std::size_t withDlc = 0;
    for (const auto& item : m_items) {
        if (!item.removed && !m_scan->library.games[item.game].dlcs.empty()) {
            dlc += item.dlc;
            ++withDlc;
        }
    }
    const bool hasDlc = std::any_of(m_items.begin(), m_items.end(),
                                    [this](const auto& item) { return !m_scan->library.games[item.game].dlcs.empty(); });
    if (hasDlc) {
        m_special.push_back(Special::Dlc);
        rows.push_back({.icon = icon::kExtension,
                        .title = tr(m_includeDlc ? "summary/dlc_on" : "summary/dlc_off"),
                        .subtitle = tr("summary/dlc_detail", withDlc, installedText(dlc)),
                        .detail = tr("summary/change"),
                        .tone = m_includeDlc ? Tone::Accent : Tone::Neutral});
    }
    const auto patches = this->patches();
    if (!patches.chosen.empty()) {
        m_special.push_back(Special::Patches);
        rows.push_back({.icon = icon::kPatch,
                        .title = tr(m_includePatches ? "summary/patches_on" : "summary/patches_off"),
                        .subtitle = tr("summary/patches_detail", patches.chosen.size()),
                        .detail = tr("summary/change"),
                        .tone = m_includePatches ? Tone::Accent : Tone::Neutral});
    }
    if (patches.left) {
        m_special.push_back(Special::PatchesLeft);
        rows.push_back({.icon = icon::kPatch,
                        .title = tr("summary/patches_left", patches.left),
                        .subtitle = tr("summary/patches_left_detail"),
                        .tone = Tone::Warning});
    }
    for (auto& row : rows) {
        row.pinned = true;
    }
    for (const auto& item : m_items) {
        const auto& game = m_scan->library.games[item.game];
        rows.push_back({.icon = item.removed ? icon::kClear : icon::kGame,
                        .title = gameTitle(game),
                        .subtitle = item.removed ? tr("summary/removed") : sizeLine(item),
                        .detail = item.removed ? std::string{} : tr("summary/installed", installedText(item.total(m_includeDlc))),
                        .tone = item.removed          ? Tone::Neutral
                                : game.bases.empty() ? Tone::Warning
                                                     : Tone::Accent});
    }
    setRows(std::move(rows), focus);
}

bool SummaryActivity::canContinue() const {
    return std::any_of(m_items.begin(), m_items.end(), [](const auto& item) { return !item.removed; });
}

// Üst sınırdır: konsolda zaten yüklü olanları yalnız kuyruk denetimi bilir.
// Sığmayan kuyruğu o başlatmaz; boş alan okunamadıysa da yeniden ölçer.
std::uint64_t SummaryActivity::missingSpace() const {
    const auto& free = m_toInternal ? m_space.internal : m_space.sdCard;
    return free ? core::shortfall(core::planTotal(m_items, m_includeDlc).installed, *free) : 0;
}

void SummaryActivity::openQueue() {
    if (!canContinue()) {
        return;
    }
    if (m_state.services.appletMode) {
        return showMessage(tr("install/applet"));
    }
    if (const auto missing = missingSpace()) {
        return confirm(tr("summary/short_confirm", core::formatBytes(missing)), tr("summary/short_continue"),
                       [this, closed = closedFlag()] {
                           if (!closed->load() && canContinue()) {
                               pushQueue();
                           }
                       });
    }
    pushQueue();
}

SummaryActivity::PatchChoice SummaryActivity::patches() const {
    PatchChoice out;
    std::set<std::uint64_t> left;
    for (const auto& patch : m_patches) {
        const bool wanted = std::any_of(m_items.begin(), m_items.end(), [&](const auto& item) {
            return !item.removed && m_scan->library.games[item.game].baseId == core::patchGameId(patch.titleId);
        });
        if (!wanted) {
            continue;
        }
        const auto options = std::count_if(m_patches.begin(), m_patches.end(), [&](const auto& p) { return p.titleId == patch.titleId; });
        if (options > 1 || m_patchesOnSd.contains(patch.titleId)) {
            left.insert(patch.titleId); // hangisi olacağına ve üzerine yazmaya Türkçe yamalar ekranında karar verilir
        } else {
            out.chosen.push_back(patch);
        }
    }
    out.left = left.size();
    return out;
}

void SummaryActivity::pushQueue() {
    std::vector<std::size_t> games;
    for (const auto& item : m_items) {
        if (!item.removed) {
            games.push_back(item.game);
        }
    }
    auto queue = install::buildQueue(m_scan->library, games, m_includeDlc);
    queue.driveId = m_driveId;
    queue.internal = m_toInternal;
    if (m_includePatches) {
        // Kuyrukta oyunun son işidir: base, update ve DLC bittikten sonra kurulur.
        for (const auto& patch : patches().chosen) {
            for (auto& game : queue.games) {
                if (game.baseId == core::patchGameId(patch.titleId)) {
                    install::Job job;
                    job.kind = install::JobKind::Patch;
                    job.path = patch.path;
                    job.titleId = patch.titleId;
                    game.jobs.push_back(std::move(job));
                }
            }
        }
    }
    brls::Application::pushActivity(new QueueActivity(m_state, std::move(queue), false, true));
}

std::string SummaryActivity::rowAction(std::size_t row) const {
    if (m_items.empty()) {
        return {};
    }
    if (row < m_special.size()) {
        return m_special[row] == Special::PatchesLeft ? std::string{} : tr("summary/change");
    }
    const std::size_t i = row - m_special.size();
    return i < m_items.size() ? tr(m_items[i].removed ? "app/restore" : "app/remove") : std::string{};
}

void SummaryActivity::onRow(std::size_t row) {
    if (m_items.empty()) {
        return;
    }
    if (row < m_special.size() && m_special[row] == Special::PatchesLeft) {
        return;
    }
    if (row < m_special.size()) {
        bool& option = m_special[row] == Special::Target ? m_toInternal
                       : m_special[row] == Special::Dlc  ? m_includeDlc
                                                         : m_includePatches;
        option = !option;
    } else if (const std::size_t i = row - m_special.size(); i < m_items.size()) {
        m_items[i].removed = !m_items[i].removed;
    }
    show(row);
}

} // namespace ui
