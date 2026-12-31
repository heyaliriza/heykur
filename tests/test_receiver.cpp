// PC'den atılan paketler: akıştan kurulum, base → update → DLC sırası, MTP'deki ikinci depo.
#include "core/launch_version.hpp"
#include "install/package_receiver.hpp"
#include "mtp/dataset.hpp"
#include "mtp/responder.hpp"
#include "tests/check.hpp"
#include "tests/fake_ncz.hpp"
#include "tests/fake_pc.hpp"
#include "tests/fake_target.hpp"
#include "tests/tests.hpp"

#include <filesystem>
#include <random>

using namespace install;
using namespace fake;
using State = ReceivedItem::State;
namespace fs = std::filesystem;

namespace {

constexpr std::uint64_t kApp = 0x0100000000010000;
constexpr std::uint32_t kStore = 0x00020001;

FakeTitle base(std::size_t size = 9'000'001, std::uint64_t app = kApp) {
    return {{app, 0, kApplication}, app, 0, {{1, pattern(size, 1)}, {3, pattern(5000, 2)}}};
}
FakeTitle update(std::uint32_t version = 65536, std::uint8_t seed = 3) {
    return {{kApp + 0x800, version, kPatch}, kApp, 0, {{1, pattern(70'000, seed)}, {3, pattern(6000, 9)}, {kDeltaFragment, pattern(1000, 77)}}};
}
FakeTitle dlc() { return {{kApp + 0x1001, 0, kAddOn}, kApp, 0, {{2, pattern(3000, 5)}}}; }
Bytes nspOf(const std::vector<FakeTitle>& titles) { return makeNsp(titleFiles(titles)); }

auto kept(const Console& c) { return std::tuple(c.contents, c.metas, c.metaData, c.tickets); }
bool isEmpty(const Console& c) { return c.contents.empty() && c.placeholders.empty() && c.metas.empty() && c.records.empty(); }

struct Rig {
    Console console;
    std::unique_ptr<PackageReceiver> receiver;
    explicit Rig(std::chrono::milliseconds idle = std::chrono::hours(1)) {
        receiver = std::make_unique<PackageReceiver>(PackageReceiver::Hooks{
            .openTarget = [this](Rc&) { return std::make_unique<FakeTarget>(console); }, .idle = idle});
    }
    // PC'nin parçaları paket ve tampon sınırlarına denk gelmez.
    bool send(const Bytes& data, bool complete = true, std::size_t part = 700'001) {
        receiver->begin("a.nsp", data.size());
        for (std::size_t at = 0; at < data.size(); at += part) receiver->write(data.data() + at, std::min(part, data.size() - at));
        return receiver->end(complete);
    }
    State last() { return receiver->items().front().state; }
};

void testForwardReader() {
    const Bytes data = pattern(600'000, 4);
    std::size_t at = 0;
    ForwardReader reader([&](void* out, std::size_t size) {
        if (size > data.size() - at) return false;
        std::memcpy(out, data.data() + at, size);
        at += size;
        return true;
    });
    const auto same = [&](std::uint64_t offset, std::size_t size) {
        Bytes out(size);
        return reader.read(offset, out.data(), size) && std::equal(out.begin(), out.end(), data.begin() + static_cast<std::ptrdiff_t>(offset));
    };
    reader.keep(true);
    CHECK(same(0, 4) && same(0, 16) && same(300, 8) && same(2, 400) && same(100, 50)); // küçük boşluk da saklanır
    reader.keep(false);
    CHECK(same(350, 1000) && same(360, 40) && !same(500, 10)); // 402'den sonrası saklanmadı
    reader.keep(true);
    CHECK(same(200'000, 10) && !same(100'000, 10)); // büyük boşluk saklanmaz
    CHECK(same(200'005, 5) && same(599'990, 10) && !same(599'995, 10));
}

// Dört biçimin de akıştan kurulumu, USB'den kurulumla aynı sonucu verir.
void testStreamedFormats() {
    const auto files = titleFiles({base(), update(), dlc()});
    for (const Bytes& package : {makeNsp(files), makeNsp(compressed(files)), makeXci(files), makeXci(files, 0x1000), makeXci(compressed(files))}) {
        Console disk;
        std::atomic<bool> cancel{false};
        {
            FakeTarget target(disk);
            const auto read = [&package](std::uint64_t offset, void* out, std::size_t size) {
                if (offset > package.size() || size > package.size() - offset) return false;
                std::memcpy(out, package.data() + offset, size);
                return true;
            };
            CHECK(install::install(read, target, cancel).titles.size() == 3);
        }
        Rig rig;
        Bytes padded = package; // kırpılmamış kartın sonundaki dolgu
        padded.resize(padded.size() + 20'000'000);
        CHECK(rig.send(padded));
        rig.receiver.reset();
        CHECK(kept(rig.console) == kept(disk) && rig.console.contents.size() == 8 && rig.console.placeholders.empty());
        CHECK(rig.console.launchVersion == 65536);
    }
}

std::vector<std::uint8_t> order(const Console& c) {
    std::vector<std::uint8_t> out;
    for (const auto& record : c.records) out.push_back(record.second.type);
    return out;
}

void testOrder() {
    const std::vector<std::uint8_t> right{kApplication, kPatch, kAddOn};
    std::vector<Bytes> parts{nspOf({base()}), nspOf({update()}), nspOf({dlc()})};
    for (std::vector<int> turn{0, 1, 2};;) {
        Rig rig;
        for (const int i : turn) {
            CHECK(rig.send(parts[static_cast<std::size_t>(i)]));
            // Base gelene dek konsola hiçbir şey kaydedilmez.
            const auto done = order(rig.console);
            CHECK(done.empty() || done.front() == kApplication);
        }
        CHECK(order(rig.console) == (std::vector<std::uint8_t>{kApplication, kPatch})); // DLC'nin update'i hâlâ gelebilir
        rig.receiver.reset();
        CHECK(order(rig.console) == right && rig.console.placeholders.empty() && rig.console.launchVersion == 65536);
        if (!std::next_permutation(turn.begin(), turn.end())) break;
    }

    // Dosya gelmeyince DLC kendiliğinden kaydedilir.
    Rig quick(std::chrono::milliseconds(50));
    CHECK(quick.send(parts[0]) && quick.send(parts[2]));
    for (int i = 0; i < 100 && quick.last() != State::Installed; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    CHECK(quick.last() == State::Installed);
    CHECK(quick.send(parts[1]) && quick.last() == State::Installed);
    CHECK(quick.send(parts[1]) && quick.last() == State::Skipped);

    // Base'i hiç gelmeyen kurulmaz, geçici içeriği kalmaz.
    Rig alone;
    CHECK(alone.send(parts[1]) && alone.last() == State::WaitingBase);
    CHECK(alone.send(parts[2]) && alone.last() == State::WaitingBase && alone.console.metas.empty());
    CHECK(alone.send(nspOf({base(5000, kApp + 0x100000)})) && alone.last() == State::Installed); // başka oyun
    CHECK(alone.receiver->items()[1].state == State::WaitingBase);
    alone.receiver.reset();
    CHECK(alone.console.placeholders.empty() && alone.console.metas.size() == 1 && alone.console.contents.size() == 3);

    // Base'i zaten yüklü oyuna yalnız update; bekleyen iki update'ten eskisi kalmaz.
    Rig two;
    CHECK(two.send(nspOf({update(131072, 6)})) && two.send(parts[1]) && two.send(parts[0]));
    two.receiver.reset();
    CHECK(two.console.metas.size() == 2 && two.console.launchVersion == 131072 && two.console.placeholders.empty());
}

void testStaleVersion() {
    // Konsolda eski bir kurulumdan "v9 gerekli" kaydı kalmış: yalnız base kurulunca sıfırlanmalı.
    Rig rig;
    rig.console.launchVersion = 9 * 65536;
    CHECK(rig.send(nspOf({base()})) && rig.console.launchVersion == 0);

    using enum core::VersionState;
    CHECK(core::versionState({.installed = 65536, .required = 65536}) == Fine);
    CHECK(core::versionState({.installed = 65536, .required = 0, .known = 65536}) == Fine);
    CHECK(core::versionState({.installed = 0, .required = 65536}) == Refused);
    CHECK(core::versionState({.installed = 0, .dlc = 65536, .known = 131072}) == NeedsNewer);
    CHECK(core::versionState({.installed = 65536, .required = 65536, .known = 131072}) == NewerKnown);
}

void testFailures() {
    const auto files = titleFiles({base(), update(), dlc()});
    const Bytes good = makeNsp(files);
    const auto expect = [&](const Bytes& data, Reason reason, bool complete = true) {
        Rig rig;
        CHECK(!rig.send(data, complete) && rig.last() == State::Failed);
        CHECK(rig.receiver->items().front().failure.reason == reason && isEmpty(rig.console));
        CHECK(rig.send(good) && rig.last() != State::Failed); // sonraki dosya etkilenmez
    };
    auto broken = files;
    broken[0].second[5'000'000] ^= 1;
    expect(makeNsp(broken), Reason::HashMismatch);
    broken = files;
    broken[1].second[10] ^= 1;
    expect(makeNsp(broken), Reason::HashMismatch);
    broken = files;
    broken.erase(broken.begin() + 1);
    expect(makeNsp(broken), Reason::MissingContent);
    expect(pattern(3'000'000, 9), Reason::BadPackage);
    for (const std::size_t size : {std::size_t{3}, std::size_t{100}, std::size_t{4'000'000}, good.size() - 10}) {
        expect(Bytes(good.begin(), good.begin() + static_cast<std::ptrdiff_t>(size)), size == 100 ? Reason::BadPackage : Reason::ReadFailed);
        expect(Bytes(good.begin(), good.begin() + static_cast<std::ptrdiff_t>(size)), Reason::ReadFailed, false);
    }
    for (const char* step : {"freeSpace", "create", "write", "readMeta", "rightsId", "register", "setMeta", "pushRecord"}) {
        Rig rig;
        rig.console.failAt = step;
        CHECK(!rig.send(good) && rig.last() == State::Failed);
        const auto failure = rig.receiver->items().front().failure;
        CHECK(failure.reason == Reason::System && failure.rc == FakeTarget::kError);
        rig.receiver.reset();
        CHECK(isEmpty(rig.console));
    }
    Rig full;
    full.console.free = 1000;
    CHECK(!full.send(good) && full.receiver->items().front().failure.reason == Reason::NoSpace && isEmpty(full.console));

    PackageReceiver shut({.openTarget = [](Rc& rc) { rc = 0x345; return nullptr; }});
    shut.begin("a.nsp", std::nullopt);
    for (int i = 0; i < 40; ++i) shut.write(good.data(), 1'000'000); // tampondan büyük: beklemeden yutulmalı
    CHECK(!shut.end(true) && shut.items().front().failure.step == Step::Target && shut.items().front().failure.rc == 0x345);
    PackageReceiver thrown({.openTarget = [](Rc&) -> std::unique_ptr<Target> { throw std::bad_alloc(); }});
    thrown.begin("a.nsp", std::nullopt);
    CHECK(!thrown.end(true) && thrown.items().front().failure.reason == Reason::Unexpected);
}

// Bozuk paketler: çökme yok, konsolda artık yok.
void testRandomDamage() {
    std::mt19937 random(7);
    const auto files = titleFiles({base(30'000), update(), dlc()});
    for (const Bytes& good : {makeNsp(files), makeXci(files), makeNsp(compressed(files))}) {
        for (int round = 0; round < 150; ++round) {
            Bytes bad = good;
            const std::size_t span = round % 2 ? bad.size() : std::min<std::size_t>(bad.size(), 1500);
            for (int i = 0; i < 4; ++i) bad[random() % span] = static_cast<std::uint8_t>(random());
            Rig rig;
            rig.console.free = 8 << 20;
            const bool ok = rig.send(bad, true, 4096 + random() % 50'000);
            CHECK(ok || isEmpty(rig.console));
            rig.receiver.reset();
            CHECK(rig.console.placeholders.empty());
        }
    }
}

void testStorage() {
    const fs::path root = fs::temp_directory_path() / "toplu-receiver-test";
    fs::remove_all(root);
    fs::create_directories(root / "switch");
    Rig rig;
    Cable cable;
    fake::Pc pc(cable);
    mtp::Responder responder(cable, {root.string() + "/", "SD kart", "1.0", [] { return mtp::Space{1ULL << 40, 1ULL << 41}; },
                                     rig.receiver.get(), "SD karta yükle"});
    std::thread thread([&] { responder.run(); });
    const auto handles = [&](std::uint32_t storage, std::uint32_t parent) {
        const auto reply = pc.ask(0x1007, {storage, 0, parent});
        CHECK(reply.code == 0x2001);
        std::vector<std::uint32_t> out;
        for (std::size_t at = 4; at + 4 <= reply.data.size(); at += 4) out.push_back(static_cast<std::uint32_t>(fake::Pc::read(reply.data, at, 4)));
        return out;
    };
    const auto upload = [&](std::uint32_t parent, const std::u16string& name, const Data& data, std::uint32_t size = 0) {
        const auto info = pc.ask(0x100C, {kStore, parent}, fake::Pc::objectInfo(name, size ? size : static_cast<std::uint32_t>(data.size())));
        if (info.code != 0x2001) return info;
        auto out = pc.ask(0x100D, {}, data, size);
        out.params = info.params;
        return out;
    };
    pc.ask(0x1002, {1});
    const auto stores = pc.ask(0x1004);
    CHECK(fake::Pc::read(stores.data, 0, 4) == 2 && fake::Pc::read(stores.data, 8, 4) == kStore);
    CHECK(pc.ask(0x1005, {kStore}).code == 0x2001);
    CHECK(handles(kStore, 0xFFFFFFFF).empty() && handles(0x00010001, 0xFFFFFFFF).size() == 1);

    CHECK(upload(0xFFFFFFFF, u"not.txt", pattern(50, 1)).code == 0x200F);
    const auto folder = pc.ask(0x100C, {kStore, 0xFFFFFFFF}, fake::Pc::objectInfo(u"Oyunlar", 0, true));
    CHECK(folder.code == 0x2001 && handles(kStore, 0xFFFFFFFF) == std::vector{folder.params.at(2)});
    const auto patch = upload(folder.params.at(2), u"b.NSP", nspOf({update()}));
    CHECK(patch.code == 0x2001 && rig.last() == State::WaitingBase);
    // 4 GB üstü dosyada boyut bilinmez.
    const auto game = upload(folder.params.at(2), u"a.nsp", nspOf({base()}), 0xFFFFFFFF);
    CHECK(game.code == 0x2001 && order(rig.console) == (std::vector<std::uint8_t>{kApplication, kPatch}));
    CHECK(handles(kStore, folder.params.at(2)).size() == 2 && handles(kStore, 0).size() == 3 && handles(0xFFFFFFFF, 0).size() == 4);

    const auto info = pc.ask(0x1008, {game.params.at(2)});
    CHECK(info.code == 0x2001 && fake::Pc::read(info.data, 0, 4) == kStore && fake::Pc::read(info.data, 38, 4) == folder.params.at(2));
    const auto top = pc.ask(0x1008, {folder.params.at(2)});
    CHECK(fake::Pc::read(top.data, 38, 4) == 0);
    CHECK(fake::Pc::read(pc.ask(0x9803, {game.params.at(2), 0xDC01}).data, 0, 4) == kStore);
    CHECK(fake::Pc::read(pc.ask(0x9805, {folder.params.at(2), 0, 0xDC04, 0, 1}).data, 0, 4) == 3);
    CHECK(pc.ask(0x1009, {game.params.at(2)}).code == 0x200F); // geri okunmaz
    CHECK(pc.ask(0x1019, {game.params.at(2), 0x00010001, 0}).code == 0x200F);
    const auto card = handles(0x00010001, 0xFFFFFFFF).at(0);
    CHECK(pc.ask(0x1019, {card, kStore, 0}).code == 0x200F && fs::exists(root / "switch"));
    CHECK(pc.ask(0x100B, {folder.params.at(2)}).code == 0x2001 && handles(kStore, 0).empty());
    CHECK(rig.console.metas.size() == 2); // listeden silmek oyunu kaldırmaz

    // Aktarım yarıda kesilir, sonra aynı bağlantıda ya da yeniden takınca sürer.
    const Bytes other = nspOf({base(3'000'000, kApp + 0x100000)});
    for (const auto reason : {mtp::Link::Cancelled, mtp::Link::Disconnected}) {
        CHECK(pc.ask(0x100C, {kStore, 0xFFFFFFFF}, fake::Pc::objectInfo(u"c.nsp", static_cast<std::uint32_t>(other.size()))).code == 0x2001);
        pc.command(0x100D, {});
        pc.data(0x100D, Data(other.begin(), other.begin() + 512 * 1000 - 12), static_cast<std::uint32_t>(other.size() + 12));
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        cable.interrupt(reason);
        pc.ask(0x1002, {1});
        CHECK(rig.last() == State::Failed && rig.console.placeholders.empty() && handles(kStore, 0).empty());
    }
    Bytes bad = other;
    bad[bad.size() / 2] ^= 1;
    CHECK(upload(0xFFFFFFFF, u"c.nsp", bad).code == 0x2002 && handles(kStore, 0).empty());
    CHECK(upload(0xFFFFFFFF, u"c.nsp", other).code == 0x2001 && rig.console.metas.size() == 3);
    CHECK(std::distance(fs::recursive_directory_iterator(root), {}) == 1); // karta kopya yazılmadı

    // Ekran aktarım sürerken kapanır.
    pc.ask(0x100C, {kStore, 0xFFFFFFFF}, fake::Pc::objectInfo(u"d.nsp", static_cast<std::uint32_t>(other.size())));
    pc.command(0x100D, {});
    pc.data(0x100D, Data(other.begin(), other.begin() + 512 * 1000 - 12), static_cast<std::uint32_t>(other.size() + 12));
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    cable.stop();
    thread.join();
    rig.receiver.reset();
    CHECK(rig.console.placeholders.empty() && rig.console.metas.size() == 3 && cable.violations == 0);
    fs::remove_all(root);
}

} // namespace

void testReceiver() {
    testForwardReader();
    testStreamedFormats();
    testOrder();
    testStaleVersion();
    testFailures();
    testRandomDamage();
    testStorage();
}
