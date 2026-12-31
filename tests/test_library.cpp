#include "core/container.hpp"
#include "core/alert_settings.hpp"
#include "core/file_name.hpp"
#include "core/game_list.hpp"
#include "core/game_view.hpp"
#include "core/library.hpp"
#include "core/matching.hpp"
#include "platform/directory_reader.hpp"
#include "platform/file_ops.hpp"
#include "platform/patch_copy.hpp"
#include "platform/scanner.hpp"
#include "platform/text_file.hpp"
#include "platform/title_names.hpp"
#include "platform/package_reader.hpp"
#include "install/installer.hpp"
#include "tests/check.hpp"
#include "tests/fake_target.hpp"
#include "tests/tests.hpp"

#include <sys/stat.h>
#include <zlib.h>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <unistd.h>

using namespace core;
// Konsoldaki USB sürücüsü (libusbhsfs, FatFs) fstat'ı desteklemez. Burada da
// desteklenmez ki ona dayanan kod testlerden geçmesin.
extern "C" int fstat(int, struct stat*) {
    errno = ENOSYS;
    return -1;
}

namespace fs = std::filesystem;

namespace {

std::string pfs0(const std::vector<std::string>& names, bool hfs = false) {
    std::string strings, table;
    const auto u32 = [](std::uint32_t v) { return std::string(reinterpret_cast<const char*>(&v), 4); };
    const auto u64 = [](std::uint64_t v) { return std::string(reinterpret_cast<const char*>(&v), 8); };
    for (std::size_t i = 0; i < names.size(); ++i) {
        table += u64(0) + u64(1) + u32(static_cast<std::uint32_t>(strings.size()));
        table.resize((i + 1) * (hfs ? 0x40 : 0x18));
        strings += names[i] + '\0';
    }
    return (hfs ? "HFS0" : "PFS0") + u32(static_cast<std::uint32_t>(names.size())) +
           u32(static_cast<std::uint32_t>(strings.size())) + u32(0) + table + strings + "x";
}

std::string xci(const std::vector<std::string>& names, std::size_t keyArea) {
    std::string out(keyArea + 0x200, '\0');
    std::memcpy(out.data() + keyArea + 0x100, "HEAD", 4);
    const std::uint64_t root = 0x200;
    std::memcpy(out.data() + keyArea + 0x130, &root, 8);
    std::string partitions = pfs0({"secure"}, true);
    partitions.pop_back();
    return out + partitions + pfs0(names, true);
}

ReadAt reader(const std::string& data) {
    return [&data](std::uint64_t offset, void* out, std::size_t size) {
        if (offset > data.size() || size > data.size() - offset) return false;
        std::memcpy(out, data.data() + offset, size);
        return true;
    };
}

void put(const fs::path& path, const std::string& data) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << data;
}

void testTitles() {
    CHECK(titleType(0x0100000000010000) == TitleType::Base);
    CHECK(titleType(0x0100000000010800) == TitleType::Update);
    CHECK(titleType(0x0100000000011001) == TitleType::Dlc);
    CHECK(baseTitleId(0x0100000000010800) == 0x0100000000010000);
    CHECK(baseTitleId(0x0100000000011001) == 0x0100000000010000);
    CHECK(baseTitleId(0x01006A800016F065) == 0x01006A800016E000);
    CHECK(formatTitleId(0x0100ABCDEF000800) == "0100ABCDEF000800");
    CHECK(!parseTitleId("0100ABCDEF00080"));
    CHECK(!parseTitleId("ABCDEF0123456789"));

    const auto a = parseName("Zelda [01007EF00011E800][v196608].nsp");
    CHECK(a.titleId == 0x01007EF00011E800 && a.version == 196608U);
    const auto b = parseName("Zelda v1.0.2 (USA) [01007ef00011e000][v0].xci");
    CHECK(b.titleId == 0x01007EF00011E000 && b.version == 0U);
    CHECK(parseName("tears of the kingdom nsp v1.0").version == std::nullopt);
    CHECK(parseName("Oyun v2.nsp").version == std::nullopt); // tahmin edilmez
    CHECK(parseName("Oyun_0100000000010000_v65536.nsp").version == 65536U);
    CHECK(parseName("a [0100000000010000] [0100000000020000].nsp").conflicting);
    CHECK(!parseName("a [0100000000010000] [0100000000010000].nsp").conflicting);
    CHECK(parseName("a [v99999999999].nsp").version == std::nullopt); // taşma

    CHECK(displayName("Zelda  [01007EF00011E000][v0].nsp") == "Zelda");
    CHECK(displayName("Şarkı_Oyunu [x] (TR).xcz") == "Şarkı Oyunu (TR)");
    CHECK(displayName("[0100000000010000].nsp").empty());
}

void testContainers() {
    const std::string tik = "010000000001080000000000000000ff.tik";
    const auto nsp = pfs0({"a.nca", tik});
    const auto files = listContainer(reader(nsp));
    CHECK(files && files->size() == 2 && (*files)[1].name == tik);
    CHECK(files && ticketTitleIds(*files) == std::vector<std::uint64_t>{0x0100000000010800});
    for (const std::size_t keyArea : {std::size_t{0}, std::size_t{0x1000}}) {
        const std::string image = xci({"b.nca", tik}, keyArea);
        const auto card = listContainer(reader(image));
        CHECK(card && card->size() == 2 && (*card)[0].name == "b.nca");
    }
    // Bazı araçlar içerik adlarını büyük harfle yazar; arama küçük harfle yapılır.
    const std::string upper = pfs0({"0100ABCDEF.NCA", "010000000001080000000000000000FF.TIK"});
    const auto lowered = listContainer(reader(upper));
    CHECK(lowered && (*lowered)[0].name == "0100abcdef.nca" && ticketTitleIds(*lowered).size() == 1);
    const std::string empty;
    const std::string junk(0x200, 'z');
    CHECK(!listContainer(reader(empty)));
    CHECK(!listContainer(reader(junk)));
    // Bozuk başlıklar: dev sayılar ve kesik tablo bellek ya da sınır aşmamalı.
    std::string bad = nsp;
    bad[7] = '\x7f';
    CHECK(!listContainer(reader(bad)));
    bad = nsp.substr(0, 0x20);
    CHECK(!listContainer(reader(bad)));
    bad = nsp;
    bad[0x23] = '\x7f'; // ad konumu tablo dışında
    CHECK(!listContainer(reader(bad)));
}

Package named(std::string path, std::uint64_t size = 1) {
    Package p;
    p.path = std::move(path);
    p.size = size;
    p.kind = packageKindFromName(p.path);
    identify(p, {});
    return p;
}

void testGrouping() {
    Package mixed;
    mixed.path = "paket.nsp";
    identify(mixed, {0x0100000000010800, 0x0100000000010000});
    CHECK(mixed.titleId == 0x0100000000010000 && mixed.source == IdSource::Ticket);
    Package two;
    two.path = "iki.nsp";
    identify(two, {0x0100000000010000, 0x0100000000020000});
    CHECK(two.problem == Problem::Conflicting);

    const auto lib = buildLibrary({
        named("Oyun 10 [0100000000030000][v0].nsp", 5),
        named("x/Oyun 2 [0100000000010800][v65536].nsp", 10),
        named("Oyun 2 [0100000000010800][v196608].nsz", 20),
        named("Oyun 2 [0100000000010000][v0].nsp", 100),
        named("Oyun 2 DLC [0100000000011001][v0].nsp", 3),
        named("Oyun 2 DLC [0100000000011001][v65536].nsp", 4),
        named("bilinmeyen.nsp"),
    });
    CHECK(lib.games.size() == 2 && lib.unrecognized.size() == 1);
    if (lib.games.size() == 2) {
        const Game& game = lib.games[0];
        CHECK(game.name == "Oyun 2" && game.baseId == 0x0100000000010000);
        CHECK(game.updates.size() == 2 && lib.packages[game.updates[0]].version == 196608U);
        CHECK(game.dlcs.size() == 1 && lib.packages[game.dlcs[0]].version == 65536U);
        CHECK(game.size == 124 && !game.updateUncertain);
    }
    const auto unsure = buildLibrary({named("a [0100000000010800].nsp"), named("b [0100000000010800][v65536].nsp")});
    CHECK(unsure.games.size() == 1 && unsure.games[0].updateUncertain && unsure.games[0].bases.empty());
    CHECK(unsure.packages[unsure.games[0].updates[0]].version == 65536U);
}

void testCache() {
    auto known = named("Klasör/Oyun [0100000000010800][v65536].nsp", 42);
    known.mtime = -5;
    auto broken = named("x.nsp");
    broken.problem = Problem::Unreadable;
    const auto text = serializeCache({known, broken});
    const auto cache = parseCache(text);
    CHECK(cache.size() == 2);
    const auto* hit = findUnchanged(cache, known);
    CHECK(hit && hit->titleId == known.titleId && hit->version == 65536U && hit->mtime == -5);
    CHECK(!findUnchanged(cache, broken)); // okunamayan yeniden denenir
    auto changed = known;
    changed.mtime = 6;
    CHECK(!findUnchanged(cache, changed));
    CHECK(parseCache(text.substr(0, text.size() - 1)).size() == 1); // yarım satır
    CHECK(parseCache("başka\n1\t2").empty());
    CHECK(parseCache(serializeCache({}) + "1\t2\n9\t9\t99\t1\t0\t-\t0\t0\ta\n").empty());
}

void testNames() {
    CHECK(checkFileName("Şarkı Oyunu [v0]") == NameError::None);
    CHECK(checkFileName("") == NameError::Empty && checkFileName("  ") == NameError::Empty);
    CHECK(checkFileName("a/b") == NameError::BadCharacter && checkFileName("a\nb") == NameError::BadCharacter);
    CHECK(checkFileName("a.") == NameError::BadEnding && checkFileName("..") == NameError::BadEnding);
    std::string turkish;
    for (int i = 0; i < 255; ++i) turkish += "ş";
    CHECK(checkFileName(turkish) == NameError::None);
    CHECK(checkFileName(turkish + "a") == NameError::TooLong);
    CHECK(splitPackageName("a.b.NSP", false).stem == "a.b" && splitPackageName("a.b.NSP", false).extension == ".NSP");
    CHECK(splitPackageName("a.nsp", true).extension.empty());
    CHECK(isSameOrInside("ums0:/A/b", "ums0:/a") && !isSameOrInside("ums0:/ab", "ums0:/a"));
    CHECK(isSameOrInside("ums0:/a", "ums0:/"));
    // exFAT Türkçe harflerde de büyük/küçük ayırmaz; ı ile i ise ayrı harftir.
    CHECK(isSameOrInside("ums0:/ÇİLEK/ş", "ums0:/çİlek") && isSameOrInside("ums0:/ğüşöž", "ums0:/ĞÜŞÖŽ"));
    CHECK(!isSameOrInside("ums0:/ı", "ums0:/i") && !isSameOrInside("ums0:/ç", "ums0:/ğ"));
    // Silme ve taşıma koruması; bu işlev diske dokunmaz.
    CHECK(isModifiablePath("ums0:/a") && isModifiablePath("ums0:/a/b..c"));
    CHECK(!isModifiablePath("ums0:/") && !isModifiablePath("/") && !isModifiablePath("") && !isModifiablePath("a/b"));
    CHECK(!isModifiablePath("ums0:/a/..") && !isModifiablePath("ums0:/../a") && !isModifiablePath("ums0:/./a"));
}

// Her test yalnız burada açılan klasörün içinde çalışır.
fs::path tempDir() {
    std::string pattern = (fs::temp_directory_path() / "yukleyici-XXXXXX").string();
    const char* made = mkdtemp(pattern.data());
    if (!made) {
        std::cerr << "geçici klasör açılamadı\n";
        std::exit(1);
    }
    return made;
}

void testFileOps() {
    const fs::path dir = tempDir();
    std::atomic<bool> cancel{false};
    put(dir / "a/1.nsp", "12345");
    put(dir / "a/._1.nsp", "x");
    put(dir / "a/ic/2.nsp", "123");
    put(dir / "b.nsp", "bb");
    const auto at = [&dir](const char* name) { return (dir / name).string(); };

    const auto size = platform::measureTree(at("a"), true, cancel);
    CHECK(size.error == 0 && size.files == 3 && size.dirs == 2 && size.bytes == 9);

    CHECK(platform::renamePath(at("b.nsp"), at("a/1.nsp")) == EEXIST); // üzerine yazmaz
    CHECK(fs::file_size(dir / "a/1.nsp") == 5 && fs::exists(dir / "b.nsp"));
    CHECK(platform::renamePath(at("a"), at("a/ic/a")) == EINVAL);
    CHECK(platform::renamePath(at("yok"), at("c")) == ENOENT);
    CHECK(platform::renamePath(at("b.nsp"), at("a/b.nsp")) == 0 && fs::exists(dir / "a/b.nsp"));

    put(dir / "a/çilek.nsp", "c"); // yalnız harf büyüklüğü değişir
    CHECK(platform::renamePath(at("a/çilek.nsp"), at("a/Çilek.nsp")) == 0 && platform::renamePath(at("a/Çilek.nsp"), at("a/2")) == 0);
    CHECK(platform::removeTree(at("a/2"), false, cancel).removed == 1);

    cancel = true;
    CHECK(platform::removeTree(at("a"), true, cancel).cancelled && fs::exists(dir / "a/1.nsp"));
    cancel = false;
    const auto removed = platform::removeTree(at("a"), true, cancel);
    CHECK(removed.error == 0 && removed.removed == 6 && !fs::exists(dir / "a"));
    CHECK(platform::removeTree(at("yok"), false, cancel).error == ENOENT);
    CHECK(fs::is_empty(dir) && rmdir(dir.c_str()) == 0);
}

// Yalnız kendi geçici klasöründe siler. Kök koruması burada denenmez: hatalı
// olsaydı bilgisayarın diski silinirdi; isModifiablePath ayrıca sınanır.
void testBulkFiles() {
    const fs::path dir = tempDir();
    std::atomic<bool> cancel{false};
    for (const char* name : {"oyun/Zelda.nsp", "oyun/ek/zelda dlc.nsp", "Zelda Arşiv/not.txt", "Zelda Arşiv/Zelda 2.nsp", "b.nsp", "Zelda.nsp", "._zelda"}) {
        put(dir / name, "12345");
    }
    const auto at = [&dir](const char* name) { return (dir / name).string(); };
    const auto zelda = [](const std::string& name) { return matchesSearch(name, "ZELDA"); };
    const auto find = [&](const char* folder, std::size_t limit) { return platform::findFiles(dir.string(), folder, zelda, limit, cancel); };

    const auto all = find("", 100);
    std::set<std::string> paths;
    for (const auto& file : all.files) paths.insert(file.path);
    CHECK(paths == std::set<std::string>({"oyun/Zelda.nsp", "oyun/ek/zelda dlc.nsp", "Zelda Arşiv", "Zelda Arşiv/Zelda 2.nsp", "Zelda.nsp"}));
    CHECK(!all.more && !all.error && all.failedFolders == 0);
    CHECK(find("oyun", 100).files.size() == 2 && find("", 5).files.size() == 5 && !find("", 5).more);
    CHECK(find("", 2).files.size() == 2 && find("", 2).more && find("yok", 5).error == ENOENT);
    cancel = true;
    CHECK(find("", 100).cancelled);
    cancel = false;

    CHECK(shortName("kısa.nsp", 8) == "kısa.nsp" && shortName("Şöğüş İçin Uzun Ad.nsp", 12) == "Şöğüş …d.nsp");
    const PathSet selected({"Zelda ARŞİV", "Ç", "b.nsp", "ums0:/x/y"});
    CHECK(selected.covers("ç") && selected.covers("ç/a/b") && selected.coversParent("ç/a/b") && !selected.coversParent("ç") && !selected.covers("ça"));
    CHECK(selected.covers("B.NSP") && !selected.covers("b.nsp2") && selected.coversParent("ums0:/x/y/z") && !selected.covers("ums0:/x"));

    const std::vector<platform::Target> targets{{at("oyun"), true}, {at("yok.nsp"), false}, {at("b.nsp"), false}, {at("Zelda Arşiv"), true}};
    CHECK(platform::measureAll(targets, cancel).error == ENOENT);
    const auto size = platform::measureAll({targets[0], targets[2], targets[3]}, cancel);
    CHECK(size.error == 0 && size.files == 5 && size.dirs == 3 && size.bytes == 25);
    cancel = true;
    CHECK(platform::measureAll({targets[2]}, cancel).error == ECANCELED);
    const auto stopped = platform::removeAll(targets, cancel);
    CHECK(stopped.cancelled && stopped.done == 0 && fs::exists(dir / "b.nsp") && fs::exists(dir / "oyun/Zelda.nsp"));
    cancel = false;
    std::size_t last = 0;
    const auto removed = platform::removeAll(targets, cancel, [&last](std::size_t target, std::uint64_t) { last = target; });
    CHECK(removed.done == 3 && removed.removed == 8 && last == 4 && !removed.cancelled); // silinemeyen ötekileri durdurmaz
    CHECK(removed.failed.size() == 1 && removed.failed[0].first == at("yok.nsp") && removed.failed[0].second == ENOENT);
    CHECK(std::distance(fs::directory_iterator(dir), {}) == 2 && fs::remove(dir / "Zelda.nsp") && fs::remove(dir / "._zelda")); // seçilmeyenler duruyor
    CHECK(rmdir(dir.c_str()) == 0);
}

void testPatches() {
    CHECK(patchTitleId("01007EF00011E000") == 0x01007EF00011E000);
    CHECK(patchTitleId("Zelda Türkçe Yama [01007ef00011e800][v65536]") == 0x01007EF00011E000); // update kimliği
    CHECK(patchTitleId("Zelda Türkçe Yama") == 0 && patchTitleId("01007EF00011F001") == 0x01007EF00011F001);
    CHECK(patchGameId(0x01007EF00011F001) == 0x01007EF00011E000 && patchGameId(0x01007EF00011E002) == 0x01007EF00011E000);
    CHECK(patchGameId(0x01007EF00011E000) == 0x01007EF00011E000);
    CHECK(patchTitleIdFromPath("Yama/Zelda [01007EF00011E800]/Türkçe") == 0x01007EF00011E000);
    CHECK(patchTitleIdFromPath("0100000000010000/x/[01007EF00011E000]") == 0x01007EF00011E000 && patchTitleIdFromPath("a/b") == 0);
    CHECK(patchTitleId("0100000000001000") == 0 && patchTitleId("4200000000000010") == 0); // sistem

    const fs::path dir = tempDir();
    const fs::path disk = dir / "disk";
    const fs::path sd = dir / "sd/atmosphere/contents/01007EF00011E000";
    std::atomic<bool> cancel{false};
    const fs::path zelda = disk / "Yamalar/Zelda/atmosphere/contents/01007EF00011E000";
    put(zelda / "romfs/Message/tr.bin", std::string(3000000, 'x'));
    put(zelda / "romfs/.gizli", "g");
    put(zelda / "romfs/._tr.bin", "macOS");
    put(zelda / "romfs/icerik.nsp", "oyunun kendi verisi");
    put(zelda / "exefs.nsp", "yama");
    put(zelda / "okubeni.txt", "x");
    put(disk / "Oyun TR/romfs/a", "kimliksiz");
    put(disk / "Oyun TR/Oyun [0100000000010000][v0].nsp", "paket");
    const auto scan = platform::scanDrive(disk.string(), {}, cancel);
    CHECK(scan.packages.size() == 1 && scan.patches.size() == 2);
    CHECK(scan.patches[0].path == "Oyun TR" && scan.patches[0].titleId == 0);
    CHECK(scan.patches[1].titleId == 0x01007EF00011E000);

    const std::vector<platform::PatchJob> jobs{{(disk / scan.patches[1].path).string(), sd.string()}};
    CHECK(!platform::hasPatch(sd.string()));
    auto plan = platform::planPatches(jobs, cancel);
    CHECK(plan.error == 0 && plan.files.size() == 4 && plan.existing == 0);
    std::uint64_t seen = 0;
    auto done = platform::copyPatches(plan, cancel, [&](std::uint64_t bytes) { seen = bytes; });
    CHECK(done.error == 0 && done.copied == 4 && seen == plan.bytes && platform::hasPatch(sd.string()));
    CHECK(fs::file_size(sd / "romfs/Message/tr.bin") == 3000000 && fs::exists(sd / "romfs/.gizli") && fs::exists(sd / "exefs.nsp"));
    CHECK(!fs::exists(sd / "okubeni.txt") && !fs::exists(sd / "romfs/._tr.bin") && fs::exists(zelda / "exefs.nsp"));

    put(zelda / "exefs.nsp", "yeni");
    plan = platform::planPatches(jobs, cancel);
    CHECK(plan.existing == 4 && platform::copyPatches(plan, cancel).copied == 4);
    std::string now;
    std::ifstream(sd / "exefs.nsp") >> now;
    CHECK(now == "yeni");

    // İptal ve kısalmış kaynak eskisini bozmaz, geçici dosya bırakmaz.
    done = platform::copyPatches(plan, cancel, [&](std::uint64_t) { cancel = true; });
    CHECK(done.cancelled && done.error == 0);
    cancel = false;
    put(zelda / "romfs/Message/tr.bin", "kisa");
    done = platform::copyPatches(plan, cancel);
    CHECK(done.error == EIO && fs::file_size(sd / "romfs/Message/tr.bin") == 3000000);
    for (const auto& e : fs::recursive_directory_iterator(dir / "sd")) CHECK(e.path().extension() != ".tmp");

    // Kuyruk işi: yarıda kalırsa hiç iz bırakmaz, sonra baştan kurulur.
    install::Job job;
    job.kind = install::JobKind::Patch;
    job.path = "Yamalar/Zelda/atmosphere/contents/01007EF00011E000";
    job.titleId = 0x01007EF00011F001;
    const std::string contents = (dir / "sd/atmosphere/contents").string();
    const fs::path dlc = fs::path(contents) / "01007EF00011F001";
    put(zelda / "romfs/Message/tr.bin", std::string(3000000, 'y'));
    CHECK(platform::measurePatchJob(job, disk.string(), contents, cancel).bytes > 3000000);
    auto ran = platform::runPatchJob(job, disk.string(), contents, cancel, [&](const install::Progress& p) { cancel = p.done > 100; });
    CHECK(ran.cancelled && !fs::exists(dlc) && fs::exists(sd / "exefs.nsp"));
    cancel = false;
    ran = platform::runPatchJob(job, disk.string(), contents, cancel, [](const install::Progress&) {});
    CHECK(!ran.cancelled && ran.failure.reason == install::Reason::None && fs::file_size(dlc / "romfs/Message/tr.bin") == 3000000);
    // Boş yama klasörü başarı sayılmaz.
    fs::create_directories(disk / "Bos/romfs");
    job.path = "Bos";
    CHECK(platform::planPatches({{(disk / "Bos").string(), dlc.string()}}, cancel).empty == (disk / "Bos").string());
    CHECK(platform::measurePatchJob(job, disk.string(), contents, cancel).failure.reason == install::Reason::MissingContent);
    job.path = "Yok";
    CHECK(platform::measurePatchJob(job, disk.string(), contents, cancel).failure.reason == install::Reason::ReadFailed);
    fs::remove_all(dir);
}

void testScanner() {
    const fs::path dir = tempDir();
    const fs::path disk = dir / "disk";
    std::atomic<bool> cancel{false};
    put(disk / "Oyun [0100000000010000][v0].nsp", "bozuk ama kimlik adda");
    put(disk / "guncelleme/update.nsp", pfs0({"010000000001080000000000000000ff.tik"}));
    put(disk / "guncelleme/kart.xci", xci({"010000000002000000000000000000ff.tik"}, 0));
    put(disk / "bos.nsz", pfs0({"a.ncz"}));
    put(disk / "bozuk.nsp", "??");
    put(disk / "Buyuk [0100000000030000].nsp/00", pfs0({"a.nca"}));
    put(disk / "Buyuk [0100000000030000].nsp/01", "123");
    put(disk / "uzantisiz/00", pfs0({"010000000004000000000000000000ff.tik", "a.ncz"}));
    put(disk / "eksik.nsp/00", "1");
    put(disk / "eksik.nsp/02", "1");
    put(disk / "notlar.txt", "x");

    const auto scan = platform::scanDrive(disk.string(), {}, cancel);
    CHECK(scan.rootError == 0 && scan.packages.size() == 8 && scan.reused == 0);
    const auto find = [&scan](const std::string& path) {
        for (const auto& p : scan.packages) {
            if (p.path == path) return p;
        }
        return Package{};
    };
    CHECK(find("Oyun [0100000000010000][v0].nsp").source == IdSource::FileName);
    CHECK(find("guncelleme/update.nsp").titleId == 0x0100000000010800);
    CHECK(find("guncelleme/kart.xci").titleId == 0x0100000000020000);
    CHECK(find("bos.nsz").problem == Problem::NoTitleId);
    CHECK(find("bozuk.nsp").problem == Problem::NotPackage);
    CHECK(find("Buyuk [0100000000030000].nsp").parts == 2);
    CHECK(find("uzantisiz").kind == PackageKind::Nsz && find("uzantisiz").titleId == 0x0100000000040000);
    CHECK(find("eksik.nsp").problem == Problem::MissingPart);

    const std::string file = (dir / "onbellek.txt").string();
    CHECK(platform::saveCache(file, scan.packages) && platform::saveCache(file, scan.packages));
    const auto again = platform::scanDrive(disk.string(), platform::loadCache(file), cancel);
    CHECK(again.packages.size() == 8 && again.reused == 7); // bos.nsz yeniden denendi
    CHECK(platform::loadCache((dir / "yok").string()).empty());
    CHECK(platform::scanDrive((dir / "yok").string(), {}, cancel).rootError == ENOENT);

    // Tarama sürerken disk çıkarsa eksik sonuç tam sanılmamalı.
    for (const std::string last : {"guncelleme", "uzantisiz"}) {
        const auto unplugged = platform::scanDrive(disk.string(), {}, cancel, [&](const platform::ScanProgress& p) {
            if (p.folder == last) fs::rename(disk, dir / "cikti");
        });
        CHECK(unplugged.rootError == ENOENT);
        fs::rename(dir / "cikti", disk);
    }
    // Yalnız bir klasör okunamıyorsa kalan sonuç geçerlidir.
    const auto partial = platform::scanDrive(disk.string(), {}, cancel, [&](const platform::ScanProgress& p) {
        if (p.folder == "guncelleme") fs::rename(disk / "guncelleme", dir / "g");
    });
    CHECK(partial.rootError == 0 && partial.failedFolders.size() == 1 && partial.packages.size() == 6);

    // Elektrik, eski dosya silinip yenisi adlandırılmadan kesildi.
    CHECK(platform::writeTextFile(file, "yeni"));
    fs::rename(file, file + ".tmp");
    CHECK(platform::readTextFile(file, 100).text == "yeni" && platform::readTextFile(file, 100).error == 0);
    CHECK(platform::readTextFile((dir / "yok").string(), 100).error == ENOENT);

    cancel = true;
    CHECK(platform::scanDrive(disk.string(), {}, cancel).cancelled);
    fs::remove_all(dir); // yalnız tempDir() ile açılan klasör
}

// Kimliği adından bulunamayan ya da adı yanıltan paketler içindeki CNMT'den tanınır.
void testScanIdentity() {
    constexpr std::uint64_t kA = 0x0100000000010000, kB = 0x0100000000030000, kC = 0x0100000000050000;
    const auto nsp = [](std::vector<std::pair<std::uint64_t, std::uint32_t>> titles) {
        std::vector<fake::FakeTitle> all;
        for (const auto& [id, version] : titles) {
            const auto type = titleType(id);
            all.push_back({{id, version, type == TitleType::Base ? install::kApplication : type == TitleType::Update ? install::kPatch : install::kAddOn},
                           baseTitleId(id), 0, {{1, fake::pattern(500, static_cast<std::uint8_t>(id >> 12))}}});
        }
        const auto data = fake::makeNsp(fake::titleFiles(all));
        return std::string(data.begin(), data.end());
    };
    const fs::path dir = tempDir();
    const fs::path disk = dir / "disk";
    put(disk / "Adsız Oyun.nsp", nsp({{kA, 0}}));
    put(disk / "Adsız Oyun Güncelleme.nsp", nsp({{kA + 0x800, 131072}}));
    put(disk / "Yanlış Ad [0100000000030000][v65536].nsp", nsp({{kB + 0x800, 65536}})); // update'e base kimliği yazılmış
    put(disk / "Yanlış Ad [0100000000030000][v0].nsp", nsp({{kB, 0}}));
    put(disk / "Çift 1.0.1 [0100000000050000].nsp", nsp({{kC + 0x800, 65536}})); // sürümü de yazmıyor
    put(disk / "Çift [0100000000050000].nsp", nsp({{kC, 0}}));
    put(disk / "İki Oyunlu Kart.nsp", nsp({{0x0100000000090000, 0}, {0x0100000000070000, 0}, {0x0100000000090800, 65536}}));
    put(disk / "Karışık Updateler.nsp", nsp({{0x01000000000B0800, 65536}, {0x01000000000D0800, 65536}}));
    put(disk / "Bozuk [01000000000F0000][v65536].nsp", "okunamayan ama adı belli");

    fake::Console console;
    fake::FakeTarget target(console);
    std::atomic<bool> cancel{false};
    int asked = 0;
    const auto readTitles = [&](const ReadAt& read) {
        ++asked;
        return install::readTitles(read, target, cancel);
    };
    const auto scan = platform::scanDrive(disk.string(), {}, cancel, {}, readTitles);
    CHECK(scan.packages.size() == 9 && console.placeholders.empty() && console.contents.empty());
    const auto lib = buildLibrary(scan.packages);
    CHECK(lib.unrecognized.size() == 1 && lib.packages[lib.unrecognized[0]].problem == Problem::Conflicting);
    CHECK(lib.games.size() == 5);
    const auto game = [&lib](std::uint64_t id) {
        for (const auto& g : lib.games) {
            if (g.baseId == id) return g;
        }
        return Game{};
    };
    for (const std::uint64_t id : {kA, kB, kC}) {
        const auto found = game(id);
        CHECK(found.bases.size() == 1 && found.updates.size() == 1);
        CHECK(found.updates.size() == 1 && lib.packages[found.updates[0]].version == (id == kA ? 131072U : 65536U));
    }
    CHECK(game(0x0100000000070000).bases.size() == 1);
    CHECK(game(0x01000000000F0000).bases.size() == 1); // içi okunamayınca adına güvenilir

    // Sonuç önbellekte kalır: yalnız belirsiz kalan yeniden sorulur.
    const std::string file = (dir / "onbellek.txt").string();
    CHECK(platform::saveCache(file, scan.packages));
    asked = 0;
    const auto again = platform::scanDrive(disk.string(), platform::loadCache(file), cancel, {}, readTitles);
    CHECK(again.reused == 8 && asked == 1 && buildLibrary(again.packages).games.size() == 5);
    // Konsol okuyamıyorsa eski davranış: tahmin yok.
    const auto without = buildLibrary(platform::scanDrive(disk.string(), {}, cancel).packages);
    CHECK(without.unrecognized.size() == 4);

    // Bir anlık okuma hatası: dosya yeniden açılıp sürdürülür.
    const std::string path = (disk / "Adsız Oyun.nsp").string();
    const int number = open(path.c_str(), O_RDONLY); // okuyucunun alacağı numara
    close(number);
    const platform::PackageReader package(path);
    const int writeOnly = open("/dev/null", O_WRONLY);
    CHECK(dup2(writeOnly, number) == number); // artık bu numaradan okunamaz
    close(writeOnly);
    char magic[4]{};
    CHECK(package.read(0, magic, 4) && std::string(magic, 4) == "PFS0" && !package.ioFailed());
    CHECK(!package.read(1U << 30, magic, 4) && !package.ioFailed()); // dosya sonu disk hatası değildir
    CHECK(platform::PackageReader((dir / "yok").string()).ioFailed());
    fs::remove_all(dir); // yalnız tempDir() ile açılan klasör
}

Library sampleLibrary() {
    std::vector<Package> packages;
    const auto add = [&packages](const std::string& name, std::uint64_t size) {
        Package package{.path = name, .size = size, .mtime = 0, .kind = PackageKind::Nsp};
        identify(package, {});
        packages.push_back(package);
    };
    add("Animal Crossing [0100000000010000][v0].nsp", 60);
    add("Animal Crossing [0100000000010800][v131072].nsp", 10);
    add("Final Fantasy VII [0100000000020000][v0].nsp", 90);
    add("Final Fantasy VII DLC [0100000000021001][v65536].nsp", 5);
    add("Şöğüş Vikingleri [0100000000030000][v0].nsp", 30);
    add("Yalnız Update [0100000000040800][v65536].nsp", 40);
    return buildLibrary(std::move(packages));
}

void testInstalled() {
    const Library lib = sampleLibrary();
    CHECK(lib.games.size() == 4);
    const auto state = [&lib](std::size_t game, const InstalledTitles& installed) { return installState(lib, lib.games[game], installed); };
    const std::uint64_t ac = 0x0100000000010000, ff = 0x0100000000020000;
    std::size_t acAt = 0, ffAt = 0, updateOnly = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        if (lib.games[i].baseId == ac) acAt = i;
        if (lib.games[i].baseId == ff) ffAt = i;
        if (lib.games[i].bases.empty()) updateOnly = i;
    }
    using enum InstallState;
    CHECK(state(acAt, {}) == Missing);
    CHECK(state(acAt, {{ac + 0x800, 131072}}) == Missing); // yalnız update kurulu: oyun açılmaz
    CHECK(state(acAt, {{ac, 0}}) == UpdateMissing);
    CHECK(state(acAt, {{ac, 0}, {ac + 0x800, 65536}}) == UpdateMissing);
    CHECK(state(acAt, {{ac, 0}, {ac + 0x800, 131072}}) == Complete);
    CHECK(state(acAt, {{ac, 0}, {ac + 0x800, 196608}}) == Complete); // konsoldaki daha yeni
    CHECK(state(ffAt, {{ff, 0}}) == DlcMissing);
    CHECK(state(ffAt, {{ff, 0}, {ff + 0x1001, 0}}) == DlcMissing);
    CHECK(state(ffAt, {{ff, 0}, {ff + 0x1001, 65536}}) == Complete);
    CHECK(canComplete(lib.games[acAt], Missing) && canComplete(lib.games[acAt], UpdateMissing) && !canComplete(lib.games[acAt], Complete) && !canComplete(lib.games[ffAt], DlcMissing));
    CHECK(!canComplete(lib.games[updateOnly], Missing) && canComplete(lib.games[updateOnly], UpdateMissing));

    // Sürümü adda yazmayan update: kuruluysa eksik sayılmaz.
    Package unknown{.path = "X [0100000000010800].nsp", .size = 1, .mtime = 0, .kind = PackageKind::Nsp};
    identify(unknown, {});
    const Library one = buildLibrary({unknown});
    CHECK(installState(one, one.games[0], {{ac, 0}, {ac + 0x800, 0}}) == Complete);
    CHECK(installState(one, one.games[0], {{ac, 0}}) == UpdateMissing);
}

void testGameView() {
    CHECK(matchesSearch("Zelda Breath of the Wild", "zel wil") && matchesSearch("Zelda", "") && matchesSearch("Zelda", "  "));
    CHECK(!matchesSearch("Zelda Breath of the Wild", "zel mario") && !matchesSearch("Zelda", "??"));
    CHECK(matchesSearch("Şöğüş Vikingleri", "sogus") && matchesSearch("Sogus", "ŞÖĞÜŞ") && matchesSearch("Şöğüş Vikingleri", "vi"));
    CHECK(matchesSearch("Final Fantasy VII", "fantasy 7") && matchesSearch("Final Fantasy 7", "final fantasy vii"));
    CHECK(!matchesSearch("Splatoon 2", "splatoon 3"));

    const Library lib = sampleLibrary();
    const auto ids = [&lib](const std::vector<std::size_t>& view) {
        std::vector<std::uint64_t> out;
        for (const auto i : view) out.push_back(lib.games[i].baseId >> 16 & 0xF);
        return out;
    };
    using Ids = std::vector<std::uint64_t>;
    CHECK(viewGames(lib, "", GameSort::Name, {}) == (std::vector<std::size_t>{0, 1, 2, 3}));
    CHECK(ids(viewGames(lib, "", GameSort::Size, {})) == (Ids{2, 1, 4, 3}));
    CHECK(ids(viewGames(lib, "viking", GameSort::Size, {})) == Ids{3});
    CHECK(viewGames(lib, "yok", GameSort::Name, {}).empty());
    std::vector<InstallState> states;
    for (const auto& game : lib.games) {
        const auto n = game.baseId >> 16 & 0xF;
        states.push_back(n == 1 ? InstallState::Complete : n == 2 ? InstallState::UpdateMissing : InstallState::Missing);
    }
    const auto sorted = ids(viewGames(lib, "", GameSort::Missing, states));
    CHECK(sorted.size() == 4 && sorted[2] == 2 && sorted[3] == 1);
    CHECK(viewGames(lib, "", GameSort::Missing, {}) == viewGames(lib, "", GameSort::Name, {})); // konsol okunamadı

    // Kaydedilen seçim liste olarak okununca aynı oyunları bulur.
    const auto text = selectionText(lib, {0x0100000000020000, 0x0100000000030000, 0x0100000000990000});
    const auto matches = matchList(parseList(text, ListFormat::Txt).lines, lib);
    CHECK(matches.size() == 2 && matches[0].group == MatchGroup::Found && matches[1].group == MatchGroup::Found);
    CHECK(ids(selectedGames(matches)) == (Ids{2, 3}));
    Library odd;
    odd.games = {{.baseId = 0x0100000000050000, .name = "#1 Oyun"}, {.baseId = 0x0100000000060000, .name = ""}};
    const auto oddLines = parseList(selectionText(odd, {0x0100000000050000, 0x0100000000060000}), ListFormat::Txt).lines;
    CHECK(oddLines.size() == 2 && oddLines[0].titleId == 0x0100000000050000 && oddLines[1].titleId == 0x0100000000060000);
}

void testAlertSettings() {
    CHECK(parseAlerts("") == AlertSettings{} && parseAlerts("bozuk\nses=x") == AlertSettings{});
    for (int i = 0; i < 8; ++i) {
        const AlertSettings s{(i & 1) != 0, (i & 2) != 0, (i & 4) != 0};
        CHECK(parseAlerts(serializeAlerts(s)) == s);
    }
    CHECK(!parseAlerts("ses=0").sound && parseAlerts("ses=0").rumble && !parseAlerts("ses=0").sleep);
}

void testTitleNames() {
    std::vector<std::uint8_t> nacp(0x4000);
    CHECK(platform::titleName(nacp).empty() && platform::titleName(std::span(nacp).first(100)).empty());
    std::memcpy(nacp.data() + 0x300, "İkinci Dil", 12);
    CHECK(platform::titleName(nacp) == "İkinci Dil");
    std::memcpy(nacp.data(), "Animal Crossing", 15);
    CHECK(platform::titleName(nacp) == "Animal Crossing");
    std::fill_n(nacp.begin(), 0x200, std::uint8_t{'x'}); // sonlandırıcı yok
    CHECK(platform::titleName(nacp).size() == 0x200);

    // Firmware 21: sıkıştırılmış tablo.
    std::vector<std::uint8_t> table(0x300 * 32);
    std::memcpy(table.data() + 0x300 * 20, "Sıkıştırılmış Ad", std::strlen("Sıkıştırılmış Ad"));
    std::vector<std::uint8_t> packed(0x4000);
    packed[0x3215] = 1;
    z_stream stream{};
    CHECK(deflateInit2(&stream, 9, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) == Z_OK);
    stream.next_in = table.data();
    stream.avail_in = static_cast<uInt>(table.size());
    stream.next_out = packed.data() + 2;
    stream.avail_out = 0x2FFE;
    CHECK(deflate(&stream, Z_FINISH) == Z_STREAM_END);
    const auto size = static_cast<std::uint16_t>(stream.total_out);
    deflateEnd(&stream);
    std::memcpy(packed.data(), &size, 2);
    CHECK(platform::titleName(packed) == "Sıkıştırılmış Ad");
    packed[5] ^= 0xFF;
    packed[6] ^= 0xFF;
    platform::titleName(packed); // bozuk tablo çökertmez
    packed[1] = 0xFF;
    CHECK(platform::titleName(packed).empty());
}

void testCreateTextFile() {
    const auto dir = tempDir();
    const std::string path = (dir / "lists/Çocuk oyunları.txt").string();
    CHECK(platform::createTextFile(path, "bir\n") == 0 && platform::readTextFile(path, 100).text == "bir\n");
    CHECK(platform::createTextFile(path, "iki\n") == EEXIST && platform::readTextFile(path, 100).text == "bir\n");
    CHECK(platform::createTextFile((dir / "a/b/c.txt").string(), "x") == ENOENT);
    CHECK(platform::createTextFile("goreli.txt", "x") == EINVAL && platform::createTextFile((dir / "../kac.txt").string(), "x") == EINVAL);
    fs::permissions(dir / "lists", fs::perms::owner_read | fs::perms::owner_exec);
    CHECK(platform::createTextFile((dir / "lists/yeni.txt").string(), "x") == EACCES);
    fs::permissions(dir / "lists", fs::perms::owner_all);
    fs::remove_all(dir); // yalnız tempDir() ile açılan klasör
}

} // namespace

void testLibrary() {
    testInstalled();
    testGameView();
    testAlertSettings();
    testTitleNames();
    testCreateTextFile();
    testTitles();
    testContainers();
    testGrouping();
    testCache();
    testNames();
    testFileOps();
    testBulkFiles();
    testScanner();
    testScanIdentity();
    testPatches();
}
