// Kurulum akışı: sahte konsolda başarı, atlama, iptal ve her adımda hata.
#include "core/transfer_rate.hpp"
#include "install/copy.hpp"
#include "install/installer.hpp"
#include "tests/check.hpp"
#include "tests/fake_ncz.hpp"
#include "tests/fake_target.hpp"
#include "tests/tests.hpp"

#include <algorithm>

using namespace install;
using namespace fake;

namespace {

constexpr std::uint64_t kApp = 0x0100000000010000;

core::ReadAt reader(const Bytes& data, const bool* unplugged = nullptr) {
    return [&data, unplugged](std::uint64_t offset, void* out, std::size_t size) {
        if ((unplugged && *unplugged) || offset > data.size() || size > data.size() - offset) return false;
        std::memcpy(out, data.data() + offset, size);
        return true;
    };
}

FakeTitle base() {
    return {{kApp, 0, kApplication}, kApp, systemVersion(15, 0, 1), {{1, pattern(9'000'001, 1)}, {3, pattern(5000, 2)}}};
}
FakeTitle update(std::uint32_t version, std::uint8_t seed) {
    return {{kApp + 0x800, version, kPatch}, kApp, 0,
            {{1, pattern(70'000, seed)}, {3, pattern(6000, 9)}, {kDeltaFragment, pattern(1000, 77)}}};
}
FakeTitle dlc(std::uint32_t version, std::uint8_t seed) {
    return {{kApp + 0x1001, version, kAddOn}, kApp, 0, {{2, pattern(3000, seed)}}};
}

Report run(Console& console, const Bytes& nsp) {
    std::atomic<bool> cancel{false};
    FakeTarget target(console);
    return install::install(reader(nsp), target, cancel);
}
Bytes nspOf(const std::vector<FakeTitle>& titles) { return makeNsp(titleFiles(titles)); }

// Konsolun kalıcı hâli; hata sonrası bir şeyin kalmadığını kanıtlar.
auto state(const Console& c) {
    return std::tuple(c.contents, c.placeholders, c.metas, c.metaData, c.records);
}

void testMeta() {
    const Bytes data = makeMeta(update(65536, 3));
    const auto meta = parseContentMeta(data);
    CHECK(meta && meta->key == (MetaKey{kApp + 0x800, 65536, kPatch}) && meta->applicationId == kApp);
    CHECK(meta && meta->contents.size() == 3 && meta->contents[0].size == 70'000 && meta->contents[2].type == kDeltaFragment);
    for (std::size_t size : {std::size_t{0}, std::size_t{0x1F}, std::size_t{0x30}, data.size() - 0x21}) {
        CHECK(!parseContentMeta(std::span(data).first(size)));
    }
    Bytes bad = data;
    bad[0xC] = 3; // SystemUpdate
    CHECK(!parseContentMeta(bad));
    bad = data;
    bad[0xC] = 0x83; // fark paketi
    CHECK(!parseContentMeta(bad) && !isInstallable(0x83) && isInstallable(kDataPatch));
    if (meta) {
        const Bytes record = buildMetaRecord(*meta, ContentId{0xAA}, 0x1'2345'6789);
        CHECK(record.size() == 8 + 0x18 + 3 * 0x18 && record[2] == 3); // fark parçası yok, CNMT var
        CHECK(record[0x20] == 0xAA && record[0x30] == 0x89 && record[0x34] == 1 && record[0x36] == 0);
    }
    CHECK(contentIdFromName("00112233445566778899AABBCCDDEEFF.cnmt.nca") == contentIdFromName("00112233445566778899aabbccddeeff.nca"));
    CHECK(!contentIdFromName("0011.nca") && !contentIdFromName("zz112233445566778899aabbccddeeff.nca"));
    CHECK(systemVersionText(systemVersion(21, 2, 0)) == "21.2.0");
    CHECK(toHex(sha({'a', 'b', 'c'})) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}

void testInstall() {
    Console c;
    const Bytes nsp = nspOf({base()});
    std::atomic<bool> cancel{false};
    {
        FakeTarget target(c);
        const auto seen = inspect(reader(nsp), target, cancel);
        CHECK(seen.failure.reason == Reason::None && seen.titles.size() == 1 && seen.needed == 9'005'001);
        CHECK(seen.titles[0].key.type == kApplication && !seen.titles[0].systemTooOld && !seen.titles[0].baseMissing);
        CHECK(state(c) == state(Console{})); // inceleme iz bırakmaz
        Progress last;
        const auto report = install::install(reader(nsp), target, cancel, [&](const Progress& p) {
            CHECK(p.done > last.done && p.done <= p.total);
            last = p;
        });
        CHECK(report.titles.size() == 1 && report.titles[0].outcome == Outcome::Installed && last.done == 9'005'001);
    }
    CHECK(c.contents.size() == 3 && c.placeholders.empty() && c.metas.size() == 1 && c.records.size() == 1);
    for (const auto& [id, data] : c.contents) {
        const Hash hash = sha(data);
        CHECK(std::equal(id.begin(), id.end(), hash.begin()));
    }
    CHECK(run(c, nsp).titles[0].outcome == Outcome::Skipped && c.contents.size() == 3 && c.placeholders.empty());

    // Update: yenisi kurulunca eskisinin yalnız artık kullanılmayan içeriği gider.
    CHECK(run(c, nspOf({update(65536, 3)})).titles[0].outcome == Outcome::Installed && c.contents.size() == 6);
    CHECK(run(c, nspOf({update(131072, 4)})).titles[0].outcome == Outcome::Installed);
    CHECK(c.contents.size() == 6 && c.metas.size() == 2 && c.launchVersion == 131072);
    const auto older = run(c, nspOf({update(65536, 3)}));
    CHECK(older.titles[0].outcome == Outcome::Skipped && older.titles[0].info.state == TitleState::NewerInstalled);
    CHECK(run(c, nspOf({dlc(0, 5)})).titles[0].outcome == Outcome::Installed && c.launchVersion == 131072 && c.metas.size() == 3);
}

void testWarnings() {
    Console c;
    c.system = systemVersion(15, 0, 0);
    std::atomic<bool> cancel{false};
    FakeTarget target(c);
    CHECK(inspect(reader(nspOf({base()})), target, cancel).titles[0].systemTooOld);
    const Bytes alone = nspOf({update(65536, 3)});
    CHECK(inspect(reader(alone), target, cancel).titles[0].baseMissing);
    // Paketteki sıra ne olursa olsun: base, update, DLC.
    const Bytes all = nspOf({dlc(0, 5), update(65536, 3), base()});
    const auto seen = inspect(reader(all), target, cancel);
    CHECK(seen.titles.size() == 3 && seen.titles[0].key.type == kApplication && seen.titles[2].key.type == kAddOn);
    CHECK(!seen.titles[1].baseMissing);
    CHECK(run(c, all).titles[2].outcome == Outcome::Installed && c.records.size() == 3 && c.records[0].second.type == kApplication);
}

void testFailures() {
    const Bytes nsp = nspOf({base()});
    for (const char* step : {"create", "write", "readMeta", "rightsId", "register", "setMeta", "pushRecord", "freeSpace"}) {
        Console c;
        CHECK(run(c, nspOf({update(65536, 3)})).titles[0].outcome == Outcome::Installed); // önceden kurulu olan
        const auto before = state(c);
        c.failAt = step;
        const auto report = run(c, nsp);
        const auto& failure = report.titles.empty() ? report.failure : report.titles[0].failure;
        CHECK(failure.reason == Reason::System && failure.rc == FakeTarget::kError);
        CHECK(state(c) == before);
        // Güncelleme yarıda kalırsa kurulu eski sürüm durur.
        run(c, nspOf({update(131072, 4)}));
        CHECK(state(c) == before);
    }
    const auto expect = [](const Files& files, Reason reason) {
        Console c;
        const auto report = run(c, makeNsp(files));
        CHECK((report.titles.empty() ? report.failure : report.titles[0].failure).reason == reason);
        CHECK(state(c) == state(Console{}));
    };
    Files files = titleFiles({base()});
    files[0].second[8'000'000] ^= 1; // tek bit
    expect(files, Reason::HashMismatch);
    files = titleFiles({base()});
    files[2].second[0x10] ^= 1; // CNMT'nin kendisi
    expect(files, Reason::HashMismatch);
    files = titleFiles({base()});
    files.erase(files.begin());
    expect(files, Reason::MissingContent);
    files = titleFiles({base()});
    files[0].first.replace(33, 3, "ncz"); // adı NCZ, içi değil
    expect(files, Reason::BadPackage);
    files = titleFiles({base()});
    files[0].second.pop_back();
    expect(files, Reason::BadPackage);
    expect({{"a.txt", {1}}}, Reason::BadPackage);

    files = titleFiles({base()}); // büyük harfli adlar
    for (auto& [name, data] : files) {
        std::transform(name.begin(), name.end(), name.begin(), [](char x) { return x >= 'a' && x <= 'z' ? static_cast<char>(x - 32) : x; });
    }
    Console upper;
    const auto loud = run(upper, makeNsp(files));
    CHECK(loud.titles.size() == 1 && loud.titles[0].outcome == Outcome::Installed);

    Console c;
    c.free = 9'005'000;
    CHECK(run(c, nsp).titles[0].failure.reason == Reason::NoSpace && c.placeholders.empty() && c.contents.empty());
    CHECK(run(c, {1, 2, 3}).failure.reason == Reason::BadPackage);

    // Base kurulamazsa aynı paketteki update denenmez.
    files = titleFiles({base(), update(65536, 3)});
    files[0].second[5] ^= 1;
    Console two;
    const auto report = run(two, makeNsp(files));
    CHECK(report.titles.size() == 2 && report.titles[0].outcome == Outcome::Failed && report.titles[1].outcome == Outcome::NotAttempted);
    CHECK(state(two) == state(Console{}));
}

// Sağlam ama alışılmadık paketler bozuk sayılmaz; SHA-256 yine de zorunludur.
void testUnusual() {
    // CNMT'deki kimlik hash'in yarısı değil: hash tutuyorsa kurulur, tutmuyorsa hayır.
    Files files = titleFiles({base()});
    Bytes& cnmt = files[2].second;
    const std::size_t info = 0xC00 + 0x38; // ilk içerik: hash, kimlik
    cnmt[info + 0x20] ^= 0xFF;
    files[0].first = toHex(std::span(cnmt).subspan(info + 0x20, 0x10)) + ".nca";
    files[2].first = toHex(sha(cnmt)).substr(0, 32) + ".cnmt.nca";
    Console c;
    CHECK(run(c, makeNsp(files)).titles.at(0).outcome == Outcome::Installed && c.contents.size() == 3);
    files[0].second[100] ^= 1;
    Console wrong;
    CHECK(run(wrong, makeNsp(files)).titles.at(0).failure.reason == Reason::HashMismatch && state(wrong) == state(Console{}));

    // Yanında kurulmayan türde bir CNMT var.
    FakeTitle delta{{kApp + 0x800, 65536, 0x83}, kApp, 0, {{kDeltaFragment, pattern(900, 4)}}};
    files = titleFiles({delta, base()});
    Console d;
    const auto mixed = run(d, makeNsp(files));
    CHECK(mixed.titles.size() == 1 && mixed.titles[0].outcome == Outcome::Installed && d.placeholders.empty());
    CHECK(run(d, nspOf({delta})).failure.reason == Reason::BadPackage && d.placeholders.empty());

    // İki oyunlu kart: beklenen oyun içindeyse hepsi kurulur, değilse hiçbiri.
    const std::uint64_t other = kApp + 0x10000;
    const FakeTitle second{{other, 0, kApplication}, other, 0, {{1, pattern(8000, 21)}}};
    const Bytes two = nspOf({second, base()});
    std::atomic<bool> cancel{false};
    for (const std::uint64_t expected : {kApp, other, other + 0x10000}) {
        Console card;
        FakeTarget target(card);
        const auto report = install::install(reader(two), target, cancel, {}, expected);
        const bool known = expected != other + 0x10000;
        CHECK((report.failure.reason == Reason::WrongGame) != known && card.records.size() == (known ? 2U : 0U));
    }

    // Kimlik okuma: içeriği eksik pakette de çalışır, iz bırakmaz.
    files = titleFiles({update(65536, 3)});
    files.erase(files.begin());
    Console seen;
    FakeTarget target(seen);
    const auto titles = readTitles(reader(makeNsp(files)), target, cancel);
    CHECK(titles.size() == 1 && titles[0].id == kApp + 0x800 && titles[0].version == 65536 && titles[0].applicationId == kApp);
    CHECK(state(seen) == state(Console{}) && readTitles(reader(two), target, cancel).size() == 2);
    CHECK(readTitles(reader({1, 2, 3}), target, cancel).empty());
    cancel = true;
    CHECK(readTitles(reader(two), target, cancel).empty() && state(seen) == state(Console{}));

    // Hiç okunamayan dosya "bozuk" değil "okunamadı" der.
    const bool unplugged = true;
    cancel = false;
    CHECK(inspect(reader(two, &unplugged), target, cancel).failure.reason == Reason::ReadFailed);
}

void testTickets() {
    const RightsId rights{1, 2, 3};
    const std::string name = toHex(rights);
    Files files = titleFiles({base()});
    Console c;
    c.rights[Bytes(files[0].second.begin(), files[0].second.begin() + 16)] = rights;
    CHECK(run(c, makeNsp(files)).titles[0].failure.reason == Reason::TicketMissing && c.contents.empty() && c.placeholders.empty());
    const Bytes ticket = pattern(0x2C0, 8);
    files.emplace_back(name + ".tik", ticket);
    files.emplace_back(name + ".cert", Bytes{'c'});
    c.failAt = "ticket";
    CHECK(run(c, makeNsp(files)).titles[0].failure.step == Step::Ticket && c.contents.empty() && c.placeholders.empty());
    c.failAt.clear();
    CHECK(run(c, makeNsp(files)).titles[0].outcome == Outcome::Installed);
    CHECK(c.tickets.size() == 1 && c.tickets["c"] == ticket); // bayt bayt aynı

    // İçerik konsolda zaten kayıtlıysa pakette ticket olmaması engel değildir.
    Console present;
    files = titleFiles({base()});
    const auto id = *contentIdFromName(files[0].first);
    present.rights = c.rights;
    present.contents[id] = files[0].second;
    CHECK(run(present, makeNsp(files)).titles[0].outcome == Outcome::Installed && present.contents.size() == 3);
}

void testInterruptions() {
    const Bytes nsp = nspOf({base()});
    std::atomic<bool> cancel{false};
    Console c;
    FakeTarget target(c);
    auto report = install::install(reader(nsp), target, cancel, [&](const Progress&) { cancel = true; });
    CHECK(report.cancelled && report.titles[0].outcome == Outcome::Cancelled && state(c) == state(Console{}));
    CHECK(inspect(reader(nsp), target, cancel).cancelled && state(c) == state(Console{}));
    // Kopyalama sürerken disk çıkar: 4 tampondan büyük içerik gerekir.
    cancel = false;
    bool unplugged = false;
    const Bytes big = nspOf({{{kApp, 0, kApplication}, kApp, 0, {{1, pattern(kCopyBufferSize * 7, 1)}}}});
    int reads = 0;
    const auto source = reader(big, &unplugged);
    report = install::install(
        [&](std::uint64_t offset, void* out, std::size_t size) {
            if (size == kCopyBufferSize && ++reads == 6) unplugged = true;
            return source(offset, out, size);
        },
        target, cancel);
    CHECK(report.titles[0].failure.reason == Reason::ReadFailed && state(c) == state(Console{}));
}

// Rastgele veri: sıkışmaz, bloklar düz saklanır.
Bytes noise(std::size_t size) {
    Bytes out(size);
    std::uint64_t x = 88172645463325252;
    for (auto& byte : out) {
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        byte = static_cast<std::uint8_t>(x);
    }
    return out;
}

void testCompressed() {
    Console plain;
    const FakeTitle mixed{{kApp, 0, kApplication}, kApp, 0, {{1, pattern(9'000'001, 1)}, {2, noise(700'001)}, {3, pattern(5000, 2)}}};
    const Files files = titleFiles({mixed});
    CHECK(run(plain, makeNsp(files)).titles[0].outcome == Outcome::Installed);
    // Açılan içerik bayt bayt özgün NCA: konsolun son hâli düz NSP ile aynı.
    for (const int exponent : {0, 14, 17, 20, 24}) {
        const Files small = compressed(files, {.blockExponent = exponent});
        CHECK(small[0].first.ends_with(".ncz") && small[1].first.ends_with(".ncz") && small[2].first.ends_with(".nca"));
        CHECK(exponent == 14 || small[0].second.size() < files[0].second.size() * 3 / 4);
        for (const Bytes& package : {makeNsp(small), makeXci(small), makeXci(small, 0x1000)}) {
            Console c;
            const auto report = run(c, package);
            CHECK(!report.titles.empty() && report.titles[0].outcome == Outcome::Installed);
            CHECK(c.contents == plain.contents && c.placeholders.empty() && c.records == plain.records);
        }
    }
    {
        // İlerleme ve gereken alan açılmış boyutu gösterir.
        Console c;
        FakeTarget target(c);
        const std::atomic<bool> cancel{false};
        const Bytes nsz = makeNsp(compressed(files, {.blockExponent = 20}));
        CHECK(inspect(reader(nsz), target, cancel).needed == 9'000'001 + 700'001 + 5000);
        Progress last;
        install::install(reader(nsz), target, cancel, [&](const Progress& p) { last = p; });
        CHECK(last.done == last.total && last.total == 9'705'002);
    }
    // İlk bölümün 0x4000'den önce başlaması da geçerli.
    Console early;
    CHECK(run(early, makeNsp(compressed(files, {.blockExponent = 0, .firstSection = 0x3000}))).titles[0].outcome == Outcome::Installed);
    CHECK(early.contents == plain.contents);

    // Bozuk veri: hiçbir yerde çökmez, hiçbir şey kaydedilmez.
    for (const int exponent : {0, 17}) {
        const Files good = compressed(files, {.blockExponent = exponent});
        const std::size_t size = good[0].second.size();
        for (std::size_t at : {std::size_t{0x4000}, std::size_t{0x4008}, std::size_t{0x4010}, std::size_t{0x4018}, std::size_t{0x4030},
                               std::size_t{0x40D0}, std::size_t{0x40D8}, std::size_t{0x40DB}, std::size_t{0x40DC}, std::size_t{0x40E0},
                               std::size_t{0x40E8}, size / 2, size * 3 / 4, size - 9}) {
            Files bad = good;
            bad[0].second[at] ^= 0x15;
            Console c;
            const auto report = run(c, makeNsp(bad));
            const auto reason = (report.titles.empty() ? report.failure : report.titles[0].failure).reason;
            // Aynı veriye açılan bozulma (örn. kullanılmayan bayt) da kabul; yanlış veri asla kaydedilmez.
            CHECK(reason == Reason::None ? c.contents == plain.contents : c.contents.empty());
            CHECK(c.placeholders.empty());
        }
        for (const std::size_t cut : {size - 1, size / 2, std::size_t{0x4100}, std::size_t{0x4005}, std::size_t{0x100}}) {
            Files bad = good;
            bad[0].second.resize(cut);
            Console c;
            const auto report = run(c, makeNsp(bad));
            const auto reason = (report.titles.empty() ? report.failure : report.titles[0].failure).reason;
            CHECK((reason == Reason::DecodeFailed || reason == Reason::BadPackage || reason == Reason::HashMismatch) && state(c) == state(Console{}));
        }
    }
    // İptal, disk kopması ve yazma hatası üç thread'i de durdurur.
    const Bytes big = makeNsp(compressed(titleFiles({{{kApp, 0, kApplication}, kApp, 0, {{1, noise(kCopyBufferSize * 9)}}}}), {.blockExponent = 20}));
    std::atomic<bool> cancel{false};
    Console c;
    FakeTarget target(c);
    CHECK(install::install(reader(big), target, cancel, [&](const Progress&) { cancel = true; }).cancelled && state(c) == state(Console{}));
    cancel = false;
    for (const int limit : {1, 3, 6}) {
        bool unplugged = false;
        int reads = 0;
        const auto source = reader(big, &unplugged);
        const auto report = install::install(
            [&](std::uint64_t offset, void* out, std::size_t size) {
                if (size == kCopyBufferSize && ++reads == limit) unplugged = true;
                return source(offset, out, size);
            },
            target, cancel);
        CHECK(report.titles[0].failure.reason == Reason::ReadFailed && state(c) == state(Console{}));
    }
    c.failAt = "write";
    CHECK(run(c, big).failure.reason == Reason::System && state(c) == state(Console{}));
}

void testCard() {
    const FakeTitle card{{kApp, 0, kApplication}, kApp, 0, {{1, cardPattern(300'000, 1)}, {3, pattern(5000, 2)}}};
    const Files files = titleFiles({card});
    for (const Bytes& package : {makeXci(files), makeXci(files, 0x1000), makeXci(compressed(files))}) {
        Console c;
        FakeTarget target(c);
        const std::atomic<bool> cancel{false};
        const auto seen = inspect(reader(package), target, cancel);
        CHECK(seen.titles.size() == 1 && seen.titles[0].gameCard);
        CHECK(run(c, package).titles[0].outcome == Outcome::Installed);
        CHECK(c.contents.at(*contentIdFromName(files[0].first)) == files[0].second); // NCA değiştirilmez
    }
    Console c;
    FakeTarget target(c);
    const std::atomic<bool> cancel{false};
    CHECK(!inspect(reader(makeXci(titleFiles({base()}))), target, cancel).titles[0].gameCard); // eShop içeriğinden dönüştürülmüş
}

void testRate() {
    core::AverageRate average;
    average.add(9'000, 90'000'000, false);
    CHECK(!average.bytesPerSecond());
    average.add(20'000, 200'000'000, false);
    average.add(80'000, 200'000'000, true); // bir dakika duraklatıldı
    CHECK(average.bytesPerSecond() == 10'000'000 && average.activeSeconds() == 20);
    CHECK(core::estimatedMinutes(0, 10) == 1 && core::estimatedMinutes(600, 10) == 1);
    CHECK(core::estimatedMinutes(610, 10) == 2 && core::estimatedMinutes(5, 0) == 1);
    core::TransferRate rate;
    CHECK(!rate.bytesPerSecond() && !rate.secondsLeft(10));
    rate.add(0, 0);
    rate.add(500, 100);
    CHECK(!rate.bytesPerSecond());
    rate.add(2000, 2000);
    CHECK(rate.bytesPerSecond() == 1000U && rate.secondsLeft(4500) == 3U);
    for (std::uint64_t t = 3000; t <= 20000; t += 1000) rate.add(t, 2000 + (t - 2000) * 3);
    CHECK(rate.bytesPerSecond() == 3000U);
}

} // namespace

void testInstaller() {
    testMeta();
    testInstall();
    testWarnings();
    testFailures();
    testUnusual();
    testTickets();
    testInterruptions();
    testRate();
}

void testFormats() {
    testCompressed();
    testCard();
}
