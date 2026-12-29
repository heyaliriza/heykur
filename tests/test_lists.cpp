// Liste okuma, ad eşleştirme ve boyut hesabı.
#include "core/game_list.hpp"
#include "core/matching.hpp"
#include "core/plan.hpp"
#include "core/title.hpp"
#include "platform/package_reader.hpp"
#include "platform/text_file.hpp"
#include "tests/check.hpp"
#include "tests/tests.hpp"

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <unistd.h>

using namespace core;
namespace fs = std::filesystem;

namespace {

constexpr std::uint64_t kId = 0x0100000000010000;

void testParsing() {
    const auto txt = parseList("\xEF\xBB\xBF" "animal crossing\r\n\r\n# yorum\n 1. zelda breath of wild \n"
                               "Oyun [0100000000010800][v65536]\n1942\na [0100000000010000] [0100000000020000]", ListFormat::Txt);
    CHECK(txt.error == ListError::None && txt.lines.size() == 5);
    if (txt.lines.size() == 5) {
        CHECK(txt.lines[0].text == "animal crossing" && !txt.lines[0].titleId);
        CHECK(txt.lines[1].name == "zelda breath of wild");
        CHECK(txt.lines[2].titleId == kId + 0x800);
        CHECK(txt.lines[3].name == "1942");
        CHECK(txt.lines[4].conflicting && !txt.lines[4].titleId);
    }
    CHECK(parseList("", ListFormat::Txt).error == ListError::Empty);
    CHECK(parseList("\xFE\xFF\0a", ListFormat::Txt).error == ListError::NotUtf8);
    CHECK(parseList("\xDE" "ark\xFD", ListFormat::Txt).error == ListError::NotUtf8); // Windows-1254

    const auto csv = parseList("No;Oyun;Title_ID\n1;\"Mario; \"\"Kart\"\"\";0100000000010000\n2;Zelda;\n3;;0x0100000000020000\n", ListFormat::Csv);
    CHECK(csv.lines.size() == 3);
    if (csv.lines.size() == 3) {
        CHECK(csv.lines[0].name == "Mario; \"Kart\"" && csv.lines[0].titleId == kId);
        CHECK(csv.lines[1].name == "Zelda" && !csv.lines[1].titleId);
        CHECK(csv.lines[2].text == "0100000000020000" && csv.lines[2].titleId == 0x0100000000020000U);
    }
    const auto plain = parseList("1,Zelda,0100000000010000\n2,1942,\n", ListFormat::Csv);
    CHECK(plain.lines.size() == 2 && plain.lines[0].name == "Zelda" && plain.lines[0].titleId == kId);
    CHECK(parseList("", ListFormat::Csv).error == ListError::Empty);
    CHECK(parseList("\"kapanmayan", ListFormat::Csv).lines.size() == 1);

    const auto json = parseList(R"({"sürüm":1,"oyunlar":["Zelda",{"name":"Mario","titleId":"0100000000010000"},{"id":"0100000000020000"},5,{}]})",
                                ListFormat::Json);
    CHECK(json.lines.size() == 3 && json.lines[1].name == "Mario" && json.lines[1].titleId == kId);
    CHECK(parseList("[\"a\"", ListFormat::Json).error == ListError::BadJson);
    CHECK(parseList("{\"a\":1}", ListFormat::Json).error == ListError::BadJson);
    CHECK(parseList("[]", ListFormat::Json).error == ListError::Empty);
    CHECK(listFormatFromName("Liste.TXT") == ListFormat::Txt && !listFormatFromName("._a.txt") && !listFormatFromName("a.nsp"));
}

void testNormalize() {
    CHECK(normalizeName("The Legend of Zelda™: Tears of the Kingdom [0100][v0].nsp") == "the legend of zelda tears of the kingdom");
    CHECK(normalizeName("tears of the kingdom nsp v1.0") == "tears of the kingdom");
    CHECK(normalizeName("tears of kingdom nsp v.123543") == "tears of kingdom");
    CHECK(normalizeName("ÇĞIİÖŞÜ çğıiöşü") == "cgiiosu cgiiosu");
    CHECK(normalizeName("Poke\xCC\x81mon") == "pokemon" && normalizeName("Pokémon") == "pokemon"); // NFD ve NFC
    CHECK(normalizeName("Luigi’s  Mansion®  3") == "luigis mansion 3");
    CHECK(normalizeName("Final Fantasy VII") == normalizeName("FINAL FANTASY 7"));
    CHECK(normalizeName("Final Fantasy Ⅻ") == "final fantasy 12");
    CHECK(normalizeName("Mega Man X") != normalizeName("Mega Man 10"));
    CHECK(normalizeName("Zelda2") == "zelda 2" && normalizeName("Zelda 02") == "zelda 2" && normalizeName("0") == "0");
    CHECK(normalizeName("Complete+") != normalizeName("Complete"));
    CHECK(normalizeName("Ratchet & Clank") == normalizeName("ratchet and clank"));
    CHECK(normalizeName("ゼルダ") == "ゼルダ" && normalizeName("™").empty());
    CHECK(normalizeName("\xC3").empty()); // kesik bayt
}

Library makeLibrary(const std::vector<std::string>& names) {
    std::vector<Package> packages;
    std::uint64_t id = kId;
    for (const auto& name : names) {
        Package p;
        p.path = name + " [" + formatTitleId(id) + "][v0].nsp";
        p.kind = PackageKind::Nsp;
        identify(p, {});
        packages.push_back(p);
        id += 0x10000;
    }
    return buildLibrary(packages);
}

Match one(const Library& library, const std::string& line) {
    const auto parsed = parseList(line, ListFormat::Txt);
    CHECK(parsed.lines.size() == 1);
    return parsed.lines.empty() ? Match{} : matchList(parsed.lines, library).front();
}

std::string nameOf(const Library& library, const Match& match) {
    return match.game ? library.games[*match.game].name : match.candidates.empty() ? "" : library.games[match.candidates.front()].name;
}

void testMatching() {
    const auto lib = makeLibrary({"Animal Crossing New Horizons", "The Legend of Zelda Breath of the Wild",
                                  "The Legend of Zelda Tears of the Kingdom", "Oyun 3", "Oyun 20", "Final Fantasy X",
                                  "Mega Man X", "Şans Oyunu II", "Splatoon 2", "Splatoon 3", "Celeste"});
    // Kullanıcının örnek satırları: hiçbiri tam ad değil, hepsi sorulur.
    for (const auto& [line, expected] : std::vector<std::pair<std::string, std::string>>{
             {"animal crossing", "Animal Crossing New Horizons"},
             {"zelda breath of wild", "The Legend of Zelda Breath of the Wild"},
             {"tears of the kingdom nsp v1.0", "The Legend of Zelda Tears of the Kingdom"},
             {"tears of kingdom nsp v.123543", "The Legend of Zelda Tears of the Kingdom"}}) {
        const auto match = one(lib, line);
        CHECK(match.group == MatchGroup::Unsure && !match.game && nameOf(lib, match) == expected);
    }
    CHECK(one(lib, "CELESTE.nsp v1.4").group == MatchGroup::Found);
    CHECK(nameOf(lib, one(lib, "sans oyunu 2")) == "Şans Oyunu II" && one(lib, "sans oyunu 2").group == MatchGroup::Found);
    // Sayılar karışmaz.
    const auto two = one(lib, "Oyun 2");
    CHECK(two.group != MatchGroup::Found && !two.game);
    for (const auto i : two.candidates) {
        CHECK(lib.games[i].name != "Oyun 3" && lib.games[i].name != "Oyun 20");
    }
    CHECK(one(lib, "Celeste 2").group == MatchGroup::Missing);
    CHECK(nameOf(lib, one(lib, "Splatoon 3")) == "Splatoon 3" && one(lib, "Splatoon 3").group == MatchGroup::Found);
    CHECK(one(lib, "Splatoon").group == MatchGroup::Unsure && one(lib, "Splatoon").candidates.size() == 2);
    // Tek harfli Roma rakamı belirsizdir: önerilir ama seçilmez.
    CHECK(one(lib, "Final Fantasy 10").group == MatchGroup::Unsure && one(lib, "Final Fantasy X").group == MatchGroup::Found);
    CHECK(one(lib, "Mega Man 10").group == MatchGroup::Unsure);
    CHECK(one(lib, "olmayan bir sey").group == MatchGroup::Missing);
    // Title ID: update kimliği de oyunu bulur; diskte yoksa ada bakılmaz.
    CHECK(one(lib, "[0100000000010800]").group == MatchGroup::Found);
    CHECK(one(lib, "Celeste [0100000099990000]").group == MatchGroup::Missing);

    const auto twins = makeLibrary({"Aynı Ad", "Ayni Ad"});
    CHECK(one(twins, "aynı ad").group == MatchGroup::Unsure && one(twins, "aynı ad").candidates.size() == 2);

    const auto lines = parseList("celeste\nCeleste\nolmayan\nanimal crossing\nsplatoon", ListFormat::Txt).lines;
    auto matches = matchList(lines, lib);
    CHECK(selectedGames(matches).size() == 1 && missingText(matches) == "olmayan\n");
    choose(matches[3], matches[3].candidates.front());
    choose(matches[4], std::nullopt);
    CHECK(selectedGames(matches).size() == 2 && missingText(matches) == "olmayan\nsplatoon\n");
    CHECK(matchList(lines, {}).front().group == MatchGroup::Missing);
}

std::string bytes(std::uint64_t value, std::size_t size = 8) {
    return {reinterpret_cast<const char*>(&value), size};
}

std::string ncz(std::vector<std::pair<std::uint64_t, std::uint64_t>> sections) {
    std::string out = std::string(0x4000, 'h') + "NCZSECTN" + bytes(sections.size());
    for (const auto& [offset, size] : sections) {
        out += bytes(offset) + bytes(size) + std::string(0x30, '\0');
    }
    return out + "sıkıştırılmış";
}

std::string package(const std::vector<std::pair<std::string, std::string>>& files) {
    std::string table, strings, data;
    for (const auto& [name, content] : files) {
        table += bytes(data.size()) + bytes(content.size()) + bytes(strings.size(), 4) + bytes(0, 4);
        strings += name + '\0';
        data += content;
    }
    return "PFS0" + bytes(files.size(), 4) + bytes(strings.size(), 4) + bytes(0, 4) + table + strings + data;
}

std::optional<std::uint64_t> installedIn(const std::string& path) {
    const platform::PackageReader file(path);
    const auto files = listContainer(file.reader());
    return files ? installedBytes(file.reader(), *files) : std::nullopt;
}

void testSizes() {
    std::string pattern = (fs::temp_directory_path() / "yukleyici-XXXXXX").string();
    const char* made = mkdtemp(pattern.data());
    CHECK(made != nullptr);
    if (!made) return;
    const fs::path dir = made;
    const auto put = [&dir](const std::string& name, const std::string& data) {
        fs::create_directories((dir / name).parent_path());
        std::ofstream(dir / name, std::ios::binary) << data;
        return (dir / name).string();
    };

    CHECK(installedIn(put("a.nsp", package({{"1.nca", "12345"}, {"2.nca", "123"}, {"x.tik", "zz"}}))) == 8U);
    const std::string nsz = package({{"1.nca", "12345"}, {"2.ncz", ncz({{0x4000, 0x1000}, {0x5000, 0x10000}})}});
    CHECK(installedIn(put("b.nsz", nsz)) == 5U + 0x15000U);
    // Aynı paket parçalı klasörde: okuma parça sınırlarını aşar.
    for (std::size_t i = 0; i * 5000 < nsz.size(); ++i) {
        put("c.nsz/0" + std::to_string(i), nsz.substr(i * 5000, 5000));
    }
    CHECK(installedIn((dir / "c.nsz").string()) == 5U + 0x15000U);
    CHECK(!installedIn(put("d.nsz", package({{"2.ncz", std::string(0x5000, 'x')}}))));
    CHECK(!installedIn(put("e.nsz", package({{"2.ncz", ncz({{0x4000, ~0ULL}})}}))));
    CHECK(!installedIn(put("f.nsp", package({{"yalniz.tik", "z"}}))));
    CHECK(!installedIn((dir / "yok").string()));
    char c = 0;
    const platform::PackageReader whole((dir / "a.nsp").string());
    CHECK(!whole.read(1 << 20, &c, 1));

    Package p;
    p.size = 100;
    p.titleId = kId;
    p.kind = PackageKind::Nsz;
    CHECK(!packageSize(p, 150).estimated && packageSize(p, 150).installed == 150 && packageSize(p, 150).read == 100);
    CHECK(packageSize(p, std::nullopt).estimated && packageSize(p, std::nullopt).installed == 160);
    p.titleId = kId + 0x800;
    CHECK(packageSize(p, 150).estimated);

    std::vector<PlanItem> items(2);
    items[0].base = {10, 20, false};
    items[0].dlc = {1, 2, true};
    items[1].base = {100, 200, false};
    CHECK(planTotal(items, true).read == 111 && planTotal(items, true).installed == 222 && planTotal(items, true).estimated);
    CHECK(planTotal(items, false).installed == 220 && !planTotal(items, false).estimated);
    items[1].removed = true;
    CHECK(planTotal(items, false).read == 10);
    CHECK(shortfall(10, 7) == 3 && shortfall(7, 7) == 0);

    CHECK(platform::readTextFile((dir / "a.nsp").string(), 4).error == EFBIG);
    CHECK(platform::readTextFile((dir / "yok").string(), 4).error == ENOENT);
    const std::string text = (dir / "missing.txt").string();
    CHECK(platform::writeTextFile(text, "a\n") && platform::writeTextFile(text, "b\n"));
    CHECK(platform::readTextFile(text, 100).text == "b\n");
    CHECK(platform::findLists(dir.string()) == std::vector<std::string>{"missing.txt"});
    CHECK(platform::findLists((dir / "yok").string()).empty());
    fs::remove_all(dir); // yalnız bu testin mkdtemp ile açtığı klasör
}

} // namespace

void testLists() {
    testParsing();
    testNormalize();
    testMatching();
    testSizes();
}
