// MTP yanıtlayıcısı, sahte kabloyla bağlı sahte PC'ye karşı; gerçek dosyalar geçici klasörde.
#include "mtp/dataset.hpp"
#include "mtp/responder.hpp"
#include "tests/check.hpp"
#include "tests/fake_pc.hpp"
#include "tests/tests.hpp"

#include <filesystem>
#include <fstream>
#include <map>

namespace fs = std::filesystem;
using fake::Data;

namespace {

constexpr std::uint32_t kStore = 0x00010001;
constexpr std::uint32_t kRoot = 0xFFFFFFFF;
constexpr std::uint16_t kOk = 0x2001;

Data pattern(std::size_t size, unsigned seed) {
    Data out(size);
    for (std::size_t i = 0; i < size; ++i) out[i] = static_cast<std::uint8_t>(i * 31 + (i >> 8) * seed + seed);
    return out;
}

Data content(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

void write(const fs::path& path, const Data& data) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
}

struct Rig {
    fs::path root = fs::temp_directory_path() / "toplu-mtp-test";
    std::uint64_t free = 1ULL << 40;
    fake::Cable cable;
    fake::Pc pc{cable};
    std::unique_ptr<mtp::Responder> responder;
    std::thread thread;

    explicit Rig(std::size_t packet = 512, bool closing = true) {
        fs::remove_all(root);
        fs::create_directories(root);
        cable.packet = packet;
        cable.closingPacket = closing;
        responder = std::make_unique<mtp::Responder>(
            cable, mtp::Config{root.string() + "/", "SD kart", "1.0", [this] { return mtp::Space{free, 1ULL << 41}; }});
        thread = std::thread([this] { responder->run(); });
    }
    ~Rig() {
        cable.stop();
        thread.join();
        CHECK(cable.violations == 0);
        fs::remove_all(root);
    }
    void open() { CHECK(pc.ask(0x1002, {1}).code == kOk); }

    // Klasördeki adlar -> tutamaç
    std::map<std::string, std::uint32_t> names(std::uint32_t parent) {
        std::map<std::string, std::uint32_t> out;
        const auto reply = pc.ask(0x1007, {kStore, 0, parent});
        CHECK(reply.code == kOk);
        for (std::size_t at = 4; at + 4 <= reply.data.size(); at += 4) {
            const auto handle = static_cast<std::uint32_t>(fake::Pc::read(reply.data, at, 4));
            const auto name = pc.ask(0x9803, {handle, 0xDC07});
            CHECK(name.code == kOk);
            out[mtp::Reader(name.data).string()] = handle;
        }
        CHECK(fake::Pc::read(reply.data, 0, 4) == out.size());
        return out;
    }
};

void testDataset() {
    for (const std::string text : {"", "liste.txt", "Şöğüş İçin ığ", "oyun 🎮 — 塞尔达"}) {
        mtp::Writer out;
        out.string(text);
        mtp::Reader in(out.data());
        CHECK(in.string() == text && in.ok());
    }
    mtp::Writer bad;
    bad.string("a\xFF" "b");
    CHECK(mtp::Reader(bad.data()).string() == "a\uFFFDb");
    mtp::Writer longName;
    longName.string(std::string(400, 'x'));
    CHECK(longName.data().size() == 1 + 255 * 2);
    const Data cut{9, 'a', 0};
    mtp::Reader in(cut);
    CHECK(in.string().empty() && !in.ok());
    CHECK(in.u32() == 0 && !in.ok());
}

void testSessionAndInfo() {
    Rig rig;
    CHECK(rig.pc.ask(0x1004).code == 0x2003); // oturum yok
    const auto info = rig.pc.ask(0x1001);
    CHECK(info.code == kOk && fake::Pc::read(info.data, 0, 2) == 100 && fake::Pc::read(info.data, 2, 4) == 6);
    CHECK(info.declared == info.data.size() + 12);
    CHECK(!rig.responder->status().connected);
    rig.open();
    CHECK(rig.responder->status().connected);
    CHECK(rig.pc.ask(0x1002, {2}).code == 0x201E);
    const auto stores = rig.pc.ask(0x1004);
    CHECK(stores.code == kOk && fake::Pc::read(stores.data, 4, 4) == kStore);
    const auto space = rig.pc.ask(0x1005, {kStore});
    CHECK(space.code == kOk && fake::Pc::read(space.data, 6, 8) == 1ULL << 41 && fake::Pc::read(space.data, 14, 8) == 1ULL << 40);
    CHECK(rig.pc.ask(0x1005, {7}).code == 0x2008);
    CHECK(rig.pc.ask(0x9999).code == 0x2005);
    for (const std::uint32_t prop : {0xDC01, 0xDC02, 0xDC03, 0xDC04, 0xDC07, 0xDC09, 0xDC0B, 0xDC41, 0xDC44}) {
        CHECK(rig.pc.ask(0x9802, {prop, 0x3000}).code == kOk);
    }
    CHECK(rig.pc.ask(0x9802, {0xDC99, 0x3000}).code == 0xA801);
    CHECK(rig.pc.ask(0x1014, {0xD402}).code == kOk && rig.pc.ask(0x1015, {0xD402}).code == kOk);
    CHECK(rig.pc.ask(0x1003).code == kOk);
    CHECK(!rig.responder->status().connected);
    CHECK(rig.pc.ask(0x1004).code == 0x2003);
}

// Boyutlar paket ve arabellek sınırlarının iki yanında; kapanış paketi olan ve olmayan PC'ler.
void testTransferSizes(std::size_t packet, bool closing, bool split) {
    Rig rig(packet, closing);
    rig.pc.splitHeader = split;
    rig.open();
    constexpr std::size_t MB = 1024 * 1024;
    unsigned seed = 1;
    for (const std::size_t size : {std::size_t{0}, std::size_t{1}, packet - 13, packet - 12, packet - 11, packet, 3 * packet, 3 * packet - 12,
                                   MB - 12, MB - 1, MB, MB + packet - 12, MB + packet, 3 * MB + 77}) {
        const auto data = pattern(size, ++seed);
        const auto name = u"d" + std::u16string(1, static_cast<char16_t>(u'a' + seed)) + u".bin";
        const auto sent = rig.pc.upload(kRoot, name, data);
        CHECK(sent.code == kOk && sent.params.size() == 3);
        if (sent.params.size() != 3) return;
        CHECK(content(rig.root / fs::path(name)) == data);
        const auto back = rig.pc.ask(0x1009, {sent.params[2]});
        CHECK(back.code == kOk && back.data == data && back.declared == size + 12);
    }
    const auto status = rig.responder->status();
    CHECK(status.finished == 28 && status.recent.size() == 28 && status.file.empty());
}

void testFolders() {
    Rig rig;
    write(rig.root / "switch/toplu-yukleyici/lists/eski.txt", pattern(20, 1));
    write(rig.root / "Şarkı.txt", pattern(5, 2));
    rig.open();
    auto root = rig.names(kRoot);
    CHECK(root.size() == 2 && root.contains("switch") && root.contains("Şarkı.txt"));
    CHECK(rig.names(0).size() == 5); // hepsi
    CHECK(rig.pc.ask(0x1006, {kStore, 0, 0}).params == std::vector<std::uint32_t>{5});
    const auto app = rig.names(root["switch"])["toplu-yukleyici"];
    const auto lists = rig.names(app)["lists"];
    CHECK(rig.pc.upload(lists, u"oyunlarım.txt", pattern(700, 3)).code == kOk);
    CHECK(content(rig.root / "switch/toplu-yukleyici/lists/oyunlarım.txt") == pattern(700, 3));

    const auto folder = rig.pc.ask(0x100C, {kStore, kRoot}, fake::Pc::objectInfo(u"Yeni Klasör", 0, true));
    CHECK(folder.code == kOk && fs::is_directory(rig.root / "Yeni Klasör"));
    // Var olan klasöre birleştirilir, içindekiler silinmez.
    CHECK(rig.pc.ask(0x100C, {kStore, app}, fake::Pc::objectInfo(u"lists", 0, true)).params.at(2) == lists);
    CHECK(fs::exists(rig.root / "switch/toplu-yukleyici/lists/eski.txt"));

    // Taşıma ve ad değiştirme: tutamaç aynı dosyayı göstermeye devam eder.
    const auto old = rig.names(lists)["eski.txt"];
    CHECK(rig.pc.ask(0x1019, {old, kStore, folder.params.at(2)}).code == kOk);
    CHECK(fs::exists(rig.root / "Yeni Klasör/eski.txt"));
    Data name;
    fake::Pc::text(name, u"Yeni Ad.txt");
    CHECK(rig.pc.ask(0x9804, {old, 0xDC07}, name).code == kOk);
    CHECK(content(rig.root / "Yeni Klasör/Yeni Ad.txt") == pattern(20, 1));
    CHECK(rig.pc.ask(0x1009, {old}).data == pattern(20, 1));
    CHECK(rig.pc.ask(0x1019, {root["switch"], kStore, lists}).code != kOk); // kendi içine taşınamaz
    CHECK(rig.pc.ask(0x101B, {old, 5, 10}).params == std::vector<std::uint32_t>{10});
    CHECK(rig.pc.ask(0x101B, {old, 15, 100}).data.size() == 5);

    // Windows klasörü tek istekle okur: bütün özellikler, derinlik 1.
    const auto props = rig.pc.ask(0x9805, {lists, 0, kRoot, 0, 1});
    CHECK(props.code == kOk && fake::Pc::read(props.data, 0, 4) == 2 * 9);
    CHECK(rig.pc.ask(0x9805, {lists, 0, 0, 4, 0}).code == 0xA807);
    CHECK(fake::Pc::read(rig.pc.ask(0x9805, {0, 0, 0xDC07, 0, 1}).data, 0, 4) == 3);

    CHECK(rig.pc.ask(0x100B, {folder.params.at(2)}).code == kOk);
    CHECK(!fs::exists(rig.root / "Yeni Klasör") && fs::exists(rig.root / "switch"));
    CHECK(rig.pc.ask(0x1008, {old}).code == 0x2009); // silinen klasörün içindeydi
    CHECK(rig.pc.ask(0x100B, {kRoot}).code != kOk && fs::exists(rig.root / "switch"));
}

void testRefusals() {
    Rig rig;
    write(rig.root / "liste.txt", pattern(50, 1));
    rig.open();
    for (const auto* name : {u"../kaçak.txt", u"a/b.txt", u"..", u"", u"x:y"}) {
        CHECK(rig.pc.ask(0x100C, {kStore, kRoot}, fake::Pc::objectInfo(name, 5)).code == 0x201D);
    }
    CHECK(!fs::exists(rig.root.parent_path() / "kaçak.txt"));
    CHECK(rig.pc.ask(0x100C, {kStore, 999}, fake::Pc::objectInfo(u"a", 5)).code == 0x201A);
    CHECK(rig.pc.ask(0x100C, {5, kRoot}, fake::Pc::objectInfo(u"a", 5)).code == 0x2008);
    CHECK(rig.pc.ask(0x100C, {kStore, kRoot}, Data{1, 2, 3}).code == 0x201D);
    CHECK(rig.pc.ask(0x100D, {}, pattern(3000, 1)).code == 0x2015); // bilgisi gelmemiş dosya
    rig.free = 100;
    CHECK(rig.pc.upload(kRoot, u"büyük.bin", pattern(101, 1)).code == 0x200C);
    rig.free = 1ULL << 40;
    CHECK(rig.pc.ask(0x1009, {12345}).code == 0x2009);
    rig.cable.send(pattern(300, 7)); // anlamsız paket yok sayılır
    CHECK(rig.pc.ask(0x1004).code == kOk);
    CHECK(rig.names(kRoot).size() == 1);
}

void testInterruptions() {
    Rig rig;
    write(rig.root / "liste.txt", pattern(50, 1));
    rig.open();
    const auto data = pattern(2 * 1024 * 1024, 5);
    const auto half = [&] {
        CHECK(rig.pc.ask(0x100C, {kStore, kRoot}, fake::Pc::objectInfo(u"liste.txt", static_cast<std::uint32_t>(data.size()))).code == kOk);
        rig.pc.command(0x100D, {});
        rig.pc.data(0x100D, Data(data.begin(), data.begin() + 1024 * 1024 + 500), static_cast<std::uint32_t>(data.size() + 12));
    };
    // Erken kesilen aktarım: yanıt "eksik", eski dosya yerinde.
    half();
    CHECK(rig.pc.reply().code == 0x2007);
    CHECK(content(rig.root / "liste.txt") == pattern(50, 1) && rig.names(kRoot).size() == 1);

    // PC iptal eder, sonra aynı oturumda sürer.
    rig.pc.command(0x100C, {kStore, kRoot});
    rig.pc.data(0x100C, fake::Pc::objectInfo(u"yeni.bin", 1 << 20));
    CHECK(rig.pc.reply().code == kOk);
    rig.pc.command(0x100D, {});
    rig.cable.interrupt(mtp::Link::Cancelled);
    CHECK(rig.pc.ask(0x1004).code == kOk);
    CHECK(rig.names(kRoot).size() == 1);

    // Kablo çıkar: oturum kapanır, yarım dosya kalmaz, yeniden bağlanılır.
    rig.cable.interrupt(mtp::Link::Disconnected);
    CHECK(rig.pc.ask(0x1004).code == 0x2003);
    rig.open();
    CHECK(rig.pc.upload(kRoot, u"liste.txt", data).code == kOk); // üzerine yazma
    CHECK(content(rig.root / "liste.txt") == data && rig.names(kRoot).size() == 1);
}

// 4 GB üstünde boyut alanları 0xFFFFFFFF olur; sonu kısa paket belirler.
void testHugeFiles() {
    for (const std::size_t size : {std::size_t{1000}, std::size_t{512 * 9 - 12}, std::size_t{1024 * 1024 + 500}, std::size_t{2 * 1024 * 1024 + 9}}) {
        Rig rig;
        rig.open();
        const auto data = pattern(size, 3);
        CHECK(rig.pc.ask(0x100C, {kStore, kRoot}, fake::Pc::objectInfo(u"dev.nsp", 0xFFFFFFFF)).code == kOk);
        CHECK(rig.pc.ask(0x100D, {}, data, 0xFFFFFFFF).code == kOk);
        CHECK(content(rig.root / "dev.nsp") == data);
    }
    Rig rig;
    write(rig.root / "seyrek.nsp", {});
    fs::resize_file(rig.root / "seyrek.nsp", 5ULL << 30);
    rig.open();
    const auto handle = rig.names(kRoot)["seyrek.nsp"];
    const auto info = rig.pc.ask(0x1008, {handle});
    CHECK(info.code == kOk && fake::Pc::read(info.data, 8, 4) == 0xFFFFFFFF);
    CHECK(fake::Pc::read(rig.pc.ask(0x9803, {handle, 0xDC04}).data, 0, 8) == 5ULL << 30);
}

} // namespace

void testMtp() {
    testDataset();
    testSessionAndInfo();
    testTransferSizes(512, true, false);
    testTransferSizes(512, false, false);
    testTransferSizes(1024, true, true);
    testTransferSizes(64, true, false);
    testFolders();
    testRefusals();
    testInterruptions();
    testHugeFiles();
}
