#include "core/listing.hpp"
#include "platform/directory_reader.hpp"
#include "tests/check.hpp"
#include "tests/tests.hpp"

#include <cerrno>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <unistd.h>

using namespace core;
namespace fs = std::filesystem;

static void testKinds() {
    CHECK(packageKindFromName("Oyun.nsp") == PackageKind::Nsp);
    CHECK(packageKindFromName("Oyun [v65536].NSZ") == PackageKind::Nsz);
    CHECK(packageKindFromName("a.b.xci") == PackageKind::Xci);
    CHECK(packageKindFromName("a.XcZ") == PackageKind::Xcz);
    CHECK(packageKindFromName("nsp") == PackageKind::None);
    CHECK(packageKindFromName(".nsp") == PackageKind::None);
    CHECK(packageKindFromName("oyun.nsp.txt") == PackageKind::None);
}

static void testHidden() {
    CHECK(isHiddenName("._Oyun.nsp")); // macOS exFAT kopyası, paket sanılmamalı
    CHECK(isHiddenName(".DS_Store"));
    CHECK(isHiddenName("system volume information"));
    CHECK(isHiddenName("$RECYCLE.BIN"));
    CHECK(!isHiddenName("Oyun.nsp"));
}

static void testOrder() {
    CHECK(naturalLess("Oyun 2", "Oyun 10"));
    CHECK(!naturalLess("Oyun 10", "Oyun 2"));
    CHECK(naturalLess("animal", "Zelda"));
    CHECK(naturalLess("Oyun", "Oyun 2"));
    CHECK(!naturalLess("x", "x"));
    // Eşdeğer görünen adlarda da tek yönlü olmalı (std::sort şartı).
    CHECK(naturalLess("a01", "a1") != naturalLess("a1", "a01"));
    CHECK(naturalLess("ABC", "abc") != naturalLess("abc", "ABC"));

    std::vector<Entry> list{{.name = "b10.nsp"}, {.name = "z", .isDir = true}, {.name = "b9.nsp"}, {.name = "A", .isDir = true}};
    sortEntries(list);
    CHECK(list[0].name == "A" && list[1].name == "z" && list[2].name == "b9.nsp" && list[3].name == "b10.nsp");
}

static void testBytes() {
    CHECK(formatBytes(0) == "0 B");
    CHECK(formatBytes(1023) == "1023 B");
    CHECK(formatBytes(1024) == "1,0 KB");
    CHECK(formatBytes(1024 * 1024 - 1) == "1,0 MB"); // "1024,0 KB" değil
    CHECK(formatBytes(13207024435ULL) == "12,3 GB");
    CHECK(formatBytes(2ULL << 40) == "2,0 TB");
}

static void testPaths() {
    CHECK(joinPath("ums0:/", "a") == "ums0:/a");
    CHECK(joinPath("ums0:/a", "b") == "ums0:/a/b");
    CHECK(parentPath("ums0:/a/b") == "ums0:/a");
    CHECK(parentPath("ums0:/a") == "ums0:/");
    CHECK(parentPath("ums0:/a/") == "ums0:/");
    CHECK(!parentPath("ums0:/"));
    CHECK(baseName("ums0:/a/Şarkı") == "Şarkı");
    CHECK(baseName("ums0:/") == "ums0:/");
}

static void testReader() {
    std::string pattern = (fs::temp_directory_path() / "yukleyici-XXXXXX").string();
    const fs::path dir = mkdtemp(pattern.data());
    fs::create_directory(dir / "Klasör");
    std::ofstream(dir / "Oyun 10.nsp") << "12345";
    std::ofstream(dir / "Oyun 2.xcz") << "123";
    std::ofstream(dir / "._Oyun 2.xcz") << "x";
    std::ofstream(dir / "notlar.txt") << "x";

    std::atomic<bool> cancel{false};
    const auto result = platform::readDirectory(dir.string(), cancel);
    CHECK(result.error == 0 && !result.cancelled);
    CHECK(result.entries.size() == 4);
    if (result.entries.size() == 4) {
        CHECK(result.entries[0].isDir);
        CHECK(result.entries[1].name == "notlar.txt");
        CHECK(result.entries[2].name == "Oyun 2.xcz" && result.entries[2].size == 3);
        CHECK(result.entries[3].kind == PackageKind::Nsp && result.entries[3].size == 5);
    }
    const auto sum = summarize(result.entries);
    CHECK(sum.dirs == 1 && sum.packages == 2 && sum.others == 1 && sum.packageBytes == 8);

    CHECK(platform::readDirectory((dir / "yok").string(), cancel).error == ENOENT);
    cancel = true;
    CHECK(platform::readDirectory(dir.string(), cancel).cancelled);
    fs::remove_all(dir); // yalnız bu testin mkdtemp ile açtığı klasör
}

void testListing() {
    testKinds();
    testHidden();
    testOrder();
    testBytes();
    testPaths();
    testReader();
}

// Adı verilen grubu çalıştırır; run.sh grupları aynı anda başlatır.
int main(int argc, char** argv) {
    const std::pair<std::string, void (*)()> groups[]{{"listing", testListing}, {"library", testLibrary},
                                                      {"shortcut", testShortcut}, {"lists", testLists},
                                                      {"installer", testInstaller}, {"formats", testFormats}, {"queue", testQueue},
                                                      {"mtp", testMtp}, {"receiver", testReceiver}};
    int ran = 0;
    for (const auto& [name, run] : groups) {
        if (argc < 2 || name == argv[1]) {
            run();
            ++ran;
        }
    }
    std::cout << (argc < 2 ? "hepsi" : argv[1]) << ": " << g_checks << " kontrol, " << g_failures << " hata\n";
    return g_failures || !ran ? 1 : 0;
}
