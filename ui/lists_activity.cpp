#include "ui/lists_activity.hpp"

#include "core/listing.hpp"
#include "platform/queue_file.hpp"
#include "platform/text_file.hpp"
#include "ui/icons.hpp"
#include "ui/match_activity.hpp"
#include "ui/queue_activity.hpp"
#include "ui/text.hpp"

#include <algorithm>
#include <cerrno>
#include <cstring>

namespace ui {
namespace {

constexpr std::size_t kMaxListSize = 1024 * 1024;

std::string problemText(int readError, core::ListError error) {
    if (readError) {
        return readError == EFBIG ? tr("lists/too_big") : tr("lists/read_error", readError, std::strerror(readError));
    }
    switch (error) {
    case core::ListError::NotUtf8:
        return tr("lists/not_utf8");
    case core::ListError::BadJson:
        return tr("lists/bad_json");
    case core::ListError::Empty:
        return tr("lists/no_lines");
    case core::ListError::None:
        break;
    }
    return {};
}

} // namespace

ListsActivity::ListsActivity(AppState& state, std::string driveId) : m_state(state), m_driveId(std::move(driveId)) {
    m_subscription = m_state.changed.subscribe([this] {
        brls::sync([this, closed = closedFlag()] {
            if (!closed->load() && m_drivePresent != (m_state.drive(m_driveId) != nullptr)) {
                load();
            }
        });
    });
}

ListsActivity::~ListsActivity() {
    m_state.changed.unsubscribe(m_subscription);
}

void ListsActivity::onReady() {
    setHeader(tr("lists/title"), {});
    addAction(brls::BUTTON_X, tr("library/menu"), [this] { showMenu(); });
    addAction(brls::BUTTON_Y, tr("lists/open_selected"), [this] { openSelected(); });
    addAction(brls::BUTTON_RB, tr("app/select"), [this] { toggle(); });
    enableSearch(m_state.services.askText, true);
    load();
}

void ListsActivity::showMenu() {
    std::vector<MenuItem> items;
    if (!m_items.empty()) {
        items.push_back({tr("app/search_menu"), [this] { search(); }});
    }
    if (m_items.size() > 1) {
        items.push_back({tr(m_selected.empty() ? "library/select_all" : "library/select_none"), [this] { toggleAll(); }});
    }
    items.push_back({tr("lists/refresh"), [this] { load(); }});
    openMenu(tr("library/menu"), std::move(items));
}

// Aramada yalnız görünenler; okunamayan liste seçilmez.
void ListsActivity::toggleAll() {
    if (m_selected.empty()) {
        for (const std::size_t row : visibleRows()) {
            const auto index = itemAt(row);
            if (index && problemText(m_items[*index].readError, m_items[*index].list.error).empty()) {
                m_selected.insert(*index);
            }
        }
    } else {
        m_selected.clear();
    }
    for (std::size_t i = 0; i < m_items.size(); ++i) {
        updateRow(i + (m_queue ? 1 : 0), itemRow(i));
    }
    updateControls();
}

void ListsActivity::updateControls() {
    const std::size_t count = m_selected.size();
    setChip(count ? tr("library/selected_count", count) : std::string{}, Tone::Accent);
    setAction(brls::BUTTON_Y, tr("lists/open_selected"), count > 0);
    setAction(brls::BUTTON_RB, tr("app/select"), m_items.size() > 1);
}

std::optional<std::size_t> ListsActivity::itemAt(std::size_t row) const {
    const std::size_t first = m_queue ? 1 : 0;
    return row >= first && row - first < m_items.size() ? std::optional(row - first) : std::nullopt;
}

Row ListsActivity::itemRow(std::size_t index) const {
    const Item& item = m_items[index];
    const bool selected = m_selected.contains(index);
    const std::string where = tr(item.onUsb ? "lists/on_usb" : "lists/on_sd");
    const std::string problem = problemText(item.readError, item.list.error);
    return {.icon = selected ? icon::kCheck : problem.empty() ? icon::kList : icon::kWarning,
            .title = item.name,
            .subtitle = problem.empty() ? where : where + "  ·  " + problem,
            .detail = problem.empty() ? (selected ? tr("library/selected") + "  ·  " : std::string{}) + tr("lists/lines", item.list.lines.size())
                                      : std::string{},
            .tone = problem.empty() ? Tone::Accent : Tone::Warning};
}

void ListsActivity::toggle() {
    const auto row = focusedRow();
    const auto index = row ? itemAt(*row) : std::nullopt;
    if (!index || m_items.size() < 2) {
        return;
    }
    if (const auto problem = problemText(m_items[*index].readError, m_items[*index].list.error); !problem.empty()) {
        return showMessage(m_items[*index].name + "\n\n" + problem);
    }
    if (m_selected.erase(*index) == 0) {
        m_selected.insert(*index);
    }
    updateRow(*row, itemRow(*index));
    updateControls();
}

void ListsActivity::openSelected() {
    if (!m_selected.empty()) {
        openLists({m_selected.begin(), m_selected.end()});
    }
}

// İki listede de olan satır bir kez aranır.
void ListsActivity::openLists(const std::vector<std::size_t>& items) {
    if (!m_state.drive(m_driveId)) {
        brls::Application::notify(tr("home/plug_first"));
        return;
    }
    std::vector<core::ListLine> lines;
    std::set<std::string> seen;
    for (const std::size_t index : items) {
        for (const auto& line : m_items[index].list.lines) {
            if (items.size() == 1 || seen.insert(line.text).second) {
                lines.push_back(line);
            }
        }
    }
    const std::string name = items.size() == 1 ? m_items[items.front()].name : tr("lists/together", items.size());
    brls::Application::pushActivity(new MatchActivity(m_state, m_driveId, name, std::move(lines)));
}

void ListsActivity::load() {
    const auto* drive = m_state.drive(m_driveId);
    m_drivePresent = drive != nullptr;
    m_items.clear();
    m_selected.clear();
    m_queue.reset();
    m_loaded = false;
    updateControls();
    showLoading(tr("app/loading"));
    brls::async([this, ticket = ++m_ticket, closed = closedFlag(), sd = m_state.services.listsDir,
                 queueFile = m_state.services.queueFile,
                 usb = drive ? core::joinPath(drive->root, "lists") : std::string{}] {
        auto items = std::make_shared<std::vector<Item>>();
        for (const auto& dir : {sd, usb}) {
            if (dir.empty()) {
                continue;
            }
            for (const auto& name : platform::findLists(dir)) {
                Item item{.name = name, .onUsb = dir == usb, .readError = 0, .list = {}};
                const auto file = platform::readTextFile(core::joinPath(dir, name), kMaxListSize);
                item.readError = file.error;
                if (!file.error) {
                    item.list = core::parseList(file.text, *core::listFormatFromName(name));
                }
                items->push_back(std::move(item));
            }
        }
        brls::sync([this, ticket, closed, items, queue = platform::loadQueue(queueFile)] {
            if (!closed->load() && ticket == m_ticket) {
                m_queue = queue;
                show(std::move(*items));
            }
        });
    });
}

void ListsActivity::show(std::vector<Item> items) {
    m_items = std::move(items);
    m_loaded = true;
    std::vector<Row> rows;
    if (m_queue) {
        const auto left = std::count_if(m_queue->games.begin(), m_queue->games.end(), install::isWaiting);
        rows.push_back({.icon = icon::kUpdate, .title = tr("lists/resume"), .subtitle = tr("queue/left", left), .tone = Tone::Accent, .pinned = true});
    }
    for (std::size_t i = 0; i < m_items.size(); ++i) {
        rows.push_back(itemRow(i));
    }
    setHeader(tr("lists/title"), m_items.empty() ? std::string{} : tr("lists/pick"));
    if (m_items.empty()) {
        rows.push_back({.icon = icon::kList, .title = tr("lists/none"), .subtitle = tr("lists/none_detail")});
        rows.push_back({.icon = icon::kFolder, .title = "sdmc:/switch/toplu-yukleyici/lists/", .subtitle = tr("lists/on_sd")});
        rows.push_back({.icon = icon::kFolder, .title = "/lists/", .subtitle = tr("lists/on_usb")});
    }
    setRows(std::move(rows));
    updateControls();
}

void ListsActivity::resume() {
    if (m_state.services.appletMode) {
        return showMessage(tr("install/applet"));
    }
    brls::Application::pushActivity(new QueueActivity(m_state, *m_queue, true));
}

// Kuyruk ekranından dönünce kayıt bitmiş ya da değişmiş olabilir.
void ListsActivity::onResume() {
    ListActivity::onResume();
    brls::async([this, closed = closedFlag(), file = m_state.services.queueFile] {
        const auto queue = platform::loadQueue(file);
        const std::size_t waiting = queue ? install::countJobs(*queue).waiting : 0;
        brls::sync([this, closed, waiting] {
            if (!closed->load() && m_loaded && waiting != (m_queue ? install::countJobs(*m_queue).waiting : 0)) {
                load();
            }
        });
    });
}

std::string ListsActivity::rowAction(std::size_t row) const {
    if (m_queue && row == 0) {
        return tr("app/open"); // satırın adı zaten "devam et"; uzunu alt çubuğa sığmıyor
    }
    const auto index = itemAt(row);
    if (!index) {
        return {};
    }
    return tr(problemText(m_items[*index].readError, m_items[*index].list.error).empty() ? "app/open" : "app/details");
}

void ListsActivity::onRow(std::size_t row) {
    if (m_queue && row == 0) {
        return resume();
    }
    const auto index = itemAt(row);
    if (!index) {
        return;
    }
    const Item& item = m_items[*index];
    if (const auto problem = problemText(item.readError, item.list.error); !problem.empty()) {
        showMessage(item.name + "\n\n" + problem);
        return;
    }
    openLists({*index});
}

} // namespace ui
