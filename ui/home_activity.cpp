#include "ui/home_activity.hpp"

#include "platform/directory_reader.hpp"
#include "platform/queue_file.hpp"
#include "ui/busy_activity.hpp"
#include "ui/files_activity.hpp"
#include "ui/installed_activity.hpp"
#include "ui/library_activity.hpp"
#include "ui/lists_activity.hpp"
#include "ui/patches_activity.hpp"
#include "ui/pc_link_activity.hpp"
#include "ui/queue_activity.hpp"
#include "ui/settings_activity.hpp"
#include "ui/text.hpp"

#include <algorithm>

namespace ui {

HomeActivity::HomeActivity(AppState& state) : m_state(state) {
    m_subscription = m_state.changed.subscribe([this] {
        if (getContentView()) {
            refresh();
        }
    });
}

HomeActivity::~HomeActivity() {
    m_closed->store(true);
    m_state.changed.unsubscribe(m_subscription);
}

void HomeActivity::onContentAvailable() {
    const bool applet = m_state.services.appletMode;
    auto theme = brls::Application::getTheme();
    m_chipText->setText(tr(applet ? "home/applet_mode" : "home/full_mode"));
    m_chipText->setTextColor(theme.getColor(applet ? "app/warning" : "app/subtle"));
    m_chip->setBackgroundColor(theme.getColor(applet ? "app/warning_soft" : "app/neutral_soft"));

    // İlk ekranda geri dönülecek yer yok; borealis yine de "Geri" gösterir.
    getContentView()->registerAction({}, brls::BUTTON_B, [](brls::View*) { return true; }, true);

    bindTile(m_card, [this] { chooseDrive(); });
    bindTile(m_lists, [this] {
        openWithDrive([this](const std::string& id) -> brls::Activity* { return new ListsActivity(m_state, id); });
    });
    bindTile(m_games, [this] {
        openWithDrive([this](const std::string& id) -> brls::Activity* { return new LibraryActivity(m_state, id); });
    });
    bindTile(m_files, [this] {
        openWithDrive([this](const std::string& id) -> brls::Activity* { return new FilesActivity(m_state, id); });
    });
    bindTile(m_patches, [this] {
        openWithDrive([this](const std::string& id) -> brls::Activity* { return new PatchesActivity(m_state, id); });
    });
    bindTile(m_pc, [this] { brls::Application::pushActivity(new PcLinkActivity(m_state)); });
    bindTile(m_installed, [this] { brls::Application::pushActivity(new InstalledActivity(m_state)); });
    bindTile(m_settings, [this] { brls::Application::pushActivity(new SettingsActivity(m_state)); });
    bindTile(m_shortcut, [this] { addShortcut(); });
    m_card->updateActionHint(brls::BUTTON_A, tr("app/select"));
    m_shortcut->updateActionHint(brls::BUTTON_A, tr("app/select"));
    refresh();
    brls::sync([this, closed = m_closed] { // ekran açıldıktan sonra
        if (!closed->load()) {
            showCrash();
        }
    });
}

void HomeActivity::bindTile(brls::Box* tile, std::function<void()> action) {
    tile->registerClickAction([action = std::move(action)](brls::View*) {
        action();
        return true;
    });
    tile->updateActionHint(brls::BUTTON_A, tr("app/open"));
    tile->addGestureRecognizer(new brls::TapGestureRecognizer(tile));
}

void HomeActivity::refresh() {
    if (m_state.switching()) {
        return;
    }
    const auto* drive = m_state.drive(m_driveId);
    if (!drive && !m_state.drives().empty()) {
        drive = &m_state.drives().front();
    }
    m_driveId = drive ? drive->id : std::string{};
    m_lists->setAlpha(drive ? 1.0F : 0.45F);
    m_games->setAlpha(drive ? 1.0F : 0.45F);
    m_files->setAlpha(drive ? 1.0F : 0.45F);
    m_patches->setAlpha(drive ? 1.0F : 0.45F);
    ++m_spaceTicket;
    m_track->setVisibility(brls::Visibility::GONE);
    setTextOrHide(m_space, drive ? tr("home/measuring") : std::string{});

    if (!drive) {
        const auto rc = m_state.usbError();
        m_driveTitle->setText(rc ? tr("home/usb_error", rc) : tr("home/no_drive"));
        m_driveDetail->setText(rc ? tr("home/usb_error_detail") : tr("home/no_drive_detail"));
        return;
    }
    m_driveTitle->setText(drive->label.empty() ? tr("home/drive_unnamed") : drive->label);
    std::string detail = drive->fsName + "  ·  " + core::formatBytes(drive->capacity);
    if (m_state.drives().size() > 1) {
        detail += "  ·  " + tr("home/more_drives", m_state.drives().size());
    }
    m_driveDetail->setText(detail);
    measureSpace(*drive);
    offerResume();
}

// Geçen sefer uygulama çöktüyse nedenini gösterir.
void HomeActivity::showCrash() {
    const auto crash = m_state.takeCrash();
    if (!crash) {
        return;
    }
    std::string text = tr("app/crashed");
    if (!crash->package.empty()) {
        text += "\n\n" + tr("app/crashed_package", core::shortName(core::baseName(crash->package), 44));
    }
    std::string code = crash->code; // pencereye sığan kadarı; tamamı dosyada
    std::size_t end = 0;
    for (int i = 0; i < 7 && end != std::string::npos; ++i) {
        end = code.find(' ', end + 1);
    }
    code = code.substr(0, end);
    auto* dialog = new brls::Dialog(text + "\n\n" + tr("app/crashed_code", APP_VERSION, code));
    dialog->setCancelable(false);
    dialog->addButton(tr("app/ok"), [this, closed = m_closed] {
        brls::sync([this, closed] {
            if (!closed->load()) {
                refresh(); // yarım kalan kuyruk şimdi sorulsun
            }
        });
    });
    dialog->open();
}

void HomeActivity::offerResume() {
    if (m_resumeAsked || m_state.services.appletMode) {
        return;
    }
    brls::async([this, closed = m_closed, file = m_state.services.queueFile] {
        brls::sync([this, closed, queue = platform::loadQueue(file)] {
            const auto screens = brls::Application::getActivitiesStack();
            if (closed->load() || m_resumeAsked || !queue || !m_state.drive(queue->driveId) || screens.back() != this) {
                return;
            }
            m_resumeAsked = true;
            const auto left = std::count_if(queue->games.begin(), queue->games.end(), install::isWaiting);
            confirm(tr("queue/ask_resume", left), tr("queue/resume"), [this, closed, queue] {
                if (!closed->load()) {
                    brls::Application::pushActivity(new QueueActivity(m_state, *queue, true));
                }
            });
        });
    });
}

void HomeActivity::measureSpace(const platform::UsbDrive& drive) {
    brls::async([this, root = drive.root, capacity = drive.capacity, ticket = m_spaceTicket, closed = m_closed] {
        const auto free = platform::freeBytes(root);
        brls::sync([this, free, capacity, ticket, closed] {
            if (closed->load() || ticket != m_spaceTicket) {
                return;
            }
            brls::Logger::info("diskte boş alan: {}", free ? core::formatBytes(*free) : "okunamadı");
            if (!free || capacity == 0) {
                m_space->setText(tr("home/free_unknown"));
                return;
            }
            const double used = 1.0 - static_cast<double>(std::min(*free, capacity)) / static_cast<double>(capacity);
            m_used->setWidthPercentage(static_cast<float>(std::max(used * 100.0, 1.0)));
            m_track->setVisibility(brls::Visibility::VISIBLE);
            setTextOrHide(m_space, tr("home/free", core::formatBytes(*free)));
        });
    });
}

void HomeActivity::chooseDrive() {
    const auto& drives = m_state.drives();
    if (drives.size() < 2) {
        return;
    }
    std::vector<std::string> names;
    std::vector<std::string> ids;
    int selected = 0;
    for (const auto& drive : drives) {
        if (drive.id == m_driveId) {
            selected = static_cast<int>(names.size());
        }
        names.push_back((drive.label.empty() ? tr("home/drive_unnamed") : drive.label) + "  ·  " + drive.fsName + "  ·  " +
                        core::formatBytes(drive.capacity));
        ids.push_back(drive.id);
    }
    brls::Application::pushActivity(new brls::Activity(new brls::Dropdown(
        tr("home/choose_drive"), names,
        [this, ids](int index) {
            if (index >= 0) {
                m_driveId = ids.at(static_cast<std::size_t>(index));
                refresh();
            }
        },
        selected)));
}

void HomeActivity::openWithDrive(std::function<brls::Activity*(const std::string&)> make) {
    if (m_driveId.empty()) {
        brls::Application::notify(tr("home/plug_first"));
        return;
    }
    brls::Application::pushActivity(make(m_driveId));
}

void HomeActivity::addShortcut() {
    confirm(tr("home/shortcut_confirm"), tr("home/shortcut_add"), [this] {
        runBusy(
            tr("home/shortcut_busy"), false,
            [install = m_state.services.installShortcut](const std::atomic<bool>&, const auto&) { return install(); },
            [](const shortcut::InstallResult& result) {
                using Status = shortcut::InstallResult::Status;
                brls::Logger::info("kısayol: durum {}, adım {}, 0x{:X}", static_cast<int>(result.status), result.step,
                                   result.rc);
                switch (result.status) {
                case Status::Ok:
                    return showMessage(tr("home/shortcut_ok"));
                case Status::RunningFromShortcut:
                    return showMessage(tr("home/shortcut_running"));
                case Status::MissingResource:
                    return showMessage(tr("home/shortcut_missing"));
                case Status::Rejected:
                    return showMessage(tr("home/shortcut_rejected", result.rc));
                case Status::Failed:
                    return showMessage(tr("home/shortcut_failed", result.step, result.rc));
                }
            });
    });
}

} // namespace ui
