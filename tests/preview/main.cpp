// Aynı ekranları bilgisayarda sahte diskle açar, tuşlara kendisi basar, ekran
// görüntüsü alır ve diskteki sonucu denetler (scripts/preview.sh).
// USB ve konsol servisleri burada yoktur.
#include "install/installer.hpp"
#include "platform/package_reader.hpp"
#include "platform/queue_file.hpp"
#include "tests/fake_ncz.hpp"
#include "tests/fake_pc.hpp"
#include "ui/app_state.hpp"
#include "ui/scan_activity.hpp"
#include "ui/frame.hpp"
#include "ui/home_activity.hpp"
#include "ui/text.hpp"
#include "ui/theme.hpp"

#include <borealis.hpp>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <optional>
#include <set>

namespace fs = std::filesystem;
using namespace std::chrono_literals;

namespace {

const fs::path kDisk = "/tmp/disk";

struct Step {
    std::chrono::milliseconds wait;
    std::function<void()> run;
    bool settled = false; // geçiş animasyonu bitmeden başlamaz
    bool dialog = false;  // onay penceresini en çok 1,5 sn daha bekler
    std::function<bool()> until = {}; // olana dek en çok 6 sn daha bekler
};

brls::View* findHints(brls::View* view) {
    if (dynamic_cast<brls::Hints*>(view)) return view;
    if (auto* box = dynamic_cast<brls::Box*>(view)) {
        for (auto* child : box->getChildren()) {
            if (auto* found = findHints(child)) return found;
        }
    }
    return nullptr;
}

// Alt çubukta tuş yazılarıyla hafıza durumu arasında kalan yer; yazılar kesiliyorsa 0'dır.
// Pencerelerde alt çubuk yoktur.
std::optional<float> footerGap() {
    auto* frame = dynamic_cast<brls::AppletFrame*>(brls::Application::getActivitiesStack().back()->getContentView());
    if (!frame || frame->getFooter()->getVisibility() != brls::Visibility::VISIBLE) return std::nullopt;
    auto* hints = findHints(frame->getFooter());
    auto* left = hints->getParent()->getChildren().at(1);
    return hints->getX() - left->getX() - left->getWidth();
}
// Konsoldaki çizici (dk_renderer.cpp) her karenin komutlarını sabit boyda alana yazar; taşarsa
// uygulama kapanır. Bir çağrının kapladığı yer oradaki komutlardan üstten hesaplanır.
struct FrameCost {
    std::size_t now = 0, most = 0;
    NVGparams real{};
} g_cost;
constexpr std::size_t kUniforms = 184 + 16 + 24 + 12; // pushConstants, bindUniformBuffer, bindTextures
constexpr std::size_t kDraw = 40, kBlend = 40, kDepth = 72;

void countFrames(NVGcontext* vg) {
    NVGparams* params = nvgInternalParams(vg);
    g_cost.real = *params;
    params->renderFill = [](void* p, NVGpaint* paint, NVGcompositeOperationState op, NVGscissor* sc, float fringe, const float* bounds, const NVGpath* paths, int n) {
        const auto count = static_cast<std::size_t>(n);
        g_cost.now += kBlend + (n == 1 && paths[0].convex ? kUniforms + 2 * kDraw : 2 * kUniforms + 4 * kDepth + 64 + (2 * count + 1) * kDraw);
        g_cost.real.renderFill(p, paint, op, sc, fringe, bounds, paths, n);
    };
    params->renderStroke = [](void* p, NVGpaint* paint, NVGcompositeOperationState op, NVGscissor* sc, float fringe, float width, const NVGpath* paths, int n) {
        g_cost.now += kBlend + 2 * kUniforms + 4 * kDepth + 16 + 3 * static_cast<std::size_t>(n) * kDraw;
        g_cost.real.renderStroke(p, paint, op, sc, fringe, width, paths, n);
    };
    params->renderTriangles = [](void* p, NVGpaint* paint, NVGcompositeOperationState op, NVGscissor* sc, const NVGvertex* v, int n, float fringe) {
        g_cost.now += kBlend + kUniforms + kDraw;
        g_cost.real.renderTriangles(p, paint, op, sc, v, n, fringe);
    };
    params->renderFlush = [](void* p) {
        g_cost.most = std::max(g_cost.most, g_cost.now + 512);
        g_cost.now = 0;
        g_cost.real.renderFlush(p);
    };
}

constexpr float kBattery = 44 + 21; // konsolda solda pil de var, burada yok
constexpr float kFooterSpare = 20;  // "Yükle (128)" gibi uzayan yazılar

struct Scenario {
    std::string name;
    std::vector<Step> steps;
    int failures = 0;
    std::vector<double> moves; // odak değiştiren tuşların süresi (ms)

    void add(std::chrono::milliseconds wait, std::function<void()> run) { steps.push_back({wait, std::move(run)}); }
    void press(brls::ControllerButton button, std::chrono::milliseconds wait = 450ms) {
        add(wait, [this, button] {
            const auto start = std::chrono::steady_clock::now();
            brls::Application::onControllerButtonPressed(button, false);
            if (button == brls::BUTTON_NAV_DOWN || button == brls::BUTTON_NAV_UP) {
                moves.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
            }
        });
        steps.back().settled = true;
    }
    void shot(const std::string& file, std::chrono::milliseconds wait = 600ms) {
        add(wait, [this, file] {
            const std::string command = "import -window root /shots/" + name + "-" + file + ".png";
            check(std::system(command.c_str()) == 0, "görüntü " + file);
            // Odak hep görünen ekranda olmalı; yoksa kumanda tuşları çalışmaz.
            auto* focus = brls::Application::getCurrentFocus();
            check(focus && focus->getParentActivity() == brls::Application::getActivitiesStack().back(), "odak " + file);
            if (const auto gap = footerGap()) {
                check(*gap >= kBattery + kFooterSpare, "alt yazılar sığıyor " + file + " (" + std::to_string(static_cast<int>(*gap)) + ")");
            }
        });
        steps.back().settled = true;
    }
    void check(bool ok, const std::string& what) {
        if (!ok) {
            ++failures;
        }
        std::cerr << (ok ? "tamam: " : "HATA: ") << what << std::endl;
    }
    void expect(std::function<bool()> test, const std::string& what, std::chrono::milliseconds wait = 100ms) {
        add(wait, [this, test, what] { check(test(), what); });
        steps.back().until = test;
    }
};

void put(const fs::path& path, std::uintmax_t size) {
    fs::create_directories(path.parent_path());
    std::ofstream(path) << 'x';
    fs::resize_file(path, size); // seyrek dosya, yer kaplamaz
}

constexpr std::uintmax_t MB = 1024 * 1024;
constexpr std::uint64_t kGameA = 0x0100000000A00000;
constexpr std::uint64_t kGameB = 0x0100000000B00000;
constexpr std::uint64_t kGameC = 0x0100000000C00000;
const std::string kId = "1058-2621-0-0-WX12";

std::string text(const fs::path& path) {
    std::ifstream in(path);
    return {std::istreambuf_iterator<char>(in), {}};
}

// İçinde tek NCA olan geçerli paket: kurulu boyutu kesin okunur.
void putPackage(const fs::path& path, std::uint64_t ncaSize) {
    put(path, 0x10 + 0x18 + 8 + ncaSize);
    std::fstream out(path, std::ios::in | std::ios::out | std::ios::binary);
    const std::uint32_t header[]{0x30534650, 1, 8, 0};
    const std::uint64_t entry[]{0, ncaSize, 0};
    out.write(reinterpret_cast<const char*>(header), sizeof(header));
    out.write(reinterpret_cast<const char*>(entry), sizeof(entry));
    out.write("a.nca\0\0", 8);
}

// Diskteki bütün yollar ve boyutlar; değişmediğini kanıtlamak için.
std::string snapshot() {
    std::vector<std::string> all;
    for (const auto& e : fs::recursive_directory_iterator(kDisk)) {
        all.push_back(e.path().string() + (e.is_regular_file() ? std::to_string(e.file_size()) : ""));
    }
    std::sort(all.begin(), all.end());
    std::string out;
    for (const auto& line : all) out += line + '\n';
    return out;
}

void makeDisk(const std::string& scenario) {
    put(kDisk / "Zelda Breath of the Wild [01007EF00011E000][v0].nsp", 13400 * MB);
    put(kDisk / "Update/Zelda Breath of the Wild [01007EF00011E800][v786432].nsp", 2100 * MB);
    put(kDisk / "Update/Zelda Breath of the Wild [01007EF00011E800][v196608].nsp", 1900 * MB);
    put(kDisk / "DLC/Zelda BotW Expansion [01007EF00011F001][v0].nsp", 400 * MB);
    put(kDisk / "Animal Crossing New Horizons/Animal Crossing [01006F8002326000][v0].nsz", 6200 * MB);
    put(kDisk / "Animal Crossing New Horizons/Animal Crossing [01006F8002326800][v1900544].nsz", 1800 * MB);
    put(kDisk / "Update/Yalnız Güncelleme [0100000000050800][v65536].nsp", 90 * MB);
    put(kDisk / "Şöğüş İçin Çok Uzun Türkçe Adlı Bir Oyun Dosyası Örneği Satıra Sığmasın Diye Uzatıldı "
                "[0100000000010000][v65536].nsz",
        6000 * MB);
    put(kDisk / "kimliksiz.xci", 700 * MB);
    put(kDisk / "eksik.nsp/01", 5 * MB);
    put(kDisk / "notlar.txt", 12);
    if (scenario == "kuyruk" || scenario == "devam" || scenario == "dolu" || scenario == "toplu" || scenario == "yamalar" || scenario == "kolaylik" || scenario == "bildirim" || scenario == "arama") {
        const auto save = [](const std::string& name, const fake::Files& files) {
            const auto data = fake::makeNsp(files);
            std::ofstream(kDisk / name, std::ios::binary).write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
        };
        const auto title = [](std::uint64_t id, std::uint32_t version, std::uint8_t type, std::size_t size, std::uint8_t seed, std::uint32_t firmware = 0) {
            const std::uint64_t app = id & ~0x1FFFULL;
            return fake::FakeTitle{{id, version, type}, app, firmware, {{1, fake::pattern(size, seed)}}};
        };
        save("Aaa Deneme [0100000000A00000][v0].nsp", fake::titleFiles({title(kGameA, 0, install::kApplication, 40 * MB, 1)}));
        save("Aaa Deneme [0100000000A00800][v65536].nsp",
             fake::titleFiles({title(kGameA + 0x800, 65536, install::kPatch, 4 * MB, 2, install::systemVersion(21, 0, 0))}));
        save("Aaa Deneme DLC [0100000000A01001][v0].nsp", fake::titleFiles({title(kGameA + 0x1001, 0, install::kAddOn, 2 * MB, 3)}));
        auto broken = fake::titleFiles({title(kGameB, 0, install::kApplication, 16 * MB, 4)});
        broken[0].second[15 * MB] ^= 1;
        save("Bbb Bozuk [0100000000B00000][v0].nsp", broken);
        save("Bbb Bozuk [0100000000B00800][v65536].nsp", fake::titleFiles({title(kGameB + 0x800, 65536, install::kPatch, 4 * MB, 5)}));
        save("Ccc Son [0100000000C00000][v0].nsp", fake::titleFiles({title(kGameC, 0, install::kApplication, 40 * MB, 6)}));
        fs::create_directories("/tmp/sd/lists");
        std::ofstream("/tmp/sd/lists/oyunlar.txt") << (scenario == "dolu" ? "aaa deneme\nccc son\n" : scenario == "bildirim" ? "bbb bozuk\nccc son\n" : "aaa deneme\nbbb bozuk\nanimal crossing\nccc son\n");
    }
    if (scenario.starts_with("cok")) { // ekrana sığmayan kuyruk
        const int count = scenario == "cok-uzun" ? 60 : 17;
        for (int i = 0; i < count; ++i) {
            const std::uint64_t app = 0x0100000001000000 + static_cast<std::uint64_t>(i) * 0x10000;
            for (const bool update : {false, true}) {
                const install::MetaKey key{app + (update ? 0x800 : 0), update ? 65536U : 0U, update ? install::kPatch : install::kApplication};
                const auto data = fake::makeNsp(fake::titleFiles({fake::FakeTitle{
                    key, app, 0, {{1, fake::pattern((scenario == "cok-uzun" ? 1 : 4) * MB, static_cast<std::uint8_t>(i * 2 + update + 1))}}}}));
                std::ofstream(kDisk / ("Aa Oyun " + std::to_string(100 + i) + " [" + core::formatTitleId(key.id) + "][v" + std::to_string(key.version) + "].nsp"),
                              std::ios::binary).write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
            }
        }
    }
    if (scenario == "cok-kapandi") { // geçen sefer dokuzuncu oyunun base'inde kapanmış
        fs::create_directories("/tmp/sd");
        std::ofstream("/tmp/sd/kapanma.txt") << "Aa Oyun 108 [0100000001080000][v0].nsp\n101 7F8812345678 1A2B3C 1A2B90 45CD0 88F1C 2424F0 B6640 7F88123456 1A2B3C 1A2B90 45CD0 88F1C 2424F0 B6640";
    }
    if (scenario == "arama") {
        std::ofstream("/tmp/sd/lists/ekler.txt") << "aaa deneme\nZelda Breath of the Wild\n";
    }
    if (scenario == "yamalar" || scenario == "arama") {
        const auto file = [](const fs::path& path, const std::string& data) {
            fs::create_directories(path.parent_path());
            std::ofstream(path) << data;
        };
        file(kDisk / "Yamalar/Aaa/atmosphere/contents/0100000000A00000/romfs/tr.bin", "aaa türkçe");
        file(kDisk / "Yamalar/Aaa/atmosphere/contents/0100000000A00000/okubeni.txt", "x");
        put(kDisk / "Yamalar/Zelda TR [01007EF00011E000]/romfs/Message/tr.sarc", 30 * MB);
        file(kDisk / "Yamalar/Ccc v1 [0100000000C00000]/romfs/a", "bir");
        file(kDisk / "Yamalar/Ccc v2 [0100000000C00000]/romfs/a", "iki");
        file(kDisk / "Yamalar/Kimliksiz Yama/romfs/a", "x");
    }
    if (scenario == "bicimler") {
        const auto save = [](const std::string& name, const fake::Bytes& data) {
            std::ofstream(kDisk / name, std::ios::binary).write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
        };
        const auto files = [](std::uint64_t id, std::uint32_t version, std::uint8_t type, fake::Bytes nca) {
            return fake::titleFiles({fake::FakeTitle{{id, version, type}, id & ~0x1FFFULL, 0, {{1, std::move(nca)}}}});
        };
        save("Ddd Kart [0100000000A00000][v0].xci", fake::makeXci(files(kGameA, 0, install::kApplication, fake::cardPattern(24 * MB, 1))));
        save("Eee Sıkı [0100000000B00000][v0].xcz", fake::makeXci(fake::compressed(files(kGameB, 0, install::kApplication, fake::pattern(40 * MB, 2)))));
        save("Eee Sıkı [0100000000B00800][v65536].nsz",
             fake::makeNsp(fake::compressed(files(kGameB + 0x800, 65536, install::kPatch, fake::pattern(12 * MB, 3)), {.blockExponent = 20})));
        auto broken = fake::compressed(files(kGameC, 0, install::kApplication, fake::pattern(20 * MB, 4)));
        broken[0].second.resize(broken[0].second.size() / 2);
        save("Fff Eksik [0100000000C00000][v0].nsz", fake::makeNsp(broken));
        // Adında kimlik yok, ticket da yok: oyun yine de tanınmalı.
        save("Ggg Adsız Kart.xci", fake::makeXci(files(0x0100000000E00000, 0, install::kApplication, fake::cardPattern(2 * MB, 7))));
        fs::create_directories("/tmp/sd/lists");
        std::ofstream("/tmp/sd/lists/oyunlar.txt") << "ddd kart\neee sıkı\nfff eksik\n";
    }
    if (scenario == "devam") {
        const auto job = [](install::JobKind kind, const char* path, install::JobState state) {
            install::Job out;
            out.kind = kind;
            out.path = path;
            out.package = core::PackageKind::Nsp;
            out.state = state;
            return out;
        };
        using enum install::JobState;
        platform::saveQueue("/tmp/sd/kuyruk.json",
                            {.driveId = kId,
                             .games = {{.baseId = kGameA, .name = "Aaa Deneme", .jobs = {job(install::JobKind::Base, "Aaa Deneme [0100000000A00000][v0].nsp", Installed)}},
                                       {.baseId = kGameC, .name = "Ccc Son", .jobs = {job(install::JobKind::Base, "Ccc Son [0100000000C00000][v0].nsp", Waiting)}}}});
    }
    if (scenario == "yukleme") {
        const auto save = [](const char* name, const fake::Files& files) {
            const auto data = fake::makeNsp(files);
            std::ofstream(kDisk / name, std::ios::binary).write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
        };
        const std::uint64_t id = 0x0100000000A00000;
        const fake::FakeTitle base{{id, 0, install::kApplication}, id, 0, {{1, fake::pattern(60 * MB, 1)}, {3, fake::pattern(9000, 2)}}};
        const fake::FakeTitle update{{id + 0x800, 65536, install::kPatch}, id, install::systemVersion(21, 0, 0), {{1, fake::pattern(3 * MB, 3)}}};
        save("Aaa Deneme [0100000000A00000][v0].nsp", fake::titleFiles({base}));
        save("Aaa Deneme [0100000000A00800][v65536].nsp", fake::titleFiles({update}));
        auto broken = fake::titleFiles({base});
        broken[0].second[59 * MB] ^= 1;
        save("Aab Bozuk [0100000000A00000][v0].nsp", broken);
    }
    if (scenario == "liste") {
        putPackage(kDisk / "Celeste [01002B30028F6000][v0].nsp", 1200 * MB);
        put(kDisk / "Splatoon 2 [01003BC0000A0000][v0].nsp", 5500 * MB);
        put(kDisk / "Splatoon 3 [0100C2500FC20000][v0].nsp", 5800 * MB);
        fs::create_directories(kDisk / "lists");
        std::ofstream(kDisk / "lists/usb.json") << R"(["Celeste"])";
        fs::create_directories("/tmp/sd/lists");
        std::ofstream("/tmp/sd/lists/oyunlarım.txt")
            << "\xEF\xBB\xBF" "animal crosing\nzelda breath of wild\nCELESTE™\nsplatoon\nolmayan oyun nsp v1.0\nOyun 2\n";
        std::ofstream("/tmp/sd/lists/bozuk.txt") << "\xDE" "ark\xFD\n";
    }
    if (scenario == "oyunlar") {
        for (int i = 0; i < 400; ++i) {
            const std::string id = std::to_string(1000 + i);
            put(kDisk / "arşiv" / id / ("Şans " + id + " [010000000" + id + "000][v0].nsp"), 300 * MB);
        }
    }
}

platform::UsbDrive disk(bool readOnly) {
    return {.root = kDisk.string() + "/",
            .id = kId,
            .label = "WD Elements 2621",
            .fsName = "exFAT",
            .capacity = 2000398934016ULL,
            .readOnly = readOnly};
}

} // namespace

int main(int argc, char** argv) {
    Scenario s;
    s.name = argc > 1 ? argv[1] : "dosyalar";
    makeDisk(s.name);
    fs::create_directories("/tmp/cache");
    fs::create_directories("/tmp/sd");
    const std::string before = snapshot();

    brls::Logger::setLogLevel(brls::LogLevel::LOG_INFO);
    brls::Platform::APP_LOCALE_DEFAULT = "tr";
    ui::applyTheme();
    if (!brls::Application::init()) {
        return EXIT_FAILURE;
    }
    brls::Application::createWindow(ui::tr("app/title"));
    countFrames(brls::Application::getNVGContext());
    brls::Application::setGlobalQuit(true);

    std::vector<bool> remounts;        // istenen kipler
    bool plugged = true;               // sahte disk yeniden bağlanınca görünür mü
    bool writeProtected = false;
    std::vector<platform::UsbDrive> others; // ikinci disk
    std::string typed = "Yeni Ad";
    std::mutex alertLock;
    std::string alerts; // "+st": başarılı, ses ve titreşim
    int sleeps = 0;
    int droppedRecords = 0;
    struct { // arka plandan yazılır
        std::mutex mutex;
        std::string path;
        std::set<std::string> all;
        void set(const std::string& now) { const std::lock_guard lock(mutex); path = now; if (!now.empty()) all.insert(now); }
        std::size_t seen() { const std::lock_guard lock(mutex); return path.empty() ? all.size() : 0; }
    } working;
    const auto played = [&] { const std::lock_guard lock(alertLock); return alerts; };
    fake::Cable* cable = nullptr; // PC bağlantısı ekranı açıkken dolu
    fake::Console console;
    fake::Console scanConsole; // tarama kuyrukla aynı anda çalışabilir
    console.free = 200 * MB;
    if (s.name == "dolu") { // base zaten yüklü, kalan için ancak yer var
        const platform::PackageReader file((kDisk / "Aaa Deneme [0100000000A00000][v0].nsp").string());
        fake::FakeTarget target(console);
        std::atomic<bool> cancel{false};
        install::install(file.reader(), target, cancel);
        console.free = 45 * MB;
    }
    if (s.name == "kolaylik" || s.name == "arama") { // Aaa eksik update'li, Zelda tam, Ccc yüklü; Bbb ve Animal Crossing yok
        const auto has = [&](std::uint64_t id, std::uint32_t version, std::uint8_t type) {
            console.metas.push_back({id & ~0x1FFFULL, {id, version, type}});
        };
        has(kGameA, 0, install::kApplication);
        has(0x01007EF00011E000, 0, install::kApplication);
        has(0x01007EF00011E800, 786432, install::kPatch);
        has(0x01007EF00011F001, 0, install::kAddOn);
        has(kGameC, 0, install::kApplication);
        has(0x0100000000D00000, 0, install::kApplication);
    }
    console.writeDelay = s.name.starts_with("cok") ? 5ms : 250ms;
    ui::AppState* app = nullptr;
    ui::AppState state({
        .appletMode = s.name == "applet",
        .cacheDir = "/tmp/cache",
        .listsDir = "/tmp/sd/lists",
        .missingFile = "/tmp/sd/missing.txt",
        .queueFile = "/tmp/sd/kuyruk.json",
        .contentsDir = "/tmp/sd/atmosphere/contents",
        .reportFile = "/tmp/sd/sonuc.txt",
        .speedFile = "/tmp/sd/hiz.txt",
        .sdRoot = "/tmp/sd/",
        .settingsFile = "/tmp/sd/ayarlar.txt",
        .crashFile = "/tmp/sd/kapanma.txt",
        .blockedFile = "/tmp/sd/sorunlu.txt",
        .working = [&working](const std::string& path) { working.set(path); },
        .switchTimeoutMs = 1500,
        .sleepDelayMs = 6000,
        .remount =
            [&](bool writable) -> std::uint32_t {
            std::this_thread::sleep_for(500ms);
            brls::sync([&, writable] {
                remounts.push_back(writable);
                auto drives = others;
                if (plugged) {
                    drives.insert(drives.begin(), disk(!writable || writeProtected));
                }
                if (!drives.empty()) {
                    app->setDrives(drives, writable);
                }
            });
            return 0;
        },
        .installShortcut =
            [] {
                std::this_thread::sleep_for(900ms);
                return shortcut::InstallResult{shortcut::InstallResult::Status::Rejected, 0x234A02, "imza denetimi"};
            },
        .openPcLink = [&](std::uint32_t& rc) -> std::unique_ptr<mtp::Transport> {
            if (s.name == "applet") {
                rc = 0x3E8;
                return nullptr;
            }
            auto out = std::make_unique<fake::Cable>();
            out->delay = 60ms;
            out->patience = 40s;
            cable = out.get();
            return out;
        },
        .storageSpace = [&] {
            if (s.name == "dosyalar") { // alt çubuktaki en uzun yazı
                return platform::StorageSpace{1048400 * MB, 1048400 * MB, 1900000 * MB, 1900000 * MB};
            }
            return platform::StorageSpace{s.name == "dolu" ? 45 * MB : 20000 * MB, 4000 * MB, 244000 * MB, 26000 * MB};
        },
        .openInstallTarget = [&](bool internal, install::Rc& rc) -> std::unique_ptr<install::Target> {
            if (internal) {
                rc = 0x345;
                return nullptr;
            }
            return std::make_unique<fake::FakeTarget>(console);
        },
        .openScanTarget = [&] { return std::make_unique<fake::FakeTarget>(scanConsole); },
        .listInstalledTitles = [&](core::InstalledTitles& out) -> std::uint32_t {
            for (const auto& [game, key] : console.metas) out[key.id] = std::max(out[key.id], key.version);
            return 0;
        },
        .listInstalledGames = [&](std::vector<platform::InstalledGame>& out, const std::atomic<bool>&, const auto& progress) -> std::uint32_t {
            std::this_thread::sleep_for(300ms);
            for (const auto& [game, key] : console.metas) {
                if (key.type != install::kApplication) continue;
                const auto index = out.size() + 1;
                out.push_back({.id = game,
                               .name = index == 3 ? "" : "Yüklü Oyun " + std::to_string(index),
                               .bytes = index * 4000 * MB,
                               .onSd = index != 2,
                               .onInternal = index != 1,
                               .running = index == 4});
                progress(index, console.metas.size());
            }
            return 0;
        },
        .removeInstalledGame = [&](std::uint64_t id) {
            return install::removeGame({
                .askSystem = [&, id]() -> install::Rc { // Zelda'da "oldu" der ama hiçbir şey silmez
                    if (id == kGameC) return 0x10;
                    if (id != 0x01007EF00011E000) std::erase_if(console.metas, [id](const auto& meta) { return meta.first == id; });
                    return 0;
                },
                .remaining = [&, id](std::vector<install::MetaKey>& out) -> install::Rc {
                    for (const auto& [game, key] : console.metas) {
                        if (game == id) out.push_back(key);
                    }
                    return 0;
                },
                .removePart = [&](const install::MetaKey& key) -> install::Rc {
                    std::erase_if(console.metas, [&key](const auto& meta) { return meta.second == key; });
                    return 0;
                },
                .dropRecord = [&droppedRecords] { ++droppedRecords; return install::Rc{0}; },
                .wait = [] { std::this_thread::sleep_for(100ms); },
            });
        },
        .repairLaunchVersion = [](std::uint64_t id, core::LaunchVersion& out) -> std::uint32_t {
            out = {.installed = 65536, .required = 65536, .dlc = id == kGameC ? 131072U : 0U, .known = id == 0x01007EF00011E000 ? 786432U : 0U};
            return 0;
        },
        .playAlert = [&](bool ok, bool sound, bool rumble) {
            const std::lock_guard lock(alertLock);
            alerts += std::string(ok ? "+" : "-") + (sound ? "s" : "") + (rumble ? "t" : "") + " ";
        },
        .sleep = [&]() -> std::uint32_t { ++sleeps; return 0; },
        .askText = [&](const std::string&, const std::string&, const std::string&, const auto& done) { done(typed); },
    });
    app = &state;
    const ui::StorageWatch storage(state.services.storageSpace);
    ui::registerFrame(storage);
    brls::Application::pushActivity(new ui::HomeActivity(state));
    if (state.services.appletMode) {
        ui::showMessage(ui::tr("app/applet_dialog"));
    }

    const auto plug = [&] { plugged = true; state.setDrives({disk(true)}, false); };
    const auto unplug = [&] { plugged = false; state.setDrives({}, state.isWritable(kId)); };
    enum Tile { Lists, Games, Patches, Installed, Files, Pc, Shortcut, Settings }; // dörderli iki sıra
    enum GameMenu { Search, SelectAll, SaveList, Sort, Packages, Rescan, Unrecognized };
    const auto openTile = [&s](Tile tile) {
        s.press(brls::BUTTON_NAV_DOWN);
        if (tile >= Files) s.press(brls::BUTTON_NAV_DOWN, 200ms);
        for (int i = 0; i < tile % 4; ++i) s.press(brls::BUTTON_NAV_RIGHT, 200ms);
        s.press(brls::BUTTON_A);
    };
    const auto menu = [&s](int index) {
        s.press(brls::BUTTON_X, 600ms);
        for (int i = 0; i < index; ++i) s.press(brls::BUTTON_NAV_DOWN, i ? 200ms : 600ms);
        s.press(brls::BUTTON_A, index ? 200ms : 600ms);
    };
    const auto yes = [&s] {
        s.press(brls::BUTTON_NAV_RIGHT, 700ms);
        s.steps.back().dialog = true;
        s.press(brls::BUTTON_A, 200ms);
    };

    if (s.name == "dosyalar") {
        s.shot("01-disk-yok", 900ms);
        s.add(100ms, plug);
        s.shot("02-ana");
        openTile(Files);
        s.shot("03-dosyalar", 800ms);
        s.press(brls::BUTTON_X);
        s.shot("04-islemler");
        s.press(brls::BUTTON_A); // yeniden adlandır -> önce düzenleme sorusu
        s.shot("05-duzenleme-sorusu", 800ms);
        yes();
        s.shot("06-baglaniyor", 300ms);
        s.expect([&] { return fs::exists(kDisk / "Yeni Ad") && !fs::exists(kDisk / "Animal Crossing New Horizons"); },
                 "klasörün adı değişti", 1800ms);
        s.shot("07-adlandirildi");
        s.expect([&] { return state.isWritable(kId); }, "düzenleme açık");
        // notlar.txt'yi DLC klasörüne taşı
        for (int i = 0; i < 2; ++i) s.press(brls::BUTTON_NAV_DOWN, 200ms);
        menu(1);
        s.shot("08-tasima", 700ms);
        for (int i = 0; i < 5; ++i) s.press(brls::BUTTON_NAV_UP, 150ms);
        s.press(brls::BUTTON_A);
        s.press(brls::BUTTON_Y, 700ms);
        s.shot("09-tasindi", 900ms);
        s.expect([] { return fs::exists(kDisk / "DLC/notlar.txt") && !fs::exists(kDisk / "notlar.txt"); }, "dosya taşındı");
        s.press(brls::BUTTON_B);
        // silme: önce vazgeç, sonra sil
        menu(2);
        s.shot("10-silme-sorusu", 900ms);
        s.press(brls::BUTTON_A);
        s.expect([&] { return fs::exists(kDisk / "DLC/notlar.txt"); }, "vazgeçince silinmedi", 700ms);
        menu(2);
        yes();
        s.expect([&] { return !fs::exists(kDisk / "DLC") && fs::exists(kDisk / "Yeni Ad") && fs::exists(kDisk / "Update"); },
                 "yalnız seçilen klasör silindi", 900ms);
        s.shot("11-silindi");
        s.press(brls::BUTTON_B);
        s.shot("12-salt-okunura", 200ms);
        s.expect([&] { return !state.isWritable(kId) && remounts == std::vector<bool>{true, false}; },
                 "çıkınca salt okunura döndü", 1500ms);
        s.shot("13-ana");
    } else if (s.name == "secim") { // Dosyalar: arama, toplu silme ve taşıma
        const auto files = std::make_shared<std::string>();
        s.add(500ms, plug);
        openTile(Files);
        s.add(300ms, [&] { typed = "zelda"; });
        s.press(brls::BUTTON_BACK, 900ms);
        s.shot("01-arama", 900ms);
        menu(3); // tümünü seç: dört Zelda paketi
        s.shot("02-tumu", 700ms);
        menu(1); // toplu sil
        yes();   // düzenleme
        s.expect([&] { return state.isWritable(kId); }, "düzenleme açıldı", 1500ms);
        s.shot("03-toplu-silme-sorusu", 900ms);
        s.press(brls::BUTTON_A); // vazgeç
        s.expect([&] { return snapshot() == before; }, "vazgeçince hiçbir şey silinmedi", 700ms);
        s.shot("04-secim-duruyor");
        menu(1);
        yes();
        s.expect([] {
            return fs::is_empty(kDisk / "DLC") && !fs::exists(kDisk / "Zelda Breath of the Wild [01007EF00011E000][v0].nsp") &&
                   std::distance(fs::directory_iterator(kDisk / "Update"), {}) == 1 && std::distance(fs::directory_iterator(kDisk), {}) == 7;
        }, "yalnız seçilen dört dosya silindi", 1200ms);
        s.shot("05-silindi", 900ms);
        s.press(brls::BUTTON_B); // aramadan klasöre
        menu(3);
        menu(1);
        s.shot("05b-yedi-oge", 1200ms); // düğmeler ekranda kalmalı
        s.press(brls::BUTTON_A);
        s.press(brls::BUTTON_B, 700ms);
        s.press(brls::BUTTON_RB, 900ms); // Animal Crossing klasörü
        s.press(brls::BUTTON_NAV_DOWN);
        s.press(brls::BUTTON_A); // seçim varken A klasörü açmaz, seçer
        s.shot("06-klasor-secimi");
        s.press(brls::BUTTON_X);
        s.shot("07-menu", 700ms);
        s.press(brls::BUTTON_B);
        s.press(brls::BUTTON_B, 700ms); // önce seçimi bırakır
        s.shot("08-secim-birakildi");
        for (int i = 0; i < 3; ++i) s.press(brls::BUTTON_NAV_DOWN, 200ms);
        s.press(brls::BUTTON_A); // kimliksiz.xci
        s.press(brls::BUTTON_NAV_DOWN, 300ms);
        s.press(brls::BUTTON_A); // notlar.txt
        menu(0); // toplu taşı
        s.shot("09-tasima", 700ms);
        for (int i = 0; i < 4; ++i) s.press(brls::BUTTON_NAV_UP, 200ms);
        s.press(brls::BUTTON_A); // DLC
        s.press(brls::BUTTON_Y, 900ms);
        s.expect([] {
            return fs::exists(kDisk / "DLC/kimliksiz.xci") && fs::exists(kDisk / "DLC/notlar.txt") && !fs::exists(kDisk / "notlar.txt") &&
                   std::distance(fs::directory_iterator(kDisk), {}) == 5;
        }, "iki dosya birlikte taşındı", 900ms);
        s.shot("10-tasindi", 900ms);
        // Aynı adlı dosya: biri taşınır, öteki yerinde kalır ve söylenir.
        s.add(0ms, [files] { std::ofstream(kDisk / "notlar.txt") << "eski"; *files = text(kDisk / "notlar.txt"); });
        menu(2); // tek öğe seçilmedi: odaktaki silinecek; vazgeçilir
        s.press(brls::BUTTON_A, 1200ms);
        menu(3); // tümünü seç
        menu(0);
        s.press(brls::BUTTON_B, 700ms);
        s.press(brls::BUTTON_Y, 900ms);
        s.expect([files] {
            return fs::exists(kDisk / "kimliksiz.xci") && text(kDisk / "notlar.txt") == *files && fs::file_size(kDisk / "DLC/notlar.txt") == 12;
        }, "var olanın üzerine yazılmadı, öteki taşındı", 900ms);
        s.shot("11-biri-tasinamadi", 700ms);
        s.press(brls::BUTTON_A);
        s.press(brls::BUTTON_X, 900ms); // taşımadan vazgeç
        s.add(0ms, [&] { typed = "olmayan"; });
        s.press(brls::BUTTON_BACK);
        s.shot("12-bulunamadi", 900ms);
        s.press(brls::BUTTON_B);
        s.press(brls::BUTTON_B, 900ms);
        s.expect([&] { return !state.isWritable(kId) && remounts == std::vector<bool>{true, false}; }, "çıkınca salt okunura döndü", 2000ms);
        s.shot("13-ana", 900ms);
    } else if (s.name == "arama") { // öteki ekranlarda arama ve toplu seçim
        s.add(500ms, plug);
        openTile(Lists);
        s.press(brls::BUTTON_RB, 900ms); // ekler.txt
        s.press(brls::BUTTON_NAV_DOWN);
        s.press(brls::BUTTON_RB); // oyunlar.txt
        s.shot("01-iki-liste");
        s.press(brls::BUTTON_Y);
        s.shot("02-birlikte", 1500ms); // Aaa bir kez: beş satır
        s.add(0ms, [&] { typed = "ccc"; });
        s.press(brls::BUTTON_BACK);
        s.shot("03-eslesmede-arama", 700ms);
        s.press(brls::BUTTON_B); // aramayı kapatır
        s.press(brls::BUTTON_Y, 700ms);
        s.shot("04-son-liste", 1500ms);
        menu(1); // hepsini çıkar
        s.shot("05-hepsi-cikti", 700ms);
        s.press(brls::BUTTON_BACK);
        menu(1); // aramada yalnız Ccc geri gelir (canContinue yok: 1 = geri al)
        s.shot("06-yalniz-ccc", 700ms);
        s.press(brls::BUTTON_Y);
        s.shot("07-kuyrukta", 1800ms);
        s.press(brls::BUTTON_BACK);
        s.shot("08-kuyrukta-arama", 700ms);
        s.press(brls::BUTTON_B);
        s.press(brls::BUTTON_B, 700ms);
        s.press(brls::BUTTON_B, 1200ms);
        s.press(brls::BUTTON_B, 900ms);
        s.press(brls::BUTTON_B, 900ms);
        for (int i = 0; i < 2; ++i) s.press(brls::BUTTON_NAV_RIGHT, i ? 200ms : 900ms);
        s.press(brls::BUTTON_A); // yamalar
        s.shot("09-yamalar", 1500ms);
        menu(1); // seçimi kaldır
        menu(1); // tümünü seç: Ccc'nin iki yaması seçilmez
        s.shot("10-yamalar-tumu", 500ms);
        s.press(brls::BUTTON_B, 900ms);
        s.press(brls::BUTTON_NAV_RIGHT, 900ms);
        s.press(brls::BUTTON_A); // yüklü oyunlar
        s.shot("11-yuklu", 1500ms);
        s.add(0ms, [&] { typed = "Oyun 1"; });
        s.press(brls::BUTTON_BACK);
        menu(1); // tümünü seç: yalnız aramada görünen
        s.shot("12-yuklu-arama", 700ms);
        s.press(brls::BUTTON_Y);
        yes();
        s.expect([&] { return console.metas.size() >= 5 && std::none_of(console.metas.begin(), console.metas.end(), [](const auto& meta) { return meta.first == kGameA; }); },
                 "yalnız aramada seçilen oyun kaldırıldı", 1500ms);
        s.shot("13-kaldirildi", 1200ms);
        menu(1);
        s.shot("14-tumu", 700ms); // açık olan oyun seçilmez
        s.expect([&] { return snapshot() == before && remounts.empty(); }, "USB'de hiçbir şey değişmedi");
    } else if (s.name == "oyunlar") {
        s.add(500ms, plug);
        openTile(Games);
        s.shot("01-oyunlar", 1500ms);
        menu(Unrecognized);
        s.shot("02-taninmayan", 900ms);
        s.press(brls::BUTTON_B);
        s.add(500ms, [] {});
        for (int i = 0; i < 40; ++i) s.press(brls::BUTTON_NAV_DOWN, 30ms);
        s.shot("03-kaydirma");
        s.press(brls::BUTTON_A); // işaretlemek listeyi başa kaydırmamalı
        s.shot("03b-kaydirmada-secim");
        s.press(brls::BUTTON_A);
        for (int i = 0; i < 38; ++i) s.press(brls::BUTTON_NAV_UP, 30ms);
        menu(Packages);
        s.shot("04-ayrinti", 900ms);
        s.press(brls::BUTTON_B);
        menu(Rescan);
        s.add(250ms, unplug); // tarama sürerken çıkar
        s.shot("05-cikti");
        s.add(100ms, plug);
        s.shot("06-geldi", 1500ms);
        menu(Rescan);
        s.press(brls::BUTTON_B, 10ms); // tarama sürerken geri
        s.shot("07-ana", 900ms);
        s.expect([&] { return remounts.empty(); }, "tarama yazma kipi istemedi");
    } else if (s.name == "liste") {
        s.add(500ms, plug);
        s.shot("01-ana");
        openTile(Lists);
        s.shot("02-listeler", 900ms);
        s.press(brls::BUTTON_A); // bozuk.txt
        s.shot("03-bozuk");
        s.press(brls::BUTTON_A);
        s.press(brls::BUTTON_NAV_DOWN, 700ms);
        s.press(brls::BUTTON_A);
        s.shot("04-eslesme", 1200ms);
        s.expect([] { return text("/tmp/sd/missing.txt") == "olmayan oyun nsp v1.0\nOyun 2\n"; }, "missing.txt yazıldı");
        s.press(brls::BUTTON_Y); // üç satır seçilmedi: önce sorar
        s.shot("05-secilmedi");
        s.press(brls::BUTTON_A);
        s.press(brls::BUTTON_A, 700ms); // animal crossing
        s.shot("06-adaylar");
        s.press(brls::BUTTON_A);
        s.press(brls::BUTTON_A, 1000ms); // zelda
        s.press(brls::BUTTON_A, 700ms);
        s.press(brls::BUTTON_A, 1000ms); // splatoon: hiçbiri
        s.shot("07-splatoon");
        for (int i = 0; i < 2; ++i) s.press(brls::BUTTON_NAV_DOWN, 200ms);
        s.press(brls::BUTTON_A);
        s.shot("08-secildi", 1100ms);
        s.expect([] { return text("/tmp/sd/missing.txt") == "splatoon\nolmayan oyun nsp v1.0\nOyun 2\n"; }, "missing.txt güncellendi");
        s.press(brls::BUTTON_Y);
        s.shot("09-ozet", 1200ms);
        s.press(brls::BUTTON_NAV_DOWN);
        s.press(brls::BUTTON_A); // DLC açık
        s.press(brls::BUTTON_NAV_DOWN, 400ms);
        s.press(brls::BUTTON_NAV_DOWN, 200ms);
        s.press(brls::BUTTON_A); // zelda çıkarıldı
        s.shot("10-cikarildi");
        s.add(100ms, unplug); // hesap bittiyse ekran kalır
        s.shot("11-disk-cikti");
        s.press(brls::BUTTON_B);
        s.press(brls::BUTTON_Y, 900ms); // disk yokken özet
        s.shot("12-ozet-disksiz", 900ms);
        s.add(100ms, plug);
        s.shot("13-ozet-geri", 1200ms);
        s.press(brls::BUTTON_B);
        s.press(brls::BUTTON_X, 900ms);
        s.add(0ms, unplug); // eşleşme taranırken çıkar
        s.shot("14-eslesme-cikti", 900ms);
        s.press(brls::BUTTON_B);
        s.shot("15-listeler-usbsiz", 900ms);
        s.press(brls::BUTTON_B);
        s.shot("16-ana", 900ms);
        s.expect([&] { return snapshot() == before && remounts.empty(); }, "USB'de hiçbir şey değişmedi");
    } else if (s.name == "yukleme") {
        const auto clean = [&] { return console.placeholders.empty() && console.contents.empty() && console.metas.empty(); };
        s.add(500ms, plug);
        openTile(Games);
        s.add(900ms, [] {});
        menu(Packages); // Aaa Deneme: iki base + update
        s.shot("01-paketler", 900ms);
        s.press(brls::BUTTON_NAV_DOWN);
        s.press(brls::BUTTON_NAV_DOWN, 200ms);
        s.press(brls::BUTTON_A); // update: base yok ve firmware yüksek
        s.shot("02-uyarilar", 1300ms);
        s.press(brls::BUTTON_Y);
        s.shot("03-soru");
        s.press(brls::BUTTON_A); // vazgeç
        s.press(brls::BUTTON_B, 700ms);
        s.press(brls::BUTTON_NAV_UP, 700ms);
        s.press(brls::BUTTON_A); // bozuk base
        s.press(brls::BUTTON_Y, 1300ms);
        yes();
        s.shot("04-yukleniyor", 2500ms);
        s.press(brls::BUTTON_START); // çıkış kapalı olmalı
        s.expect(clean, "bozuk paketten iz kalmadı", 4500ms);
        s.shot("05-hash", 900ms);
        s.press(brls::BUTTON_B);
        s.press(brls::BUTTON_NAV_UP, 700ms);
        s.press(brls::BUTTON_A);
        s.press(brls::BUTTON_Y, 1300ms);
        yes();
        s.press(brls::BUTTON_B, 1500ms);
        s.shot("06-b-bir-kez", 300ms);
        s.press(brls::BUTTON_B, 100ms);
        s.shot("07-iptal", 1500ms);
        s.expect(clean, "iptalden iz kalmadı");
        s.press(brls::BUTTON_X);
        s.press(brls::BUTTON_A, 1300ms); // hedef: dahili, açılamıyor
        s.shot("08-hedef-hatasi", 900ms);
        s.press(brls::BUTTON_NAV_UP);
        s.press(brls::BUTTON_A);
        s.press(brls::BUTTON_Y, 1300ms);
        yes();
        s.add(1200ms, unplug); // kurulum sürerken disk çıkar; sahte diskte okuma sürer
        s.expect([&] { return !brls::Application::getActivitiesStack().empty(); }, "disk çıkınca çökmedi");
        s.add(100ms, plug);
        s.shot("09-yuklendi", 5500ms);
        s.expect([&] { return console.metas.size() == 1 && console.contents.size() == 3 && console.placeholders.empty(); }, "base kuruldu");
        s.press(brls::BUTTON_X);
        s.shot("10-zaten-yuklu", 1500ms);
        s.press(brls::BUTTON_B);
        s.press(brls::BUTTON_B, 700ms);
        s.press(brls::BUTTON_NAV_DOWN, 700ms);
        menu(Packages);
        s.press(brls::BUTTON_A, 900ms); // başlığı boş nsz
        s.shot("11-bozuk-nsz", 1300ms);
        s.expect([&] { return snapshot() == before && remounts.empty(); }, "USB'de hiçbir şey değişmedi");
    } else if (s.name == "kuyruk") {
        const auto written = std::make_shared<std::size_t>(0);
        const auto size = [&] {
            std::size_t out = 0;
            for (const auto& [id, data] : console.contents) out += data.size();
            return out;
        };
        s.add(500ms, plug);
        openTile(Lists);
        s.press(brls::BUTTON_A, 900ms);
        s.press(brls::BUTTON_Y, 1300ms); // özet
        s.press(brls::BUTTON_NAV_DOWN, 1200ms);
        s.press(brls::BUTTON_A, 300ms); // DLC açık
        s.shot("01-ozet");
        s.press(brls::BUTTON_Y);
        s.shot("02-uyari", 1800ms); // onaylandı ama uyarı var: kendiliğinden başlamaz
        s.expect([&] { return console.contents.empty(); }, "uyarı yanıtlanmadan yüklenmedi");
        s.press(brls::BUTTON_A); // vazgeç
        s.press(brls::BUTTON_NAV_DOWN, 700ms);
        s.press(brls::BUTTON_A); // Aaa çıkarılır, geri alınır
        s.shot("03-cikarildi");
        s.press(brls::BUTTON_A);
        s.press(brls::BUTTON_Y);
        s.shot("04-soru");
        yes();
        s.shot("05-yukleniyor", 1700ms);
        s.press(brls::BUTTON_START, 100ms); // çıkış kapalı
        s.press(brls::BUTTON_Y, 100ms);
        s.shot("06-duraklatildi", 700ms);
        s.add(100ms, [&, written, size] { *written = size() + console.metas.size(); });
        s.expect([&, written, size] { return *written == size() + console.metas.size() && console.placeholders.size() == 2; },
                 "duraklatınca yazılmadı", 4000ms);
        s.press(brls::BUTTON_Y, 100ms);
        s.press(brls::BUTTON_X, 300ms);
        s.shot("07-atla-sorusu");
        s.press(brls::BUTTON_A, 100ms); // vazgeç
        s.press(brls::BUTTON_B, 3500ms);
        s.shot("08-iptal-sorusu");
        yes();
        s.shot("09-iptal", 1300ms);
        s.expect([&] { return console.placeholders.empty() && platform::loadQueue("/tmp/sd/kuyruk.json"); }, "iptalden sonra kuyruk kayıtlı");
        s.press(brls::BUTTON_B);
        s.press(brls::BUTTON_B, 900ms);
        s.press(brls::BUTTON_B, 900ms);
        s.shot("10-listede-devam", 1200ms);
        s.press(brls::BUTTON_NAV_UP);
        s.press(brls::BUTTON_A);
        s.shot("11-devam-hazir", 1800ms);
        s.press(brls::BUTTON_Y);
        yes(); // firmware uyarısı sürüyorsa sorar; sormuyorsa zararsız
        s.add(1500ms, unplug);
        s.shot("12-disk-cikti", 1300ms);
        s.expect([&] { return console.placeholders.empty(); }, "disk çıkınca yarım kalan silindi");
        s.add(100ms, plug);
        s.shot("13-disk-geldi", 900ms);
        s.press(brls::BUTTON_Y);
        s.shot("14-sonuc", 8500ms);
        s.expect([&] {
            std::vector<std::uint64_t> order;
            for (const auto& [app, key] : console.records) order.push_back(key.id);
            return order == std::vector<std::uint64_t>{kGameA, kGameA + 0x800, kGameA + 0x1001, kGameC} && console.placeholders.empty();
        }, "base, update, DLC sırası; bozuk oyun atlandı");
        s.expect([] { return !fs::exists("/tmp/sd/kuyruk.json") && !fs::exists("/tmp/sd/kuyruk.json.tmp"); }, "biten kuyruğun kaydı silindi");
        s.expect([] { const auto t = text("/tmp/sd/sonuc.txt"); std::cerr << t; return t.find("SHA-256") != std::string::npos; }, "sonuc.txt yazıldı");
        s.press(brls::BUTTON_NAV_DOWN);
        s.press(brls::BUTTON_A);
        s.shot("15-ayrinti");
        s.expect([&] { return snapshot() == before && remounts.empty(); }, "USB'de hiçbir şey değişmedi");
    } else if (s.name == "bicimler") {
        s.add(500ms, plug);
        openTile(Games);
        s.expect([&] {
            const auto scan = app->lastScan(kId);
            return scan && std::any_of(scan->library.games.begin(), scan->library.games.end(), [](const auto& game) {
                       return game.baseId == 0x0100000000E00000 && game.name == "Ggg Adsız Kart" && game.bases.size() == 1;
                   });
        }, "adında kimlik olmayan kart tanındı");
        s.press(brls::BUTTON_NAV_DOWN, 1200ms);
        menu(Packages); // Ddd Kart
        s.shot("01-kart-paketi", 900ms);
        s.press(brls::BUTTON_A);
        s.shot("02-kart-uyarisi", 1500ms);
        for (int i = 0; i < 3; ++i) s.press(brls::BUTTON_B, 700ms);
        s.press(brls::BUTTON_NAV_LEFT, 900ms);
        s.press(brls::BUTTON_A);
        s.press(brls::BUTTON_A, 900ms);
        s.press(brls::BUTTON_Y, 1300ms);
        s.shot("03-ozet", 1300ms);
        s.press(brls::BUTTON_Y);
        s.shot("04-uyari", 2500ms);
        s.expect([&] { return console.contents.empty() && console.placeholders.empty(); }, "denetim iz bırakmadı");
        s.press(brls::BUTTON_A); // vazgeç
        s.press(brls::BUTTON_NAV_DOWN, 700ms);
        s.shot("05-cikar-ipucu");
        s.press(brls::BUTTON_Y);
        s.shot("06-soru");
        yes();
        s.shot("07-yukleniyor", 2600ms);
        s.shot("08-sonuc", 12000ms);
        s.expect([&] {
            std::vector<std::uint64_t> order;
            for (const auto& [app, key] : console.records) order.push_back(key.id);
            return order == std::vector<std::uint64_t>{kGameA, kGameB, kGameB + 0x800} && console.placeholders.empty();
        }, "XCI, XCZ ve NSZ sırayla kuruldu, eksik paket kaydedilmedi");
        s.expect([&] {
            const auto has = [&](const fake::Bytes& nca) {
                return std::any_of(console.contents.begin(), console.contents.end(), [&](const auto& c) { return c.second == nca; });
            };
            return has(fake::cardPattern(24 * MB, 1)) && has(fake::pattern(40 * MB, 2)) && has(fake::pattern(12 * MB, 3));
        }, "açılan içerik özgün NCA ile bayt bayt aynı");
        s.expect([&] { return snapshot() == before && remounts.empty(); }, "USB'de hiçbir şey değişmedi");
    } else if (s.name == "cok-kapandi") {
        s.shot("01-neden", 1500ms);
        s.expect([] { return fs::exists("/tmp/sd/sorunlu.txt") && !fs::exists("/tmp/sd/kapanma.txt"); }, "çökme kaydı okundu, paket işaretlendi");
        s.press(brls::BUTTON_A);
        s.add(500ms, plug);
        openTile(Games);
        s.add(900ms, [] {});
        for (int i = 0; i < 17; ++i) {
            s.press(brls::BUTTON_A, 60ms);
            s.press(brls::BUTTON_NAV_DOWN, 60ms);
        }
        s.press(brls::BUTTON_Y);
        s.add(1500ms, [] {});
        s.press(brls::BUTTON_Y);
        s.expect([&] { return console.records.size() == 32; }, "kapatan paket atlandı, diğer 16 oyun yüklendi", 3000ms);
        s.expect([&] { return working.seen() == 33 && !working.all.contains("Aa Oyun 108 [0100000001080000][v0].nsp"); }, "sorunlu paket hiç açılmadı", 900ms);
        s.shot("02-sonuc", 900ms);
        s.press(brls::BUTTON_X); // yeniden dene
        s.expect([] { return !fs::exists("/tmp/sd/sorunlu.txt"); }, "yeniden denemede işaret kalktı", 900ms);
        s.press(brls::BUTTON_Y);
        s.expect([&] { return console.records.size() == 34; }, "yeniden denenince o oyun da yüklendi", 2000ms);
        s.expect([&] { return snapshot() == before && remounts.empty(); }, "USB'de hiçbir şey değişmedi");
    } else if (s.name == "cok" || s.name == "cok-uzun") {
        const std::size_t count = s.name == "cok" ? 17 : 60;
        s.add(500ms, plug);
        openTile(Games);
        s.add(900ms, [] {});
        for (std::size_t i = 0; i < count; ++i) {
            s.press(brls::BUTTON_A, 60ms);
            s.press(brls::BUTTON_NAV_DOWN, 60ms);
        }
        s.shot("01-secili");
        s.press(brls::BUTTON_Y);
        s.shot("02-ozet", 2000ms);
        s.press(brls::BUTTON_Y);
        s.add(900ms, [] {});
        // Kurulum sürerken listede gezinilir: satırlar yenilenirken odak kaymamalı.
        for (int i = 0; i < 12; ++i) s.press(brls::BUTTON_NAV_DOWN, 60ms);
        s.shot("03-suruyor", 300ms);
        for (int i = 0; i < 12; ++i) s.press(brls::BUTTON_NAV_UP, 60ms);
        for (int i = 0; i < 4; ++i) {
            s.expect([&, count, i] { return console.records.size() >= count * 2 * static_cast<std::size_t>(i + 1) / 4; }, "kurulum ilerliyor", 200ms);
        }
        s.expect([&, count] { return console.records.size() == count * 2 && console.placeholders.empty(); }, "bütün oyunlar base ve update ile kuruldu", 500ms);
        s.shot("04-sonuc", 1500ms);
        s.expect([&] { return snapshot() == before && remounts.empty(); }, "USB'de hiçbir şey değişmedi");
    } else if (s.name == "toplu") {
        const auto order = [&] {
            std::vector<std::uint64_t> out;
            for (const auto& [game, key] : console.records) out.push_back(key.id);
            return out;
        };
        s.add(500ms, plug);
        openTile(Games);
        s.add(900ms, [] {});
        menu(SelectAll);
        s.shot("01-tumu", 900ms);
        s.press(brls::BUTTON_X, 600ms);
        s.shot("02-menu");
        s.press(brls::BUTTON_NAV_DOWN, 200ms); // seçimi kaldır
        s.press(brls::BUTTON_A, 200ms);
        // Hiçbiri seçili değilken Y odaktaki oyunu yükler: Aaa, base + update.
        s.press(brls::BUTTON_Y, 900ms);
        s.shot("03-tek-oyun", 1300ms);
        s.press(brls::BUTTON_Y); // onay
        s.add(1500ms, [] {});
        yes(); // firmware uyarısı
        s.expect([&, order] { return order() == std::vector<std::uint64_t>{kGameA, kGameA + 0x800}; }, "tek oyunda base, sonra update", 5000ms);
        s.press(brls::BUTTON_B, 1200ms);
        s.press(brls::BUTTON_B, 900ms);
        s.press(brls::BUTTON_A, 900ms); // Aaa
        for (int i = 0; i < 2; ++i) s.press(brls::BUTTON_NAV_DOWN, 200ms);
        s.press(brls::BUTTON_A); // Bbb: base'i bozuk
        s.press(brls::BUTTON_NAV_DOWN, 200ms);
        s.press(brls::BUTTON_A); // Ccc
        s.shot("04-secili");
        s.press(brls::BUTTON_Y);
        s.shot("05-ozet", 1300ms);
        s.press(brls::BUTTON_Y); // tek onay: uyarı yok, kendiliğinden başlar
        s.shot("06-basladi", 1800ms);
        s.expect([&, order] { return order() == std::vector<std::uint64_t>{kGameA, kGameA + 0x800, kGameC} && console.placeholders.empty(); },
                 "seçilenler sırayla: yüklü olan atlandı, bozuk olan sıradakini durdurmadı", 8000ms);
        s.shot("07-sonuc", 1200ms);
        s.expect([&] { return snapshot() == before && remounts.empty(); }, "USB'de hiçbir şey değişmedi");
    } else if (s.name == "yamalar") {
        const fs::path contents = "/tmp/sd/atmosphere/contents";
        s.add(500ms, plug);
        s.shot("01-ana", 900ms);
        openTile(Games);
        s.press(brls::BUTTON_A, 1200ms); // Aaa
        s.press(brls::BUTTON_Y);
        s.shot("02-son-liste", 1300ms);
        s.press(brls::BUTTON_Y); // onay: base, update, en son yama
        s.add(1500ms, [] {});
        yes(); // firmware uyarısı
        const auto early = std::make_shared<bool>(false);
        for (int i = 0; i < 10; ++i) {
            s.add(100ms, [&, contents, early] { *early = *early || (console.records.size() < 2 && fs::exists(contents)); });
        }
        s.expect([&, contents] { return console.records.size() == 2 && text(contents / "0100000000A00000/romfs/tr.bin") == "aaa türkçe"; },
                 "oyun ve en son yama kuruldu", 4000ms);
        s.expect([early] { return !*early; }, "yama oyundan önce kopyalanmadı");
        s.shot("02b-sonuc", 900ms);
        s.press(brls::BUTTON_B, 1200ms);
        s.press(brls::BUTTON_B, 900ms);
        s.press(brls::BUTTON_Y);
        s.shot("02c-zaten-var", 1300ms); // yama artık SD kartta
        s.press(brls::BUTTON_B, 900ms);
        s.press(brls::BUTTON_B, 900ms);
        s.press(brls::BUTTON_NAV_RIGHT, 900ms);
        s.press(brls::BUTTON_A);
        s.shot("03-yamalar", 1200ms);
        s.press(brls::BUTTON_Y); // yalnız Zelda seçili gelir
        s.shot("04-kopyalandi", 1500ms);
        s.expect([contents] { return fs::file_size(contents / "01007EF00011E000/romfs/Message/tr.sarc") == 30 * MB && !fs::exists(contents / "0100000000C00000"); },
                 "yalnız seçili yama kopyalandı");
        s.press(brls::BUTTON_A);
        // Ccc'nin iki yaması var: ikincisi seçilince ilki bırakılır.
        s.press(brls::BUTTON_NAV_DOWN, 900ms);
        s.press(brls::BUTTON_A);
        s.press(brls::BUTTON_NAV_DOWN, 200ms);
        s.press(brls::BUTTON_A);
        s.shot("05-tek-secim");
        s.press(brls::BUTTON_Y);
        s.expect([contents] { return text(contents / "0100000000C00000/romfs/a") == "iki"; }, "ikinci yama kopyalandı", 1500ms);
        s.press(brls::BUTTON_A);
        s.press(brls::BUTTON_NAV_UP, 900ms);
        s.press(brls::BUTTON_A);
        s.press(brls::BUTTON_Y);
        s.shot("06-uzerine-yaz", 1300ms);
        s.press(brls::BUTTON_A); // vazgeç
        s.expect([contents] { return text(contents / "0100000000C00000/romfs/a") == "iki"; }, "sormadan üzerine yazılmadı", 700ms);
        s.press(brls::BUTTON_B);
        s.shot("07-ana", 900ms);
        s.expect([&] { return snapshot() == before && remounts.empty(); }, "USB'de hiçbir şey değişmedi");
    } else if (s.name == "pc") {
        const auto pcThread = std::make_shared<std::thread>();
        const auto code = std::make_shared<std::atomic<int>>(0);
        const auto work = [pcThread](std::function<void()> job) {
            if (pcThread->joinable()) pcThread->join();
            *pcThread = std::thread(std::move(job));
        };
        s.add(300ms, plug);
        s.shot("01-ana", 900ms);
        openTile(Pc);
        s.shot("02-bekliyor", 900ms);
        s.add(0ms, [&cable, code, work] {
            work([&cable, code] {
                fake::Pc pc(*cable);
                pc.ask(0x1002, {1});
                pc.upload(0xFFFFFFFF, u"oyunlarım.txt", fake::pattern(300, 1));
                *code = pc.upload(0xFFFFFFFF, u"Büyük Oyun [0100000000A00000][v0].nsp", fake::pattern(60 * MB, 2)).code;
            });
        });
        s.shot("03-aktariliyor", 2500ms);
        s.press(brls::BUTTON_START); // aktarım sürerken çıkmaz
        s.press(brls::BUTTON_B);
        s.shot("04-soru", 900ms);
        s.press(brls::BUTTON_A); // vazgeç
        s.expect([code] { return *code == 0x2001; }, "PC'den atılan dosya tam geldi", 3000ms);
        s.expect([] { return fs::file_size("/tmp/sd/oyunlarım.txt") == 300 && fs::file_size("/tmp/sd/Büyük Oyun [0100000000A00000][v0].nsp") == 60 * MB; },
                 "dosyalar SD kartta");
        s.shot("05-bitti", 700ms);
        s.add(0ms, [&cable, code, work] {
            work([&cable, code] {
                fake::Pc pc(*cable);
                pc.ask(0x1003);
                pc.ask(0x1002, {1});
                pc.ask(0x100C, {0x00010001, 0xFFFFFFFF}, fake::Pc::objectInfo(u"yarım.nsp", 60 * MB));
                pc.command(0x100D, {});
                pc.data(0x100D, fake::pattern(60 * MB, 3));
            });
        });
        s.press(brls::BUTTON_B, 1500ms);
        yes(); // aktarım sürerken kapat
        s.expect([] { return !fs::exists("/tmp/sd/yarım.nsp") && !fs::exists("/tmp/sd/yarım.nsp.yarim"); }, "kapatınca yarım dosya kalmadı", 1500ms);
        s.shot("06-ana", 900ms);
        openTile(Pc); // yeniden açılabilir
        s.shot("07-yeniden", 900ms);
        s.add(0ms, [pcThread] { pcThread->join(); }); // ekran açıkken uygulama kapanır
    } else if (s.name == "pc-yukle") {
        const auto pcThread = std::make_shared<std::thread>();
        const auto codes = std::make_shared<std::vector<int>>();
        const auto send = [&cable, codes, pcThread](std::vector<std::pair<std::u16string, fake::Bytes>> files) {
            if (pcThread->joinable()) pcThread->join();
            *pcThread = std::thread([&cable, codes, files = std::move(files)] {
                fake::Pc pc(*cable);
                pc.ask(0x1003);
                pc.ask(0x1002, {1});
                for (const auto& [name, data] : files) {
                    pc.ask(0x100C, {0x00020001, 0xFFFFFFFF}, fake::Pc::objectInfo(name, static_cast<std::uint32_t>(data.size())));
                    codes->push_back(pc.ask(0x100D, {}, data).code);
                }
            });
        };
        const auto package = [](std::uint64_t id, std::uint32_t version, std::uint8_t type, std::size_t size, std::uint8_t seed) {
            return fake::makeNsp(fake::titleFiles({fake::FakeTitle{{id, version, type}, id & ~0x1FFFULL, 0, {{1, fake::pattern(size, seed)}}}}));
        };
        openTile(Pc);
        s.shot("01-bekliyor", 900ms);
        // Ters sırayla: önce DLC ve update, en son base.
        s.add(0ms, [send, package] {
            send({{u"Aaa Deneme DLC.nsp", package(kGameA + 0x1001, 0, install::kAddOn, 2 * MB, 3)},
                  {u"Aaa Deneme [v65536].nsp", package(kGameA + 0x800, 65536, install::kPatch, 4 * MB, 2)}});
        });
        s.expect([codes] { return codes->size() == 2; }, "update ve DLC geldi", 2500ms);
        s.expect([&] { return console.records.empty() && console.placeholders.size() == 4; }, "base gelmeden kaydedilmedi");
        s.shot("02-base-bekleniyor", 500ms);
        s.press(brls::BUTTON_B);
        s.shot("03-cikis-sorusu", 900ms);
        s.press(brls::BUTTON_A); // vazgeç
        s.add(500ms, [send, package] {
            send({{u"Aaa Deneme [v0].nsp", package(kGameA, 0, install::kApplication, 60 * MB, 1)}});
        });
        s.shot("04-yukleniyor", 1200ms);
        s.expect([&] { return console.records.size() == 3 && console.placeholders.empty(); }, "üçü de yüklendi", 9000ms);
        s.expect([&] {
            return console.records[0].second.type == install::kApplication && console.records[1].second.type == install::kPatch &&
                   console.records[2].second.type == install::kAddOn && console.launchVersion == 65536;
        }, "sıra: base, update, DLC");
        s.add(0ms, [send, package] {
            auto broken = package(kGameB, 0, install::kApplication, 8 * MB, 4);
            broken[4 * MB] ^= 1;
            send({{u"Aaa Deneme [v65536].nsp", package(kGameA + 0x800, 65536, install::kPatch, 4 * MB, 2)}, {u"Bbb Bozuk.nsp", broken}});
        });
        s.expect([&, codes] { return codes->size() == 5 && codes->back() == 0x2002 && console.records.size() == 3 && console.placeholders.empty(); },
                 "bozuk paket yüklenmedi", 3500ms);
        s.shot("05-bitti", 500ms);
        s.add(0ms, [send, package] { send({{u"Ccc.nsp", package(kGameC, 0, install::kApplication, 60 * MB, 6)}}); });
        s.press(brls::BUTTON_B, 1000ms);
        s.shot("06-surerken-cikis", 700ms);
        yes();
        s.expect([&] { return console.records.size() == 3 && console.placeholders.empty(); }, "kapatınca yarım içerik kalmadı", 1500ms);
        s.shot("07-ana", 500ms);
        s.add(0ms, [pcThread] { pcThread->join(); });
    } else if (s.name == "kolaylik") {
        const auto saved = std::make_shared<std::string>();
        s.add(500ms, plug);
        s.shot("01-ana", 900ms);
        openTile(Games);
        s.shot("02-durumlar", 1500ms);
        s.press(brls::BUTTON_RB);
        s.shot("03-eksikler", 900ms);
        // Eksikler: Aaa (update), Animal Crossing, Bbb, Şöğüş. Base'i olmayan oyun seçilmez.
        s.add(0ms, [&] { typed = "Eksik olanlar"; });
        menu(SaveList);
        s.shot("04-nereye", 900ms);
        s.press(brls::BUTTON_NAV_DOWN, 300ms);
        s.press(brls::BUTTON_NAV_DOWN, 200ms);
        s.press(brls::BUTTON_NAV_UP, 200ms);
        s.press(brls::BUTTON_A); // USB
        s.shot("05-usb-sorusu", 900ms);
        s.press(brls::BUTTON_A); // vazgeç
        s.expect([&] { return remounts.empty() && snapshot() == before; }, "onaylanmadan diske yazılmadı", 700ms);
        menu(SaveList);
        s.press(brls::BUTTON_A, 900ms);
        yes();
        s.shot("06-yaziliyor", 300ms);
        s.expect([&] { return !state.switching() && remounts == std::vector<bool>{true, false} && !state.isWritable(kId); }, "disk salt okunura döndü", 2500ms);
        s.expect([saved] {
            *saved = text(kDisk / "lists/Eksik olanlar.txt");
            return std::count(saved->begin(), saved->end(), '\n') == 4 && saved->find("Aaa Deneme [0100000000A00000]\n") != std::string::npos &&
                   saved->find("[01006F8002326000]") != std::string::npos && saved->find("[0100000000050000]") == std::string::npos;
        }, "liste USB'ye yazıldı");
        s.expect([&] {
            fs::remove_all("/tmp/liste-yedek");
            fs::rename(kDisk / "lists", "/tmp/liste-yedek");
            const bool same = snapshot() == before;
            fs::rename("/tmp/liste-yedek", kDisk / "lists");
            return same;
        }, "diskte başka hiçbir şey değişmedi");
        menu(SaveList); // aynı ad: üzerine yazmaz
        s.press(brls::BUTTON_A, 900ms);
        s.shot("07-zaten-var", 900ms);
        s.press(brls::BUTTON_A);
        s.expect([saved] { return text(kDisk / "lists/Eksik olanlar.txt") == *saved; }, "var olan listenin üzerine yazılmadı");
        menu(SaveList); // SD kart
        s.press(brls::BUTTON_NAV_DOWN, 900ms);
        s.press(brls::BUTTON_NAV_DOWN, 200ms);
        s.press(brls::BUTTON_A);
        s.expect([saved] { return text("/tmp/sd/lists/Eksik olanlar.txt") == *saved; }, "liste SD karta yazıldı", 900ms);
        s.add(300ms, [&] { typed = "kötü/ad"; });
        menu(SaveList);
        s.shot("08-kotu-ad", 900ms);
        s.press(brls::BUTTON_A);
        s.add(300ms, [&] { typed = "son"; });
        s.press(brls::BUTTON_BACK);
        s.shot("09-arama", 900ms);
        s.add(0ms, [&] { typed = "olmayan"; });
        s.press(brls::BUTTON_BACK);
        s.shot("10-bulunamadi", 900ms);
        s.press(brls::BUTTON_B); // aramayı kapatır, ekranda kalır
        s.shot("11-arama-kapandi", 900ms);
        menu(Sort);
        s.shot("12-siralama", 900ms);
        s.press(brls::BUTTON_NAV_DOWN, 300ms);
        s.press(brls::BUTTON_A);
        s.shot("13-boyuta-gore", 900ms);
        menu(Sort);
        s.press(brls::BUTTON_NAV_DOWN, 900ms);
        s.press(brls::BUTTON_A);
        s.shot("14-once-eksikler", 900ms);
        s.press(brls::BUTTON_B);
        s.press(brls::BUTTON_NAV_RIGHT, 900ms);
        s.press(brls::BUTTON_NAV_RIGHT, 200ms);
        s.press(brls::BUTTON_A);
        s.shot("15-yuklu-oyunlar", 1500ms);
        menu(3); // sürüm uyarısını düzelt, hepsi
        s.shot("15b-surum-uyarisi", 1500ms);
        s.press(brls::BUTTON_A);
        s.add(500ms, [] {});
        s.press(brls::BUTTON_A); // en büyük açık durumda: seçilemez
        s.press(brls::BUTTON_Y);
        s.press(brls::BUTTON_NAV_DOWN);
        s.press(brls::BUTTON_A); // Ccc, sistem reddeder
        s.press(brls::BUTTON_NAV_DOWN, 300ms);
        s.press(brls::BUTTON_A); // Zelda
        s.shot("16-secili");
        s.press(brls::BUTTON_Y);
        s.shot("17-kaldirma-sorusu", 900ms);
        s.press(brls::BUTTON_A); // vazgeç
        s.expect([&] { return console.metas.size() == 6; }, "vazgeçince kaldırılmadı", 700ms);
        s.press(brls::BUTTON_Y);
        yes();
        s.shot("18-kaldirma-sonucu", 1800ms);
        s.expect([&] { return console.metas.size() == 3 && droppedRecords == 1; }, "sistemin bıraktığı oyun da gerçekten kaldırıldı, yalnız onaylanan");
        s.press(brls::BUTTON_A);
        s.press(brls::BUTTON_B, 1200ms);
    } else if (s.name == "bildirim") {
        s.add(500ms, plug);
        openTile(Settings);
        s.shot("01-ayarlar", 900ms);
        s.press(brls::BUTTON_A); // ses kapalı
        s.press(brls::BUTTON_NAV_DOWN);
        s.press(brls::BUTTON_NAV_DOWN, 200ms);
        s.press(brls::BUTTON_A); // uyku açık
        s.shot("02-degisti");
        s.expect([] { return text("/tmp/sd/ayarlar.txt") == "ses=0\ntitresim=1\nuyku=1\n"; }, "ayarlar kaydedildi");
        s.press(brls::BUTTON_NAV_UP, 200ms);
        s.press(brls::BUTTON_NAV_UP, 200ms);
        s.press(brls::BUTTON_A); // ses yeniden açık: denemesi çalar
        s.expect([&] { return played() == "+s "; }, "açılan ses denendi, kapatılan çalmadı", 300ms);
        s.press(brls::BUTTON_B);
        s.press(brls::BUTTON_NAV_UP, 900ms);
        for (int i = 0; i < 3; ++i) s.press(brls::BUTTON_NAV_LEFT, 200ms);
        s.press(brls::BUTTON_A); // listeler
        s.press(brls::BUTTON_A, 900ms);
        s.press(brls::BUTTON_Y, 1300ms);
        s.press(brls::BUTTON_Y, 1300ms); // Bbb bozuk, Ccc sağlam
        s.shot("03-yukleniyor", 2500ms);
        s.expect([&] { return played() == "+s -st "; }, "bozuk oyunda hata sesi", 1500ms);
        s.expect([&] { return played() == "+s -st -st " && console.records.size() == 1; }, "bitince hatalı bitiş sesi", 3000ms);
        s.shot("04-uyku-sorusu", 300ms);
        s.press(brls::BUTTON_A); // vazgeç
        s.expect([&] { return sleeps == 0; }, "vazgeçince uyumadı", 6500ms);
        s.press(brls::BUTTON_B);
        s.press(brls::BUTTON_Y, 1300ms); // Ccc artık yüklü; Bbb yine bozuk
        s.shot("05-yine-uyku", 4500ms);
        s.expect([&] { return sleeps == 1; }, "beklenince uyudu", 4500ms);
        s.shot("06-sonuc", 900ms);
        s.expect([&] { return snapshot() == before && remounts.empty(); }, "USB'de hiçbir şey değişmedi");
    } else if (s.name == "dolu") {
        s.add(500ms, plug);
        openTile(Lists);
        s.press(brls::BUTTON_A, 900ms);
        s.press(brls::BUTTON_Y, 1300ms);
        s.shot("01-ozet", 1300ms);
        s.press(brls::BUTTON_Y);
        s.shot("02-soru");
        yes();
        s.shot("03-uyari", 1800ms);
        yes(); // firmware uyarısı
        s.expect([&] {
            std::vector<std::uint64_t> order;
            for (const auto& [game, key] : console.records) order.push_back(key.id);
            return order == std::vector<std::uint64_t>{kGameA, kGameA + 0x800, kGameC};
        }, "yüklü base sayılmayınca sığdı, kalanlar kuruldu", 11000ms);
        s.shot("04-sonuc");
        s.expect([&] { return snapshot() == before && remounts.empty(); }, "USB'de hiçbir şey değişmedi");
    } else if (s.name == "iki-disk") {
        s.add(200ms, [&] {
            others = {{.root = "/tmp/disk2/", .id = "0951-1666-0-0-K2", .label = "Kingston", .fsName = "FAT32", .capacity = 64000 * MB, .readOnly = true}};
            state.setDrives({disk(true), others.front()}, false);
        });
        s.shot("01-iki-disk");
        openTile(Files);
        s.press(brls::BUTTON_Y, 900ms);
        yes();
        s.expect([&] { return state.isWritable(kId); }, "düzenleme açıldı", 1500ms);
        s.add(100ms, [&] { plugged = false; }); // kip kapanırken düzenlenen disk çıkar
        s.press(brls::BUTTON_Y);
        s.shot("02-gelmedi", 2600ms);
        s.expect([&] { return state.drives().size() == 1 && state.drives().front().id == others.front().id; }, "öteki disk listede kaldı");
        s.press(brls::BUTTON_A);
        s.press(brls::BUTTON_B, 900ms);
        s.shot("03-ana", 900ms);
    } else if (s.name == "devam") {
        s.add(500ms, plug);
        s.shot("01-soru", 1200ms);
        yes();
        s.shot("02-hazir", 1800ms);
        s.press(brls::BUTTON_Y);
        s.press(brls::BUTTON_X, 900ms); // Ccc atlanır
        yes();
        s.shot("03-atlandi", 1300ms);
        s.expect([&] { return console.records.empty() && console.placeholders.empty() && !fs::exists("/tmp/sd/kuyruk.json"); }, "atlanan paket silindi");
        s.press(brls::BUTTON_B);
        s.shot("04-ana", 900ms);
        s.add(100ms, unplug);
        s.add(300ms, plug);
        s.shot("05-yeniden-sormaz", 1200ms);
        // Denetim başlarken disk çıkar: takılmamalı, gelince sürmeli.
        openTile(Lists);
        s.press(brls::BUTTON_A, 900ms);
        s.press(brls::BUTTON_Y, 1300ms);
        s.press(brls::BUTTON_Y, 1500ms);
        s.add(20ms, unplug);
        s.shot("06-denetimde-cikti", 4500ms);
        s.add(100ms, plug);
        s.shot("07-denetim-surdu", 2500ms);
        s.press(brls::BUTTON_A); // uyarıda vazgeç
        s.add(100ms, unplug);
        s.press(brls::BUTTON_Y, 500ms); // hazırken disk yok
        s.press(brls::BUTTON_NAV_RIGHT, 700ms);
        s.press(brls::BUTTON_A, 200ms);
        s.shot("08-disksiz-baslat", 900ms);
        s.expect([&] { return snapshot() == before && remounts.empty() && console.records.empty(); }, "USB'de hiçbir şey değişmedi");
    } else if (s.name == "applet") {
        s.add(200ms, plug);
        s.shot("01-uyari", 900ms);
        s.press(brls::BUTTON_A);
        s.shot("02-ana");
        openTile(Shortcut);
        s.shot("03-soru", 700ms);
        yes();
        s.shot("04-ekleniyor", 400ms);
        s.shot("05-red", 1200ms);
        s.press(brls::BUTTON_A);
        s.press(brls::BUTTON_NAV_LEFT, 600ms);
        s.press(brls::BUTTON_NAV_LEFT, 200ms);
        s.press(brls::BUTTON_A);
        s.shot("06-dosyalar", 900ms);
        s.press(brls::BUTTON_X);
        s.shot("07-islemler");
    } else { // sorunlar: korumalı disk, geri gelmeyen disk, düzenlerken çıkan disk
        s.add(200ms, plug);
        openTile(Files);
        s.add(500ms, [&] { writeProtected = true; });
        s.press(brls::BUTTON_Y);
        yes();
        s.shot("01-korumali", 1400ms);
        s.expect([&] { return !state.isWritable(kId) && remounts == std::vector<bool>{true, false}; },
                 "korumalı diskte salt okunura dönüldü", 600ms);
        s.press(brls::BUTTON_A);
        s.add(300ms, [&] { writeProtected = false; plugged = false; });
        s.press(brls::BUTTON_Y);
        yes();
        s.shot("02-gelmedi", 2300ms);
        s.expect([&] { return remounts.size() == 4 && !remounts.back(); }, "zaman aşımında salt okunura dönüldü", 600ms);
        s.press(brls::BUTTON_A);
        s.add(300ms, plug);
        s.press(brls::BUTTON_Y, 700ms);
        yes();
        s.expect([&] { return state.isWritable(kId); }, "düzenleme açıldı", 1500ms);
        menu(1);
        s.add(600ms, unplug);
        s.shot("03-duzenlerken-cikti");
        s.expect([&] { return remounts.size() == 6 && !remounts.back(); }, "disk çıkınca salt okunura dönüldü", 600ms);
        s.add(100ms, plug);
        s.shot("04-geri-takildi", 900ms);
        s.expect([&] { return !state.isWritable(kId); }, "geri takılan disk salt okunur");
        s.press(brls::BUTTON_X); // işlem menüsü açıkken çıkar
        s.add(600ms, unplug);
        s.press(brls::BUTTON_B, 300ms);
        s.shot("05-menuyken-cikti", 900ms);
        s.add(100ms, plug);
        s.press(brls::BUTTON_X, 600ms);
        s.press(brls::BUTTON_B, 600ms);
        s.add(50ms, unplug); // menü kapanırken çıkar
        s.shot("06-kapanirken-cikti", 900ms);
        s.press(brls::BUTTON_B, 600ms);
        s.add(50ms, plug); // ekran kapanırken tak
        s.shot("07-ana", 900ms);
    }

    const auto dialogOpen = [] {
        return dynamic_cast<brls::Dialog*>(brls::Application::getActivitiesStack().back()->getContentView()) != nullptr;
    };
    std::size_t next = 0;
    auto last = std::chrono::steady_clock::now();
    while (brls::Application::mainLoop()) {
        const auto waited = std::chrono::steady_clock::now() - last;
        if (next < s.steps.size() && waited >= s.steps[next].wait &&
            (!s.steps[next].until || waited > s.steps[next].wait + 6s || s.steps[next].until()) &&
            (!s.steps[next].dialog || dialogOpen() || waited > s.steps[next].wait + 1500ms) &&
            (!s.steps[next].settled || !brls::Application::isInputBlocks() || waited > s.steps[next].wait + 5s)) {
            s.steps[next++].run();
            last = std::chrono::steady_clock::now();
        } else if (next == s.steps.size()) {
            ++next;
            brls::Application::quit();
        }
    }
    if (next < s.steps.size()) {
        s.check(false, "senaryo " + std::to_string(next) + ". adımda erken kapandı");
    }
    if (!s.moves.empty()) {
        std::sort(s.moves.begin(), s.moves.end());
        std::cerr << "satır değiştirme: ortanca " << s.moves[s.moves.size() / 2] << " ms, en çok " << s.moves.back() << " ms ("
                  << s.moves.size() << ")" << std::endl;
    }
    std::cerr << "en ağır kare: " << g_cost.most << " bayt komut" << std::endl;
    s.check(g_cost.most < 0x20000 * 3 / 4, "çizim komutları konsolun alanına sığıyor");
    std::cerr << s.name << ": " << s.failures << " hata" << std::endl;
    return s.failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
