#include "ui/list_save.hpp"

#include "core/listing.hpp"
#include "platform/directory_reader.hpp"
#include "platform/file_ops.hpp"
#include "platform/text_file.hpp"
#include "ui/busy_activity.hpp"
#include "ui/error_text.hpp"
#include "ui/text.hpp"

#include <algorithm>
#include <cerrno>

namespace ui {
namespace {

bool hasFile(const std::string& dir, const std::string& name) {
    const auto lists = platform::findLists(dir);
    return std::any_of(lists.begin(), lists.end(), [&name](const auto& other) { return core::isSameOrInside("/" + other, "/" + name); });
}

void saveToSd(AppState& state, const std::string& name, const std::string& text) {
    const auto write = [path = core::joinPath(state.services.listsDir, name), name, text] {
        if (platform::writeTextFile(path, text)) {
            brls::Application::notify(tr("lists/saved", name));
        } else {
            showMessage(tr("lists/save_failed", name));
        }
    };
    if (hasFile(state.services.listsDir, name)) {
        confirm(tr("lists/replace", name), tr("patches/replace"), write);
    } else {
        write();
    }
}

// Disk yalnız bu dosya yazılırken yazılabilir olur; sonuç ne olursa olsun salt okunura döner.
void writeToUsb(AppState& state, const std::string& driveId, const std::string& name, const std::string& text) {
    using Result = AppState::SwitchResult;
    auto* busy = BusyActivity::open(tr("lists/saving"));
    state.setWritable(true, driveId, [&state, busy, driveId, name, text](Result result, std::uint32_t rc) {
        const auto* drive = state.drive(driveId);
        if (result != Result::Ok || !drive) {
            // setWritable başarısızsa salt okunura kendisi döner.
            const std::string problem = result == Result::WriteProtected ? tr("files/edit_protected")
                                        : result == Result::Error        ? tr("files/edit_error", rc)
                                                                         : tr("files/edit_missing");
            busy->close([problem] { showMessage(problem); });
            return;
        }
        brls::async([&state, busy, driveId, name, text, path = core::joinPath(core::joinPath(drive->root, "lists"), name)] {
            const int error = platform::createTextFile(path, text);
            brls::Logger::info("liste USB'ye yazıldı: {} errno={}", path, error);
            brls::sync([&state, busy, driveId, name, error] {
                state.setWritable(false, driveId, [busy, name, error](Result back, std::uint32_t) {
                    busy->close([name, error, back] {
                        if (error) {
                            showMessage(errorText(error));
                        } else if (back != Result::Ok) {
                            showMessage(tr("files/edit_missing"));
                        } else {
                            brls::Application::notify(tr("lists/saved", name));
                        }
                    });
                });
            });
        });
    });
}

void saveToUsb(AppState& state, const std::string& driveId, const std::string& name, const std::string& text) {
    const auto* drive = state.drive(driveId);
    if (!drive || state.switching()) {
        return showMessage(tr("app/drive_removed"));
    }
    // Uyuyan diskin dönmesi saniyeler sürebilir; ekran donmasın diye arka planda bakılır.
    runBusy(
        tr("app/loading"), false,
        [dir = core::joinPath(drive->root, "lists"), name](const std::atomic<bool>&, const auto&) { return hasFile(dir, name); },
        [&state, driveId, name, text](bool found) {
            if (found) {
                return showMessage(tr("lists/usb_exists", name));
            }
            confirm(tr("lists/usb_confirm", name), tr("lists/usb_write"),
                    [&state, driveId, name, text] { writeToUsb(state, driveId, name, text); });
        });
}

} // namespace

void saveList(AppState& state, const std::string& driveId, const std::string& text) {
    state.services.askText(tr("lists/name"), tr("lists/name_hint"), {}, [&state, driveId, text](const std::string& typed) {
        std::string name = trim(typed);
        if (!name.empty() && !name.ends_with(".txt")) {
            name += ".txt";
        }
        // Noktayla başlayan dosya gizli sayılır, listelerde görünmezdi.
        const auto error = name.empty() ? core::NameError::Empty
                           : name.front() == '.' ? core::NameError::BadCharacter
                                                 : core::checkFileName(name);
        if (error != core::NameError::None) {
            return showMessage(nameErrorText(error));
        }
        auto* menu = new brls::Dropdown(
            tr("lists/where"), {tr("lists/where_usb"), tr("lists/where_sd")}, [](int) {}, -1,
            [&state, driveId, name, text](int index) {
                brls::sync([&state, driveId, name, text, index] { // menü kapandıktan sonra
                    if (index == 0) {
                        saveToUsb(state, driveId, name, text);
                    } else if (index == 1) {
                        saveToSd(state, name, text);
                    }
                });
            });
        brls::Application::pushActivity(new brls::Activity(menu));
    });
}

} // namespace ui
