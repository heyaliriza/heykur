#include "ui/files_activity.hpp"

#include "core/file_name.hpp"
#include "platform/file_ops.hpp"
#include "ui/busy_activity.hpp"
#include "ui/error_text.hpp"
#include "ui/icons.hpp"
#include "ui/text.hpp"

#include <cerrno>
#include <cstring>

namespace ui {
namespace {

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
        if (m_moving) {
            m_moving.reset();
            updateControls();
        } else {
            showMenu();
        }
    });
    addAction(brls::BUTTON_Y, tr("files/edit_on"), [this] {
        if (m_moving) {
            drop();
        } else {
            toggleEditing();
        }
    });
    open({});
}

std::string FilesActivity::fullPath(const std::string& relative) const {
    return relative.empty() ? m_root : core::joinPath(m_root, relative);
}

void FilesActivity::updateControls() {
    const bool editing = m_state.isWritable(m_driveId);
    if (m_moving) {
        setChip(tr("files/moving"), Tone::Accent);
        setAction(brls::BUTTON_X, tr("files/cancel_move"));
        setAction(brls::BUTTON_Y, tr("files/drop_here"));
        return;
    }
    setChip(tr(editing ? "files/editing" : "files/read_only"), editing ? Tone::Warning : Tone::Neutral);
    setAction(brls::BUTTON_X, tr("files/menu"), !m_entries.empty());
    setAction(brls::BUTTON_Y, tr(editing ? "files/edit_off" : "files/edit_on"), m_state.drive(m_driveId) != nullptr);
}

void FilesActivity::onDrivesChanged() {
    if (m_state.switching()) {
        return;
    }
    const auto* drive = m_state.drive(m_driveId);
    if (!drive) {
        cancelRead();
        m_entries.clear();
        m_moving.reset();
        m_needsReload = true;
        setHeader(tr("files/title"), {});
        setRows({Row{.icon = icon::kDisk, .title = tr("app/drive_removed"), .subtitle = tr("app/drive_removed_detail")}});
        updateControls();
        return;
    }
    if (m_needsReload || drive->root != m_root) {
        open(m_folder);
    } else {
        updateControls();
    }
}

void FilesActivity::open(const std::string& folder, const std::string& focusName) {
    cancelRead();
    const auto* drive = m_state.drive(m_driveId);
    if (!drive) {
        onDrivesChanged();
        return;
    }
    m_root = drive->root;
    m_folder = folder;
    m_needsReload = false;
    showLoading(tr("app/loading"));

    auto cancel = std::make_shared<std::atomic<bool>>(false);
    m_readCancel = cancel;
    brls::async([this, path = fullPath(folder), focusName, cancel] {
        auto result = std::make_shared<platform::ReadResult>(platform::readDirectory(path, *cancel));
        // cancel ana thread'de değişir; burada da ana thread'de bakıldığı için
        // iptal edilmemişse ekran hâlâ duruyordur.
        brls::sync([this, focusName, cancel, result] {
            if (!cancel->load()) {
                show(*result, focusName);
            }
        });
    });
}

void FilesActivity::show(const platform::ReadResult& result, const std::string& focusName) {
    m_entries = result.entries;
    const std::string title = m_folder.empty() ? tr("files/title") : core::baseName(m_folder);
    if (result.error) {
        brls::Logger::error("klasör okunamadı: {} errno={}", fullPath(m_folder), result.error);
        m_entries.clear();
        m_needsReload = true;
        setHeader(title, m_folder);
        setRows({Row{.icon = icon::kWarning,
                     .title = tr("files/read_error", result.error, std::strerror(result.error)),
                     .subtitle = tr("files/read_error_detail"),
                     .tone = Tone::Warning}});
        updateControls();
        return;
    }

    const auto sum = core::summarize(m_entries);
    setHeader(title, tr("files/summary", sum.dirs, sum.packages, core::formatBytes(sum.packageBytes)));
    std::vector<Row> rows;
    std::size_t focus = 0;
    rows.reserve(m_entries.size());
    for (const auto& entry : m_entries) {
        if (entry.name == focusName) {
            focus = rows.size();
        }
        const bool package = entry.kind != core::PackageKind::None;
        rows.push_back({.icon = entry.isDir ? icon::kFolder : package ? icon::kGame : icon::kFile,
                        .title = entry.name,
                        .detail = entry.isDir ? std::string{} : core::formatBytes(entry.size),
                        .tone = entry.isDir ? Tone::Accent : Tone::Neutral});
    }
    if (rows.empty()) {
        rows.push_back({.icon = icon::kFolder, .title = tr("files/empty")});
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

std::string FilesActivity::rowAction(std::size_t row) const {
    return row < m_entries.size() && m_entries[row].isDir ? tr("app/open") : std::string{};
}

void FilesActivity::onRow(std::size_t row) {
    if (row < m_entries.size() && m_entries[row].isDir) {
        open(join(m_folder, m_entries[row].name));
    }
}

void FilesActivity::onBack() {
    if (!m_folder.empty() && m_state.drive(m_driveId)) {
        open(parentOf(m_folder), core::baseName(m_folder));
        return;
    }
    cancelRead();
    if (m_state.isWritable(m_driveId)) {
        m_moving.reset();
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
    m_needsReload = true;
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
    const auto row = focusedRow();
    if (!row || *row >= m_entries.size()) {
        return;
    }
    const auto& entry = m_entries[*row];
    const Item item{join(m_folder, entry.name), entry.name, entry.isDir};
    auto* menu = new brls::Dropdown(
        entry.name, {tr("files/rename"), tr("files/move"), tr("files/delete")}, [](int) {}, -1,
        [this, item, closed = closedFlag()](int index) {
            // Menü kapandıktan sonra çalışır.
            brls::sync([this, item, index, closed] {
                if (closed->load() || index < 0) {
                    return;
                }
                withEditing([this, item, index] {
                    if (index == 0) {
                        rename(item);
                    } else if (index == 1) {
                        m_moving = item;
                        updateControls();
                    } else {
                        remove(item);
                    }
                });
            });
        });
    brls::Application::pushActivity(new brls::Activity(menu));
}

void FilesActivity::rename(const Item& item) {
    const auto parts = core::splitPackageName(item.name, item.isDir);
    const std::string hint = parts.extension.empty() ? std::string{} : tr("files/extension_kept", parts.extension);
    m_state.services.askText(
        tr("files/rename"), hint, parts.stem, [this, item, parts, closed = closedFlag()](const std::string& text) {
            if (closed->load()) {
                return;
            }
            const std::string stem = trim(text);
            const std::string name = stem + parts.extension;
            if (name == item.name) {
                return;
            }
            const auto error = stem.empty() ? core::NameError::Empty : core::checkFileName(name);
            if (error != core::NameError::None) {
                showMessage(nameErrorText(error));
                return;
            }
            applyRename(item.path, join(parentOf(item.path), name), tr("files/renaming"), tr("files/renamed"));
        });
}

void FilesActivity::drop() {
    const Item item = *m_moving;
    const std::string target = join(m_folder, item.name);
    if (target == item.path) {
        m_moving.reset();
        updateControls();
        return;
    }
    applyRename(item.path, target, tr("files/move_busy"), tr("files/moved"));
}

void FilesActivity::applyRename(const std::string& from, const std::string& to, const std::string& busyText,
                                const std::string& doneText) {
    if (!m_state.isWritable(m_driveId)) { // arada disk çıkarılmış olabilir
        showMessage(errorText(EROFS));
        return;
    }
    runBusy(
        busyText, false,
        [source = fullPath(from), target = fullPath(to)](const std::atomic<bool>&, const auto&) {
            return platform::renamePath(source, target);
        },
        [this, from, to, doneText](int error) {
            brls::Logger::info("ad/taşı: {} -> {} errno={}", from, to, error);
            if (error) {
                showMessage(errorText(error)); // taşıma sürüyorsa başka klasör seçilebilir
                return;
            }
            m_moving.reset();
            updateControls();
            brls::Application::notify(doneText);
            open(parentOf(to), core::baseName(to));
        });
}

void FilesActivity::remove(const Item& item) {
    const std::string path = fullPath(item.path);
    const auto erase = [this, item, path] {
        if (!m_state.isWritable(m_driveId)) {
            showMessage(errorText(EROFS));
            return;
        }
        runBusy(
            tr("files/deleting"), item.isDir,
            [path, isDir = item.isDir](const std::atomic<bool>& cancel, const auto& report) {
                return platform::removeTree(path, isDir, cancel, [&report](std::uint64_t removed) {
                    if (removed % 10 == 0) {
                        report(tr("files/deleted_count", removed));
                    }
                });
            },
            [this, item](const platform::RemoveResult& result) {
                brls::Logger::info("sil: {} -> {} öğe, errno={}, iptal={}", item.path, result.removed, result.error,
                                   result.cancelled);
                if (result.error) {
                    showMessage(tr("files/delete_error", core::baseName(result.failedPath), errorText(result.error)));
                } else {
                    brls::Application::notify(result.cancelled ? tr("files/delete_stopped", result.removed)
                                                               : tr("files/deleted"));
                }
                open(m_folder);
            });
    };
    runBusy(
        tr("files/measuring"), true,
        [path, isDir = item.isDir](const std::atomic<bool>& cancel, const auto&) {
            return platform::measureTree(path, isDir, cancel);
        },
        [item, erase](const platform::TreeSize& size) {
            if (size.error == ECANCELED) {
                return;
            }
            if (size.error) {
                showMessage(errorText(size.error));
                return;
            }
            const std::string bytes = core::formatBytes(size.bytes);
            confirm(item.isDir ? tr("files/delete_folder", item.name, size.files, bytes)
                               : tr("files/delete_file", item.name, bytes),
                    tr("files/delete"), erase);
        });
}

} // namespace ui
