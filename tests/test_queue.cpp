// Kuyruk: sıra, atlama, hata, duraklatma, disk kopması ve yarıda kalma.
#include "install/queue.hpp"
#include "install/removal.hpp"
#include "platform/crash_report.hpp"
#include "platform/queue_file.hpp"
#include "platform/text_file.hpp"
#include "tests/check.hpp"
#include "tests/fake_ncz.hpp"
#include "tests/fake_target.hpp"
#include "tests/tests.hpp"

#include <chrono>
#include <filesystem>
#include <stdexcept>
#include <thread>
#include <unistd.h>

using namespace install;
using namespace fake;

namespace {

constexpr std::uint64_t kA = 0x0100000000010000;
constexpr std::uint64_t kB = 0x0100000000020000;
constexpr std::uint64_t kC = 0x0100000000030000;

FakeTitle base(std::uint64_t id, std::size_t size = 40'000) {
    return {{id, 0, kApplication}, id, 0, {{1, pattern(size, static_cast<std::uint8_t>(id >> 16))}}};
}
FakeTitle update(std::uint64_t id, std::uint32_t version, std::uint32_t firmware = 0) {
    return {{id + 0x800, version, kPatch}, id, firmware,
            {{1, pattern(20'000, static_cast<std::uint8_t>((id >> 16) + version / 65536 * 16))}}};
}
FakeTitle dlc(std::uint64_t id) {
    return {{id + 0x1001, 0, kAddOn}, id, 0, {{2, pattern(9'000, static_cast<std::uint8_t>((id >> 16) + 200))}}};
}

// Yollar bellekteki paketlere gider.
struct World {
    std::map<std::string, Bytes> disk;
    Console console;
    bool unplugged = false;
    int saves = 0;
    std::string saved;

    void put(const std::string& path, const FakeTitle& title) { disk[path] = makeNsp(titleFiles({title})); }
    void putBroken(const std::string& path, const FakeTitle& title) {
        auto files = titleFiles({title});
        files[0].second[100] ^= 1;
        disk[path] = makeNsp(files);
    }
    QueueHooks hooks() {
        return {.open =
                    [this](const Job& job) -> core::ReadAt {
                        return [this, path = job.path](std::uint64_t offset, void* out, std::size_t size) {
                            const auto it = disk.find(path);
                            if (unplugged || it == disk.end() || offset > it->second.size() || size > it->second.size() - offset) {
                                return false;
                            }
                            std::memcpy(out, it->second.data() + offset, size);
                            return true;
                        };
                    },
                .driveLost = [this] { return unplugged; },
                .changed =
                    [this](const Queue& queue) {
                        ++saves;
                        saved = serializeQueue(queue);
                    }};
    }
    QueueStop go(Queue& queue, const QueueHooks& with, QueueControl& control) {
        FakeTarget target(console);
        const auto stop = checkQueue(queue, target, control, with);
        return stop == QueueStop::Finished ? runQueue(queue, target, control, with) : stop;
    }
    QueueStop go(Queue& queue) {
        QueueControl control;
        return go(queue, hooks(), control);
    }
    std::vector<std::uint64_t> order() const {
        std::vector<std::uint64_t> out;
        for (const auto& record : console.records) out.push_back(record.second.id);
        return out;
    }
};

Job job(JobKind kind, const std::string& path) {
    Job out;
    out.kind = kind;
    out.path = path;
    out.package = core::PackageKind::Nsp;
    return out;
}
QueueGame game(std::uint64_t id, const std::string& prefix, bool withDlc = false) {
    QueueGame out{.baseId = id, .name = prefix, .jobs = {job(JobKind::Base, prefix + "/base"), job(JobKind::Update, prefix + "/update")}};
    if (withDlc) out.jobs.push_back(job(JobKind::Dlc, prefix + "/dlc"));
    return out;
}

// Üç oyun: base + update, birinde DLC de var.
World threeGames(Queue& queue) {
    World w;
    for (const auto& [name, id] : {std::pair{"a", kA}, {"b", kB}, {"c", kC}}) {
        w.put(std::string(name) + "/base", base(id));
        w.put(std::string(name) + "/update", update(id, 65536));
        queue.games.push_back(game(id, name, id == kA));
    }
    w.put("a/dlc", dlc(kA));
    queue.driveId = "disk-1";
    return w;
}
const std::vector<std::uint64_t> kAll{kA, kA + 0x800, kA + 0x1001, kB, kB + 0x800, kC, kC + 0x800};

void testBuild() {
    std::vector<core::Package> packages;
    for (const char* path : {"Bir [0100000000010000][v0].nsp", "Bir [0100000000010800][v65536].nsp", "Bir [0100000000010800][v131072].nsp",
                             "Bir DLC [0100000000011001][v0].nsp", "Iki [0100000000020000][v0].nsz", "Iki yama [0100000000020800].nsp",
                             "Iki yama eski [0100000000020800].nsp"}) {
        core::Package p;
        p.path = path;
        p.kind = core::packageKindFromName(path);
        core::identify(p, {});
        packages.push_back(p);
    }
    const auto library = core::buildLibrary(packages);
    CHECK(library.games.size() == 2);
    const auto queue = buildQueue(library, {1, 0}, true);
    CHECK(queue.games.size() == 2 && queue.games[0].baseId == kB && queue.games[1].baseId == kA); // liste sırası
    CHECK(queue.games[0].jobs.size() == 3 && queue.games[0].jobs[1].candidate && queue.games[0].jobs[2].candidate);
    const auto& jobs = queue.games[1].jobs;
    CHECK(jobs.size() == 3 && jobs[0].kind == JobKind::Base && jobs[1].version == 131072 && jobs[2].kind == JobKind::Dlc);
    CHECK(buildQueue(library, {0}, false).games[0].jobs.size() == 2);
}

void testOrder() {
    Queue queue;
    World w = threeGames(queue);
    CHECK(w.go(queue) == QueueStop::Finished && w.order() == kAll);
    CHECK(countJobs(queue).installed == 7 && countJobs(queue).waiting == 0 && w.saves == 7 && w.console.placeholders.empty());
    // İkinci kez: hepsi denetimde atlanır, bir şey yazılmaz.
    Queue again;
    threeGames(again);
    CHECK(w.go(again) == QueueStop::Finished && countJobs(again).skipped == 7 && w.console.records.size() == 7);
    CHECK(again.games[0].jobs[0].skip == SkipReason::AlreadyInstalled);
    // Base yüklüyken yalnız daha yeni update kurulur.
    w.put("a/update", update(kA, 131072));
    Queue newer;
    newer.games = {game(kA, "a")};
    CHECK(w.go(newer) == QueueStop::Finished && newer.games[0].jobs[0].state == JobState::Skipped);
    CHECK(newer.games[0].jobs[1].state == JobState::Installed && w.console.launchVersion == 131072);
}

// Yama en son kurulur; oyun eksik kaldıysa hiç kurulmaz.
void testPatchLast() {
    std::vector<std::string> events;
    const auto with = [&events](World& w, Failure failure = {}) {
        auto hooks = w.hooks();
        hooks.measurePatch = [](const Job&, const std::atomic<bool>&) { return PatchResult{.bytes = 500}; };
        hooks.copyPatch = [&events, &w, failure](const Job& job, const std::atomic<bool>&, const auto& progress) {
            events.push_back(job.path + " " + std::to_string(w.console.records.size()));
            progress({500, 500});
            return PatchResult{.failure = failure, .bytes = 500};
        };
        return hooks;
    };
    const auto patch = [](const std::string& path, std::uint64_t id) {
        Job out = job(JobKind::Patch, path);
        out.package = core::PackageKind::None;
        out.titleId = id;
        return out;
    };
    Queue queue;
    World w = threeGames(queue);
    queue.games[0].jobs.insert(queue.games[0].jobs.begin(), patch("a/yama", kA)); // sırası bozuk verilse de sona gider
    queue.games[1].jobs.push_back(patch("b/yama", kB));
    const auto saved = parseQueue(serializeQueue(queue));
    CHECK(saved && saved->games[1].jobs[2].kind == JobKind::Patch && saved->games[1].jobs[2].titleId == kB);
    QueueControl control;
    CHECK(w.go(queue, with(w), control) == QueueStop::Finished && w.order() == kAll);
    CHECK(events == std::vector<std::string>({"a/yama 3", "b/yama 5"}) && countJobs(queue).installed == 9);

    // Oyun zaten yüklüyken yalnız yama kurulur.
    events.clear();
    Queue only;
    only.games = {game(kA, "a")};
    only.games[0].jobs.push_back(patch("a/yama", kA));
    CHECK(w.go(only, with(w), control) == QueueStop::Finished && events.size() == 1 && countJobs(only).skipped == 2);

    // Base konsolda yüklüyken diskteki base bozuksa yama yine kurulur.
    events.clear();
    w.disk["a/base"] = {1, 2, 3};
    only.games = {game(kA, "a")};
    only.games[0].jobs.push_back(patch("a/yama", kA));
    CHECK(w.go(only, with(w), control) == QueueStop::Finished && events.size() == 1 && countJobs(only).failed == 1);
    World empty; // base hiçbir yerde yok: yama da kurulmaz
    empty.disk["a/base"] = {1, 2, 3};
    empty.put("a/update", update(kA, 65536));
    only.games = {game(kA, "a")};
    only.games[0].jobs.push_back(patch("a/yama", kA));
    CHECK(empty.go(only, with(empty), control) == QueueStop::Finished && events.size() == 1);
    CHECK(only.games[0].jobs[2].skip == SkipReason::BaseFailed);

    // Update bozuksa yama atlanır; hatalılar yeniden denenince o da bekler.
    events.clear();
    World broken;
    broken.put("a/base", base(kA));
    broken.putBroken("a/update", update(kA, 65536));
    only.games = {game(kA, "a")};
    only.games[0].jobs.push_back(patch("a/yama", kA));
    CHECK(broken.go(only, with(broken), control) == QueueStop::Finished && events.empty());
    CHECK(only.games[0].jobs[2].skip == SkipReason::UpdateFailed && only.games[0].jobs[0].state == JobState::Installed);
    retryFailed(only);
    CHECK(countJobs(only).waiting == 2);
    broken.put("a/update", update(kA, 65536));
    CHECK(broken.go(only, with(broken, {Step::Copy, Reason::WriteFailed, 5, "x"}), control) == QueueStop::Finished);
    CHECK(only.games[0].jobs[2].state == JobState::Failed && only.games[0].jobs[1].state == JobState::Installed);
}

void testCheck() {
    Queue queue;
    World w = threeGames(queue);
    w.console.system = systemVersion(18, 0, 0);
    w.put("a/update", update(kA, 65536, systemVersion(19, 0, 1)));
    queue.games[1].jobs.erase(queue.games[1].jobs.begin()); // b'nin base'i yok
    QueueControl control;
    FakeTarget target(w.console);
    std::size_t last = 0;
    auto hooks = w.hooks();
    hooks.checked = [&](std::size_t done, std::size_t total) {
        CHECK(done == last + 1 && total == 6);
        last = done;
    };
    CHECK(checkQueue(queue, target, control, hooks) == QueueStop::Finished && last == 6);
    CHECK(queue.games[0].jobs[1].requiredSystem == systemVersion(19, 0, 1) && !queue.games[0].jobs[1].baseMissing);
    CHECK(queue.games[1].jobs[0].baseMissing && queue.games[1].jobs[0].state == JobState::Waiting);
    CHECK(waitingBytes(queue) == 2 * 40'000 + 3 * 20'000 + 9'000);
    CHECK(w.console.contents.empty() && w.console.placeholders.empty() && w.console.records.empty());
    queue.games[0].removed = true;
    CHECK(waitingBytes(queue) == 40'000 + 2 * 20'000 && countJobs(queue).waiting == 3);

    // Dosya adı başka oyunu gösteriyor: sessizce yanlış oyun kurulmaz.
    Queue wrong;
    wrong.games = {game(kA, "a")};
    w.put("a/base", base(kB));
    CHECK(w.go(wrong) == QueueStop::Finished && wrong.games[0].jobs[0].failure.reason == Reason::WrongGame);
    CHECK(wrong.games[0].jobs[1].skip == SkipReason::BaseFailed && w.console.records.empty());

    // Sürümü bilinmeyen update'lerden CNMT'deki en yenisi kurulur.
    World u;
    u.put("a/base", base(kA));
    for (std::uint32_t v : {1U, 3U, 2U}) u.put("u" + std::to_string(v), update(kA, v * 65536));
    Queue unsure;
    unsure.games = {{.baseId = kA, .name = "a", .jobs = {job(JobKind::Base, "a/base")}}};
    for (const char* path : {"u1", "u3", "u2"}) {
        unsure.games[0].jobs.push_back(job(JobKind::Update, path));
        unsure.games[0].jobs.back().candidate = true;
    }
    CHECK(u.go(unsure) == QueueStop::Finished && unsure.games[0].jobs.size() == 2 && unsure.games[0].jobs[1].path == "u3");
    CHECK(u.console.launchVersion == 3 * 65536 && u.console.records.size() == 2);

    // Adında "update" yazan ama aslında base olan paket önce kurulur.
    World s;
    s.put("a/base", update(kA, 65536));
    s.put("a/update", base(kA));
    Queue swapped;
    swapped.games = {game(kA, "a")};
    CHECK(s.go(swapped) == QueueStop::Finished && s.order() == (std::vector<std::uint64_t>{kA, kA + 0x800}));
}

// Bozuk paket "disk çıktı mı" beklemesini başlatmaz; okunamayan paket başlatır.
void testDriveQuestion() {
    Queue queue;
    World w;
    w.disk["a/base"] = pattern(1000, 1);
    queue.games = {{.baseId = kA, .name = "a", .jobs = {job(JobKind::Base, "a/base")}}};
    int asked = 0;
    auto hooks = w.hooks();
    hooks.driveLost = [&] {
        ++asked;
        return w.unplugged;
    };
    QueueControl control;
    Queue bad = queue;
    CHECK(w.go(bad, hooks, control) == QueueStop::Finished && asked == 0);
    CHECK(bad.games[0].jobs[0].failure.reason == Reason::BadPackage);
    w.unplugged = true;
    CHECK(w.go(queue, hooks, control) == QueueStop::DriveLost && asked == 1);
    CHECK(queue.games[0].jobs[0].state == JobState::Waiting);
}

void testFormats05() {
    // Bir oyun XCI base + NSZ update: sıra ve sonuç NSP ile aynı.
    Queue queue;
    World w;
    const auto card = [] {
        auto title = base(kA);
        title.contents[0].data = cardPattern(40'000, 1);
        return title;
    }();
    w.disk["a/base"] = makeXci(compressed(titleFiles({card})));
    w.disk["a/update"] = makeNsp(compressed(titleFiles({update(kA, 65536)}), {.blockExponent = 14}));
    queue.games = {game(kA, "a")};
    queue.games[0].jobs[0].package = core::PackageKind::Xcz;
    queue.games[0].jobs[1].package = core::PackageKind::Nsz;
    const auto old = queue;
    {
        FakeTarget target(w.console);
        QueueControl control;
        CHECK(checkQueue(queue, target, control, w.hooks()) == QueueStop::Finished);
        CHECK(queue.games[0].jobs[0].gameCard && !queue.games[0].jobs[1].gameCard);
    }
    CHECK(w.go(queue) == QueueStop::Finished && w.order() == (std::vector<std::uint64_t>{kA, kA + 0x800}));

    // 0.5.0 kaydında NSP olmayanlar "hatalı" duruyor: yeni sürüm onları yeniden dener.
    Queue saved = old;
    saved.games.push_back(game(kB, "b"));
    saved.games[0].jobs[0].state = JobState::Failed;
    saved.games[0].jobs[1].state = JobState::Skipped;
    saved.games[0].jobs[1].skip = SkipReason::BaseFailed;
    saved.games[1].jobs[0].state = JobState::Failed;
    std::string text = serializeQueue(saved);
    CHECK(countJobs(*parseQueue(text)).waiting == 1); // yeni kayıtta hata hatadır
    const auto at = text.find("\"format\": 3");
    CHECK(at != std::string::npos);
    const auto back = parseQueue(text.replace(at, 11, "\"format\": 1"));
    CHECK(back && back->games[0].jobs[0].state == JobState::Waiting && back->games[0].jobs[1].state == JobState::Waiting);
    CHECK(back && back->games[1].jobs[0].state == JobState::Failed);
}

void testFailures() {
    Queue queue;
    World w = threeGames(queue);
    w.putBroken("a/base", base(kA));
    w.disk["b/update"] = {1, 2, 3};
    CHECK(w.go(queue) == QueueStop::Finished);
    CHECK(queue.games[0].jobs[0].failure.reason == Reason::HashMismatch);
    CHECK(queue.games[0].jobs[1].skip == SkipReason::BaseFailed && queue.games[0].jobs[2].skip == SkipReason::BaseFailed);
    CHECK(queue.games[1].jobs[0].state == JobState::Installed && queue.games[1].jobs[1].failure.reason == Reason::BadPackage);
    CHECK(w.order() == (std::vector<std::uint64_t>{kB, kC, kC + 0x800}) && w.console.placeholders.empty());
    // Onarılan paketle yeniden deneme yalnız kalanları kurar.
    w.put("a/base", base(kA));
    retryFailed(queue);
    CHECK(countJobs(queue).waiting == 4 && w.go(queue) == QueueStop::Finished && w.console.records.size() == 6);

    // Base konsolda yüklüyse diskteki base'in bozuk olması update'i engellemez.
    Queue installed;
    World i = threeGames(installed);
    Queue first;
    first.games = {{.baseId = kA, .name = "a", .jobs = {job(JobKind::Base, "a/base")}}};
    CHECK(i.go(first) == QueueStop::Finished);
    i.disk["a/base"] = {1, 2, 3};
    installed.games.resize(1);
    CHECK(i.go(installed) == QueueStop::Finished && installed.games[0].jobs[0].state == JobState::Failed);
    CHECK(installed.games[0].jobs[1].state == JobState::Installed);

    // Sistem reddederse kod saklanır, sıradaki oyuna geçilir.
    Queue refused;
    World r = threeGames(refused);
    r.console.failAt = "pushRecord";
    CHECK(r.go(refused) == QueueStop::Finished && countJobs(refused).failed == 3 && countJobs(refused).skipped == 4);
    CHECK(refused.games[2].jobs[0].failure.rc == FakeTarget::kError && r.console.contents.empty() && r.console.placeholders.empty());
}

void testControls() {
    // Atla: yalnız o oyunun kalanı.
    Queue queue;
    World w = threeGames(queue);
    QueueControl control;
    auto hooks = w.hooks();
    std::uint64_t lastDone = 0;
    QueueProgress last;
    hooks.progress = [&](const QueueProgress& p) {
        CHECK(p.done >= lastDone && p.done <= p.total);
        lastDone = p.done;
        last = p;
        control.skip(2); // sırası gelmeyen oyunu etkilemez
        if (p.game == 1 && p.job == 1) control.skip(1);
    };
    // c atlanmasın: skip(2) yalnız oyun 2 sürerken geçerli, orada çağırma.
    auto inner = hooks.progress;
    hooks.progress = [&, inner](const QueueProgress& p) {
        if (p.game != 2) inner(p); else last = p;
    };
    CHECK(w.go(queue, hooks, control) == QueueStop::Finished);
    CHECK(queue.games[1].jobs[0].state == JobState::Installed && queue.games[1].jobs[1].skip == SkipReason::User);
    CHECK(countJobs(queue).installed == 6 && last.done == last.total && w.console.placeholders.empty());

    // İptal: süren iş bekler kalır, sonra sürer.
    Queue stopped;
    World c = threeGames(stopped);
    QueueControl cancel;
    hooks = c.hooks();
    hooks.progress = [&](const QueueProgress& p) {
        if (p.game == 1 && p.jobDone > 0) cancel.cancel();
    };
    CHECK(c.go(stopped, hooks, cancel) == QueueStop::Cancelled && countJobs(stopped).installed == 3);
    CHECK(stopped.games[1].jobs[0].state == JobState::Waiting && c.console.placeholders.empty());
    CHECK(c.go(stopped) == QueueStop::Finished && c.order() == kAll);

    // Duraklat: o sırada hiçbir şey yazılmaz.
    Queue paused;
    World p = threeGames(paused);
    QueueControl pause;
    hooks = p.hooks();
    std::atomic<int> calls{0};
    std::atomic<bool> resumed{false};
    hooks.progress = [&](const QueueProgress& progress) {
        ++calls;
        resumed = resumed || progress.resumed;
        if (calls == 4) pause.setPaused(true);
    };
    std::thread worker([&] { CHECK(p.go(paused, hooks, pause) == QueueStop::Finished); });
    while (!pause.paused()) std::this_thread::yield();
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    CHECK(calls == 4 && !resumed);
    pause.setPaused(false);
    worker.join();
    CHECK(resumed && p.order() == kAll);
    // Duraklatılmışken iptal ve disk kopması beklemez.
    for (const bool drive : {false, true}) {
        Queue q;
        World x = threeGames(q);
        QueueControl k;
        k.setPaused(true);
        std::thread stopper([&] {
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
            drive ? k.loseDrive() : k.cancel();
        });
        CHECK(x.go(q, x.hooks(), k) == (drive ? QueueStop::DriveLost : QueueStop::Cancelled));
        stopper.join();
        CHECK(x.console.records.empty() && x.console.placeholders.empty() && countJobs(q).waiting == 7);
    }
}

void testUnplug() {
    // Her okuma anında kopar; geri gelince kalan tamamlanır, hiçbir şey hatalı sayılmaz.
    for (int at = 1; at < 200; at += 7) {
        Queue queue;
        World w = threeGames(queue);
        QueueControl control;
        auto hooks = w.hooks();
        int reads = 0;
        const auto open = hooks.open;
        hooks.open = [&, open](const Job& j) -> core::ReadAt {
            return [&, read = open(j)](std::uint64_t offset, void* out, std::size_t size) {
                w.unplugged = w.unplugged || ++reads == at;
                return read(offset, out, size);
            };
        };
        const auto stop = w.go(queue, hooks, control);
        CHECK(stop == (w.unplugged ? QueueStop::DriveLost : QueueStop::Finished));
        CHECK(countJobs(queue).failed == 0 && w.console.placeholders.empty());
        w.unplugged = false;
        CHECK(w.go(queue) == QueueStop::Finished && w.order() == kAll);
    }
}

void testResume() {
    // Uygulama herhangi bir kayıttan sonra kapanır; dosyadan sürdürülür.
    const auto dir = std::filesystem::temp_directory_path() / ("kuyruk-" + std::to_string(getpid()));
    std::filesystem::create_directory(dir);
    const std::string file = (dir / "kuyruk.json").string();
    for (int cut = 0; cut < 7; ++cut) {
        Queue queue;
        World w = threeGames(queue);
        queue.internal = true;
        CHECK(platform::saveQueue(file, queue));
        QueueControl control;
        auto hooks = w.hooks();
        hooks.changed = [&](const Queue& q) {
            if (++w.saves <= cut) {
                platform::saveQueue(file, q);
            } else {
                control.cancel(); // bu iş bitti ama kaydı yazılamadan kapandı
            }
        };
        w.go(queue, hooks, control);
        auto loaded = platform::loadQueue(file);
        CHECK(loaded && loaded->driveId == "disk-1" && loaded->internal && loaded->games.size() == 3);
        if (!loaded) continue;
        CHECK(countJobs(*loaded).installed == static_cast<std::size_t>(cut));
        CHECK(w.go(*loaded) == QueueStop::Finished && w.order() == kAll); // iki kez kurulan yok
        CHECK(countJobs(*loaded).waiting == 0 && countJobs(*loaded).failed == 0);
    }
    // Kayıt değiştirilirken elektrik gitti: yalnız .tmp kaldı.
    std::filesystem::rename(file, file + ".tmp");
    CHECK(platform::loadQueue(file));
    platform::writeTextFile(file, "{\"format\":1,");
    CHECK(!platform::loadQueue(file)); // yarım dosya çökertmez
    platform::removeQueue(file);
    CHECK(std::filesystem::is_empty(dir));
    std::filesystem::remove(dir); // boş test klasörü

    Queue queue;
    threeGames(queue);
    queue.games[0].name = "Bozuk \xFF ad \"tırnak\"";
    queue.games[1].jobs[0].failure = {Step::Register, Reason::System, 0x234A02, "abc.nca"};
    queue.games[1].jobs[0].state = JobState::Failed;
    queue.games[2].removed = true;
    const auto back = parseQueue(serializeQueue(queue));
    CHECK(back && back->games.size() == 2 && back->games[1].jobs[0].failure.rc == 0x234A02);
    CHECK(back && back->games[1].jobs[0].failure.step == Step::Register && back->games[0].jobs[2].kind == JobKind::Dlc);
    for (const char* bad : {"", "[]", "{}", "{\"format\":2}", "{\"format\":1,\"drive\":\"a\",\"internal\":false,\"games\":[1]}"}) {
        CHECK(!parseQueue(bad));
    }
    std::string text = serializeQueue(queue);
    const auto at = text.find("\"kind\": 1");
    CHECK(at != std::string::npos);
    CHECK(!parseQueue(text.replace(at, 9, "\"kind\": 9")));
}

} // namespace

// Kaldırma: "oldu" denip silinmeyen oyun ekranda kaldırıldı görünmemeli.
void testRemoval() {
    struct Console {
        std::vector<MetaKey> parts{{kA, 0, kApplication}, {kA + 0x800, 65536, kPatch}, {kA + 0x1001, 0, kAddOn}};
        Rc system = 0;           // sistemin yanıtı
        std::size_t deletes = 0; // sistemin gerçekten sildiği
        int late = -1;           // kaçıncı beklemede bitirir
        Rc readError = 0;
        Rc partError = 0;        // update silinemez
        bool lies = false;       // doğrudan silme de "oldu" der, silmez
        Rc recordError = 0;
        int drops = 0, waits = 0, direct = 0;
        RemovalResult run() {
            return removeGame({
                .askSystem = [this] { parts.erase(parts.begin(), parts.begin() + static_cast<std::ptrdiff_t>(deletes)); return system; },
                .remaining = [this](std::vector<MetaKey>& out) { out = parts; return readError; },
                .removePart = [this](const MetaKey& key) -> Rc {
                    ++direct;
                    if (key.type == kPatch && partError) return partError;
                    if (!lies) std::erase(parts, key);
                    return 0;
                },
                .dropRecord = [this] { ++drops; return recordError; },
                .wait = [this] { if (++waits == late) parts.clear(); },
            });
        }
    };
    Console normal{.deletes = 3};
    CHECK(normal.run().ok() && normal.direct == 0 && normal.drops == 0 && normal.waits == 0);
    Console nothing; // sistem 0 döner, hiçbir şey silmez
    const auto cleaned = nothing.run();
    CHECK(cleaned.ok() && cleaned.direct == 3 && nothing.parts.empty() && nothing.drops == 1);
    Console baseOnly{.deletes = 1}; // update ve DLC kalmış
    CHECK(baseOnly.run().direct == 2 && baseOnly.parts.empty());
    Console slow{.late = 2};
    CHECK(slow.run().ok() && slow.direct == 0 && slow.waits == 2);
    Console unknown{.system = kNoApplicationRecord, .recordError = kNoApplicationRecord}; // ns'in kaydı yok, içerik duruyor
    CHECK(unknown.run().ok() && unknown.parts.empty());
    Console refused{.system = 0x1234}; // reddedince zorlanmaz
    const auto no = refused.run();
    CHECK(!no.ok() && no.error == 0x1234 && no.left == 3 && refused.direct == 0 && refused.drops == 0 && refused.parts.size() == 3);
    Console partly{.partError = 0x55};
    const auto some = partly.run();
    CHECK(!some.ok() && some.error == 0x55 && some.left == 1 && some.direct == 2 && partly.drops == 0);
    Console lying{.lies = true};
    const auto still = lying.run();
    CHECK(!still.ok() && still.error == 0 && still.left == 3 && lying.drops == 0);
    Console blind{.deletes = 3, .readError = 0x77}; // denetlenemedi: başarılı denmez
    CHECK(!blind.run().ok());
}

// Bir pakette çıkan istisna yalnız onu düşürür. Eskiden 17 oyunluk kuyrukta uygulama kapanırdı.
void testUnexpected() {
    enum class At { ReadFirst, ReadThread, ReaderStart, DecoderStart, Hasher, Create, Write };
    struct Fragile : FakeTarget {
        using FakeTarget::FakeTarget;
        At at{};
        std::atomic<bool> armed{false};
        void fire(At here) { if (armed && at == here) throw std::runtime_error("patladı"); }
        std::unique_ptr<Hasher> hasher() override { fire(At::Hasher); return FakeTarget::hasher(); }
        void onWorkerThread(int index) override { fire(index ? At::DecoderStart : At::ReaderStart); }
        Rc createPlaceholder(const ContentId& id, std::uint64_t size, Placeholder& out) override {
            fire(At::Create);
            return FakeTarget::createPlaceholder(id, size, out);
        }
        Rc write(const Placeholder& p, std::uint64_t offset, const void* data, std::size_t size) override {
            fire(At::Write);
            return FakeTarget::write(p, offset, data, size);
        }
    };
    constexpr std::size_t kGames = 17, kBad = 8;
    for (const bool installing : {false, true}) {
        for (const auto at : {At::ReadFirst, At::ReadThread, At::ReaderStart, At::DecoderStart, At::Hasher, At::Create, At::Write}) {
            if (!installing && (at == At::ReadThread || at == At::ReaderStart)) {
                continue; // denetimde küçük dosya thread açmadan okunur
            }
            World w;
            Queue queue;
            for (std::size_t i = 0; i < kGames; ++i) {
                const std::uint64_t id = kA + i * 0x10000;
                const std::string name = "oyun" + std::to_string(i);
                w.disk[name + "/base"] = makeNsp(compressed(titleFiles({base(id)})));
                w.put(name + "/update", update(id, 65536));
                queue.games.push_back(game(id, name));
            }
            Fragile target(w.console);
            target.at = at;
            bool phase = !installing; // denetimde mi, yüklemede mi patlasın
            auto hooks = w.hooks();
            hooks.open = [&, open = w.hooks().open](const Job& job) -> core::ReadAt {
                const bool bad = phase && job.path == "oyun" + std::to_string(kBad) + "/base";
                target.armed = bad;
                return [&, bad, read = open(job), caller = std::this_thread::get_id(), calls = std::make_shared<std::atomic<int>>(0)](std::uint64_t offset, void* out, std::size_t size) {
                    const int call = ++*calls;
                    if (bad && ((at == At::ReadFirst && call == 1) || (at == At::ReadThread && std::this_thread::get_id() != caller))) throw std::bad_alloc();
                    return read(offset, out, size);
                };
            };
            QueueControl control;
            CHECK(checkQueue(queue, target, control, hooks) == QueueStop::Finished);
            phase = true;
            target.armed = false;
            CHECK(runQueue(queue, target, control, hooks) == QueueStop::Finished);
            const auto counts = countJobs(queue);
            const auto& job = queue.games[kBad].jobs[0];
            CHECK(job.state == JobState::Failed && job.failure.reason == Reason::Unexpected && !job.failure.content.empty());
            CHECK(queue.games[kBad].jobs[1].skip == SkipReason::BaseFailed);
            CHECK(counts.installed == (kGames - 1) * 2 && counts.failed == 1 && counts.waiting == 0);
            CHECK(w.console.placeholders.empty() && w.console.records.size() == (kGames - 1) * 2);
            const auto loaded = parseQueue(serializeQueue(queue)); // yeni neden kayıttan da okunur
            CHECK(loaded && loaded->games[kBad].jobs[0].failure.reason == Reason::Unexpected);
        }
    }
}

void testCrash() {
    char buffer[64];
    const std::uint64_t places[]{0, 0x1A2B3C, 0xFF};
    const auto size = platform::writeCrash(buffer, "a/oyun.nsp", 0x101, places);
    const auto crash = platform::parseCrash({buffer, size});
    CHECK(crash && crash->package == "a/oyun.nsp" && crash->code == "101 0 1A2B3C FF");
    CHECK(platform::writeCrash(std::span(buffer, 8), "a/oyun.nsp", 1, places) == 7 && !platform::parseCrash("a/oyun"));
    CHECK(!platform::parseCrash("") && !platform::parseCrash("x\n") && platform::parseCrash("\n4A8")->package.empty());

    // Geçen sefer çöken paket açılmaz bile; oyunu atlanır, diğerleri yüklenir.
    Queue queue;
    World w = threeGames(queue);
    auto hooks = w.hooks();
    int opened = 0;
    hooks.open = [&, open = w.hooks().open](const Job& job) { opened += job.path == "b/base"; return open(job); };
    hooks.blocked = [](const Job& job) { return job.path == "b/base"; };
    QueueControl control;
    CHECK(w.go(queue, hooks, control) == QueueStop::Finished && opened == 0);
    CHECK(queue.games[1].jobs[0].failure.reason == Reason::Crashed && queue.games[1].jobs[1].skip == SkipReason::BaseFailed);
    CHECK((w.order() == std::vector<std::uint64_t>{kA, kA + 0x800, kA + 0x1001, kC, kC + 0x800}));
    hooks.blocked = {};
    retryFailed(queue);
    CHECK(w.go(queue, hooks, control) == QueueStop::Finished && countJobs(queue).installed == 7);
}

void testQueue() {
    testCrash();
    testUnexpected();
    testRemoval();
    testBuild();
    testOrder();
    testCheck();
    testPatchLast();
    testDriveQuestion();
    testFormats05();
    testFailures();
    testControls();
    testUnplug();
    testResume();
}
