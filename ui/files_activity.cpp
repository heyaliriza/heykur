#include "ui/files_activity.hpp"

#include "core/file_name.hpp"
#include "core/game_view.hpp"
#include "ui/busy_activity.hpp"
#include "ui/error_text.hpp"
#include "ui/icons.hpp"
#include "ui/text.hpp"

#include <algorithm>
#include <cerrno>
#include <cstring>

namespace ui {
namespace {

constexpr std::size_t kMaxResults = 1000;

std::string join(const std::string& folder, const std::string& name) {
    return folder.empty() ? name : core::joinPath(folder, name);
}

std::string parentOf(const std::string& folder) {
    const auto slash = folder.rfind('/');
    return slash == std::string::npos ? std::string{} : folder.substr(0, slash);
}

} // namespace

FilesActivity::FilesActivity(AppState& state, std::string driveId) : m_state(state), m_driveId(std::move(driveId)) {
    m_subscription = m_state.changed.subscribe([this] {
        // Bildirim sırasında ekran değiştirilmez.
        brls::sync([this, closed = closedFlag()] {
            if (!closed->load()) {
                onDrivesChanged();
            }
        });
    });
}

FilesActivity::~FilesActivity() {
    m_state.changed.unsubscribe(m_subscription);
    cancelRead();
}

void FilesActivity::onReady() {
    addAction(brls::BUTTON_X, tr("files/menu"), [this] {
        if (m_moving.empty()) {
            showMenu();
        } else {
            m_moving.clear();
            refreshSelection();
        }
    });
    addAction(brls::BUTTON_Y, tr("files/edit_on"), [this] {
        if (m_moving.empty()) {
            toggleEditing();
        } else {
            drop();
        }
    });
    addAction(brls::BUTTON_RB, tr("app/select"), [this] {
        if (const auto row = focusedRow()) {
            toggle(*row);
        }
    });
    addAction(brls::BUTTON_BACK, tr("library/search"), [this] { askSearch(); }, true);
    open({});
}

std::string FilesActivity::fullPath(const std::string& relative) const {
    return relative.empty() ? m_root : core::joinPath(m_root, relative);
}

void FilesActivity::updateControls() {
    const bool editing = m_state.isWritable(m_driveId);
    const bool present = m_state.drive(m_driveId) != nullptr;
    setAction(brls::BUTTON_BACK, tr("library/search"), present);
    setAction(brls::BUTTON_RB, tr("app/select"), m_moving.empty() && !m_items.empty());
    if (!m_moving.empty()) {
        setChip(m_moving.size() == 1 ? tr("files/moving") : tr("files/moving_count", m_moving.size()), Tone::Accent);
        setAction(brls::BUTTON_X, tr("files/cancel_move"));
        setAction(brls::BUTTON_Y, tr("files/drop_here"), m_search.empty()); // aramada "burası" belirsizdir
        return;
    }
    std::uint64_t bytes = 0;
    std::size_t folders = 0;
    for (const auto& item : m_items) {
        if (m_selected.contains(item.path)) {
            bytes += item.entry.size;
            folders += item.entry.isDir ? 1 : 0;
        }
    }
    if (m_selected.empty()) {
        setChip(tr(editing ? "files/editing" : "files/read_only"), editing ? Tone::Warning : Tone::Neutral);
    } else {
        // Klasörün içi silmeden önce sayılır; burada yalnız dosyaların boyutu bellidir.
        std::string text = tr("library/selected_count", m_selected.size());
        if (folders) {
            text += "  ·  " + tr("files/folders", folders);
        }
        if (folders < m_selected.size()) {
            text += "  ·  " + core::formatBytes(bytes);
        }
        setChip(text, editing ? Tone::Warning : Tone::Accent);
    }
    setAction(brls::BUTTON_X, tr("files/menu"), !m_items.empty());
    setAction(brls::BUTTON_Y, tr(editing ? "files/edit_off" : "files/edit_on"), present);
}

void FilesActivity::onDrivesChanged() {
    if (m_state.switching()) {
        return;
    }
    const auto* drive = m_state.drive(m_driveId);
    if (!drive) {
        cancelRead();
        m_items.clear();
        m_selected.clear();
        m_moving.clear();
        m_needsReload = true;
        setHeader(tr("files/title"), {});
        setMessage({.icon = icon::kDisk, .title = tr("app/drive_removed"), .subtitle = tr("app/drive_removed_detail")});
        updateControls();
        return;
    }
    if (m_needsReload || drive->root != m_root) {
        reload();
    } else {
        updateControls();
    }
}

void FilesActivity::open(const std::string& folder, const std::string& focusPath) {
    m_folder = folder;
    m_search.clear();
    m_selected.clear();
    reload(focusPath);
}

void FilesActivity::reload(const std::string& focusPath) {
    cancelRead();
    const auto* drive = m_state.drive(m_driveId);
    if (!drive) {
        onDrivesChanged();
        return;
    }
    m_root = drive->root;
    m_needsReload = false;
    showLoading(tr(m_search.empty() ? "app/loading" : "files/searching"));

    auto cancel = std::make_shared<std::atomic<bool>>(false);
    m_readCancel = cancel;
    brls::async([this, root = m_root, folder = m_folder, search = m_search, focusPath, cancel] {
        // cancel ana thread'de değişir; sonuçlara da ana thread'de bakıldığı için
        // iptal edilmemişse ekran hâlâ duruyordur.
        auto result = std::make_shared<platform::FindResult>();
        if (search.empty()) {
            auto listing = platform::readDirectory(folder.empty() ? root : core::joinPath(root, folder), *cancel);
            result->error = listing.error;
            for (auto& entry : listing.entries) {
                std::string path = join(folder, entry.name);
                result->files.push_back({std::move(path), std::move(entry)});
            }
        } else {
            *result = platform::findFiles(
                root, folder, [&search](const std::string& name) { return core::matchesSearch(name, search); }, kMaxResults, *cancel,
                [this, cancel](std::size_t folders, std::size_t found) {
                    if (folders % 20 == 0) {
                        brls::sync([this, cancel, folders, found] {
                            if (!cancel->load()) {
                                setLoadingDetail(tr("files/search_progress", folders, found));
                            }
                        });
                    }
                });
        }
        brls::sync([this, focusPath, cancel, result] {
            if (!cancel->load()) {
                show(std::move(*result), focusPath);
            }
        });
    });
}

Row FilesActivity::itemRow(const Item& item) const {
    const auto& entry = item.entry;
    const bool selected = m_selected.contains(item.path);
    const bool package = entry.kind != core::PackageKind::None;
    const std::string folder = parentOf(item.path);
    return {.icon = selected ? icon::kCheck : entry.isDir ? icon::kFolder : package ? icon::kGame : icon::kFile,
            .title = entry.name,
            .subtitle = m_search.empty() ? std::string{} : folder.empty() ? tr("files/in_root") : folder,
            .detail = entry.isDir ? (selected ? tr("library/selected") : std::string{})
                                  : (selected ? tr("library/selected") + "  ·  " : std::string{}) + core::formatBytes(entry.size),
            .tone = selected ? Tone::Warning : entry.isDir ? Tone::Accent : Tone::Neutral};
}

void FilesActivity::show(platform::FindResult result, const std::string& focusPath) {
    m_items = std::move(result.files);
    const std::string folderName = m_folder.empty() ? tr("files/title") : core::baseName(m_folder);
    if (result.error) {
        brls::Logger::error("klasör okunamadı: {} errno={}", fullPath(m_folder), result.error);
        m_items.clear();
        m_selected.clear();
        m_needsReload = true;
        setHeader(folderName, m_folder);
        setMessage({.icon = icon::kWarning,
                    .title = tr("files/read_error", result.error, std::strerror(result.error)),
                    .subtitle = tr("files/read_error_detail"),
                    .tone = Tone::Warning});
        updateControls();
        return;
    }

    std::vector<core::Entry> entries;
    std::set<std::string> kept;
    std::vector<Row> rows;
    std::size_t focus = 0;
    for (const auto& item : m_items) {
        if (item.path == focusPath) {
            focus = rows.size();
        }
        if (m_selected.contains(item.path)) {
            kept.insert(item.path);
        }
        entries.push_back(item.entry);
        rows.push_back(itemRow(item));
    }
    m_selected = std::move(kept);

    const auto sum = core::summarize(entries);
    if (m_search.empty()) {
        setHeader(folderName, tr("files/summary", sum.dirs, sum.packages, core::formatBytes(sum.packageBytes)));
    } else {
        std::string text = result.more ? tr("files/first_results", rows.size()) : tr("app/results", rows.size());
        text += "  ·  " + (m_folder.empty() ? tr("files/whole_disk") : tr("files/inside", folderName));
        if (result.failedFolders) {
            text += "  ·  " + tr("library/failed_folders", result.failedFolders);
        }
        setHeader(tr("library/searching", m_search), text);
    }
    if (rows.empty()) {
        rows.push_back(m_search.empty() ? Row{.icon = icon::kFolder, .title = tr("files/empty")}
                                        : Row{.icon = icon::kHelp, .title = tr("files/no_match"), .subtitle = tr("files/no_match_detail")});
    }
    setRows(std::move(rows), focus);
    updateControls();
}

void FilesActivity::cancelRead() {
    if (m_readCancel) {
        m_readCancel->store(true);
        m_readCancel.reset();
    }
}

void FilesActivity::askSearch() {
    if (!m_state.drive(m_driveId)) {
        return;
    }
    m_state.services.askText(tr("files/search_title"), tr(m_folder.empty() ? "files/search_hint" : "files/search_hint_inside"), m_search,
                             [this, closed = closedFlag()](const std::string& typed) {
                                 const std::string search = trim(typed);
                                 if (closed->load() || (search.empty() && m_search.empty())) {
                                     return;
                                 }
                                 m_search = search;
                                 m_selected.clear();
                                 reload();
                             });
}

std::string FilesActivity::rowAction(std::size_t row) const {
    if (row >= m_items.size()) {
        return {};
    }
    const bool folder = m_items[row].entry.isDir;
    if (folder && m_selected.empty()) {
        return tr("app/open");
    }
    if (!m_moving.empty()) {
        return {};
    }
    return tr(m_selected.contains(m_items[row].path) ? "app/remove" : "app/select");
}

void FilesActivity::onRow(std::size_t row) {
    if (row >= m_items.size()) {
        return;
    }
    if (m_items[row].entry.isDir && m_selected.empty()) {
        open(m_items[row].path);
    } else {
        toggle(row);
    }
}

void FilesActivity::toggle(std::size_t row) {
    if (row >= m_items.size() || !m_moving.empty()) {
        return;
    }
    const std::string& path = m_items[row].path;
    const bool wasEmpty = m_selected.empty();
    if (m_selected.erase(path) == 0) {
        m_selected.insert(path);
    }
    if (wasEmpty != m_selected.empty()) {
        refreshSelection(); // klasörlerde A'nın işi değişti
    } else {
        updateRow(row, itemRow(m_items[row]));
        updateControls();
    }
}

void FilesActivity::selectAll(bool selected) {
    m_selected.clear();
    for (const auto& item : m_items) {
        if (selected) {
            m_selected.insert(item.path);
        }
    }
    refreshSelection();
}

void FilesActivity::refreshSelection() {
    for (std::size_t i = 0; i < m_items.size(); ++i) {
        updateRow(i, itemRow(m_items[i]));
    }
    updateControls();
}

FilesActivity::Items FilesActivity::targets() const {
    Items out;
    if (m_selected.empty()) {
        if (const auto row = focusedRow(); row && *row < m_items.size()) {
            out.push_back(m_items[*row]);
        }
        return out;
    }
    // Aramada bir klasör ile içindeki dosya birlikte seçilebilir; içindeki zaten onunla gider.
    const core::PathSet selected({m_selected.begin(), m_selected.end()});
    std::copy_if(m_items.begin(), m_items.end(), std::back_inserter(out),
                 [&](const Item& item) { return m_selected.contains(item.path) && !selected.coversParent(item.path); });
    return out;
}

std::vector<platform::Target> FilesActivity::fullTargets(const Items& items) const {
    std::vector<platform::Target> out;
    for (const auto& item : items) {
        out.push_back({fullPath(item.path), item.entry.isDir});
    }
    return out;
}

std::string FilesActivity::pathAfter(const Items& removed) const {
    std::vector<std::string> paths;
    for (const auto& item : removed) {
        paths.push_back(item.path);
    }
    const core::PathSet gone(paths);
    std::string before;
    bool passed = false;
    for (const auto& item : m_items) {
        if (gone.covers(item.path)) {
            passed = true;
        } else if (passed) {
            return item.path;
        } else {
            before = item.path;
        }
    }
    return before;
}

void FilesActivity::onBack() {
    if (!m_selected.empty()) {
        selectAll(false);
        return;
    }
    if (m_state.drive(m_driveId) && !m_search.empty()) {
        open(m_folder);
        return;
    }
    if (!m_folder.empty() && m_state.drive(m_driveId)) {
        open(parentOf(m_folder), std::string(m_folder));
        return;
    }
    cancelRead();
    if (m_state.isWritable(m_driveId)) {
        m_moving.clear();
        switchEditing(false, [this] {
            cancelRead();
            leave();
        });
    } else {
        leave();
    }
}

void FilesActivity::toggleEditing() {
    if (m_state.isWritable(m_driveId)) {
        switchEditing(false, {});
    } else {
        withEditing([this] { brls::Application::notify(tr("files/edit_opened")); });
    }
}

void FilesActivity::withEditing(std::function<void()> action) {
    if (m_state.isWritable(m_driveId)) {
        action();
        return;
    }
    confirm(tr("files/edit_confirm"), tr("files/edit_confirm_yes"),
            [this, action = std::move(action)] { switchEditing(true, action); });
}

void FilesActivity::switchEditing(bool writable, std::function<void()> then) {
    cancelRead(); // disk ayrılırken okuma sürmesin
    m_needsReload = m_needsReload || m_search.empty(); // arama sonucu kipten etkilenmez, uzun sürebilir
    auto* busy = BusyActivity::open(tr(writable ? "files/edit_opening" : "files/edit_closing"));
    m_state.setWritable(writable, m_driveId, [this, busy, writable, then](AppState::SwitchResult result, std::uint32_t rc) {
        busy->close([this, result, rc, writable, then] {
            using Result = AppState::SwitchResult;
            onDrivesChanged();
            if (result == Result::Ok || !writable) {
                if (then) {
                    then();
                }
            }
            if (result == Result::WriteProtected) {
                showMessage(tr("files/edit_protected"));
            } else if (result == Result::DriveMissing) {
                showMessage(tr("files/edit_missing"));
            } else if (result == Result::Error) {
                showMessage(tr("files/edit_error", rc));
            }
        });
    });
}

void FilesActivity::showMenu() {
    const Items items = targets();
    std::vector<MenuItem> menu;
    if (items.size() == 1) {
        menu.push_back({tr("files/rename"), [this, items] { withEditing([this, items] { rename(items.front()); }); }});
    }
    if (!items.empty()) {
        const auto label = [&items](const char* key) {
            return items.size() == 1 ? tr(key) : tr("files/with_count", tr(key), items.size());
        };
        menu.push_back({label("files/move"), [this, items] {
                            withEditing([this, items] {
                                m_moving = items;
                                selectAll(false);
                            });
                        }});
        menu.push_back({label("files/delete"), [this, items] { withEditing([this, items] { remove(items); }); }});
    }
    if (m_selected.size() < m_items.size()) {
        menu.push_back({tr("library/select_all"), [this] { selectAll(true); }});
    }
    if (!m_selected.empty()) {
        menu.push_back({tr("library/select_none"), [this] { selectAll(false); }});
    }
    menu.push_back({tr("app/search_menu"), [this] { askSearch(); }});
    openMenu(items.size() == 1 ? items.front().entry.name
             : items.empty()   ? tr("files/menu")
                               : tr("library/selected_count", items.size()),
             std::move(menu));
}

void FilesActivity::rename(const Item& item) {
    const auto parts = core::splitPackageName(item.entry.name, item.entry.isDir);
    const std::string hint = parts.extension.empty() ? std::string{} : tr("files/extension_kept", parts.extension);
    m_state.services.askText(
        tr("files/rename"), hint, parts.stem, [this, item, parts, closed = closedFlag()](const std::string& text) {
            if (closed->load()) {
                return;
            }
            const std::string stem = trim(text);
            const std::string name = stem + parts.extension;
            if (name == item.entry.name) {
                return;
            }
            const auto error = stem.empty() ? core::NameError::Empty : core::checkFileName(name);
            if (error != core::NameError::None) {
                showMessage(nameErrorText(error));
                return;
            }
            if (!m_state.isWritable(m_driveId)) { // arada disk çıkarılmış olabilir
                showMessage(errorText(EROFS));
                return;
            }
            const std::string target = join(parentOf(item.path), name);
            runBusy(
                tr("files/renaming"), false,
                [from = fullPath(item.path), to = fullPath(target)](const std::atomic<bool>&, const auto&) {
                    return platform::renamePath(from, to);
                },
                [this, item, target](int rc) {
                    brls::Logger::info("adlandır: {} -> {} errno={}", item.path, target, rc);
                    if (rc) {
                        showMessage(errorText(rc));
                        return;
                    }
                    brls::Application::notify(tr("files/renamed"));
                    open(parentOf(target), target);
                });
        });
}

void FilesActivity::drop() {
    if (!m_search.empty()) {
        return;
    }
    std::vector<std::string> paths;
    Items items;
    for (const auto& item : m_moving) {
        paths.push_back(item.path);
        if (join(m_folder, item.entry.name) != item.path) { // zaten buradaysa yapacak iş yok
            items.push_back(item);
        }
    }
    if (core::PathSet(paths).covers(m_folder)) {
        showMessage(errorText(EINVAL));
        return;
    }
    if (items.empty()) {
        m_moving.clear();
        refreshSelection();
        return;
    }
    if (!m_state.isWritable(m_driveId)) {
        showMessage(errorText(EROFS));
        return;
    }
    struct Outcome {
        Items left; // taşınamayanlar ve durdurulunca sırası gelmeyenler
        std::vector<std::string> failed;
        std::string firstMoved;
        std::size_t moved = 0;
    };
    runBusy(
        tr("files/move_busy"), items.size() > 1,
        [items, folder = m_folder, sources = fullTargets(items), to = fullPath(m_folder)](const std::atomic<bool>& cancel, const auto& report) {
            Outcome out;
            for (std::size_t i = 0; i < items.size(); ++i) {
                if (cancel.load()) {
                    out.left.push_back(items[i]);
                    continue;
                }
                const auto& name = items[i].entry.name;
                if (items.size() > 1) {
                    report(name, static_cast<float>(i) / static_cast<float>(items.size()));
                }
                const int error = platform::renamePath(sources[i].path, core::joinPath(to, name));
                brls::Logger::info("taşı: {} -> {} errno={}", items[i].path, folder, error);
                if (error) {
                    out.left.push_back(items[i]);
                    out.failed.push_back(tr("files/failed_item", core::shortName(name, kNameInDialog), errorText(error)));
                } else if (out.moved++ == 0) {
                    out.firstMoved = join(folder, name);
                }
            }
            return out;
        },
        [this, single = items.size() == 1](const Outcome& out) {
            m_moving = out.left; // kalanlar için başka klasör seçilebilir
            updateControls();
            if (!out.failed.empty()) {
                showMessage((single ? tr("files/move_failed") : tr("files/move_failed_some", out.moved)) + "\n\n" + shortList(out.failed, 3));
            } else {
                brls::Application::notify(single ? tr("files/moved") : tr("files/moved_count", out.moved));
            }
            if (out.moved) {
                open(m_folder, out.firstMoved);
            }
        });
}

// Önce sayar, sonra sorar: onayda silinecek dosya sayısı ve boyut görünür.
void FilesActivity::remove(const Items& items) {
    runBusy(
        tr("files/measuring"), true,
        [targets = fullTargets(items)](const std::atomic<bool>& cancel, const auto&) { return platform::measureAll(targets, cancel); },
        [this, items, closed = closedFlag()](const platform::TreeSize& size) {
            if (size.error == ECANCELED) {
                return;
            }
            if (size.error) {
                showMessage(errorText(size.error));
                return;
            }
            const std::string bytes = core::formatBytes(size.bytes);
            const auto& first = items.front();
            std::string question;
            if (items.size() > 1) {
                std::vector<std::string> names;
                for (const auto& item : items) {
                    names.push_back(core::shortName(item.entry.name, kNameInDialog) + (item.entry.isDir ? "/" : ""));
                }
                question = tr("files/delete_many", items.size(), shortList(names), size.files, bytes);
            } else {
                question = first.entry.isDir ? tr("files/delete_folder", first.entry.name, size.files, bytes)
                                             : tr("files/delete_file", first.entry.name, bytes);
            }
            confirm(question, tr("files/delete"), [this, items, closed] {
                if (!closed->load()) {
                    erase(items);
                }
            });
        });
}

void FilesActivity::erase(const Items& items) {
    if (!m_state.isWritable(m_driveId)) {
        showMessage(errorText(EROFS));
        return;
    }
    const bool single = items.size() == 1;
    runBusy(
        tr("files/deleting"), !single || items.front().entry.isDir,
        [targets = fullTargets(items)](const std::atomic<bool>& cancel, const auto& report) {
            return platform::removeAll(targets, cancel, [&](std::size_t target, std::uint64_t removed) {
                const float part = static_cast<float>(target) / static_cast<float>(targets.size());
                report(tr("files/deleted_count", removed), targets.size() > 1 ? part : -1.0F);
            });
        },
        [this, items, single, focus = pathAfter(items)](const platform::RemoveAllResult& result) {
            brls::Logger::info("sil: {} seçim, {} tamam, {} öğe, {} hata, iptal={}", items.size(), result.done, result.removed,
                               result.failed.size(), result.cancelled);
            for (const auto& item : items) {
                brls::Logger::info("  silinecekti: {}", item.path);
            }
            if (!result.failed.empty()) {
                std::vector<std::string> lines;
                for (const auto& [path, error] : result.failed) {
                    brls::Logger::warning("  silinemedi: {} errno={}", path, error);
                    lines.push_back(tr("files/failed_item", core::shortName(core::baseName(path), kNameInDialog), errorText(error)));
                }
                showMessage((single ? tr("files/delete_failed") : tr("files/delete_failed_some", result.done, items.size())) + "\n\n" +
                            shortList(lines, 3));
            } else if (result.cancelled) {
                brls::Application::notify(tr("files/delete_stopped", result.removed));
            } else {
                brls::Application::notify(single ? tr("files/deleted") : tr("files/deleted_items", result.done));
            }
            reload(focus);
        });
}

} // namespace ui
