// MTP (Media Transfer Protocol) yanıtlayıcısı: bir klasörü PC'ye disk gibi gösterir.
// libnx'ten bağımsızdır. İşlem ve özellik kodları USB-IF MTP 1.1 belgesindendir;
// akış AOSP'nin MtpServer'ı (Apache-2.0) örnek alınarak yeniden yazıldı.
#pragma once

#include "mtp/package_sink.hpp"
#include "mtp/transport.hpp"

#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace mtp {

struct Space {
    std::uint64_t free = 0;
    std::uint64_t total = 0;
};

struct Config {
    std::string root;        // "sdmc:/"
    std::string storageName; // PC'de görünen ad
    std::string version;
    std::function<Space()> space;
    // İkinci depo: atılan paket dosya olarak yazılmaz, kurulur. Boşsa PC'de görünmez.
    PackageSink* packages = nullptr;
    std::string packagesName = {};
};

struct Done {
    std::string name;
    std::uint64_t bytes = 0;
    bool toConsole = true;
    bool ok = true;
};

// Ekranın gösterdiği anlık durum.
struct Status {
    bool connected = false; // PC oturum açtı
    std::string file;       // süren aktarım; yoksa boş
    bool package = false;   // süren aktarım kuruluyor
    bool toConsole = true;
    std::uint64_t done = 0;
    std::uint64_t total = 0;    // 0: boyut bilinmiyor
    std::uint64_t moved = 0;    // açılıştan beri aktarılan bayt, hız için
    std::uint64_t finished = 0; // biten dosya sayısı
    std::deque<Done> recent;    // en yeni başta
};

class Responder {
public:
    Responder(Transport& transport, Config config);
    void run(); // Transport::stop çağrılana dek döner
    Status status() const;

private:
    struct Node {
        std::uint32_t parent = 0; // 0: kök
        std::string name;
    };
    struct Object {
        std::string path; // kurulum deposunda boş
        bool isDir = false;
        std::uint64_t size = 0;
        std::int64_t modified = 0;
    };
    struct Pending { // SendObjectInfo geldi, SendObject bekleniyor
        std::uint32_t handle = 0;
        std::string path;
        std::string name;
        std::optional<std::uint64_t> size;
        bool package = false;
    };
    struct Request {
        std::uint16_t code = 0;
        std::uint32_t transaction = 0;
        std::uint32_t params[5]{};
    };
    using Sink = std::function<bool(const std::uint8_t* data, std::size_t size)>;
    class Buffer;

    Link serve(const Request& request);
    Link respond(std::uint16_t code, std::initializer_list<std::uint32_t> params = {});
    Link sendData(const std::vector<std::uint8_t>& payload);
    // Veri evresi: kapsayıcının başlığını ayıklar, kalanını sink'e verir.
    Link receiveData(std::optional<std::uint64_t> size, const Sink& sink, bool& complete);
    Link receiveDataset(std::vector<std::uint8_t>& out, bool& complete);

    Link getDeviceInfo();
    Link getStorageInfo();
    Link getHandles(bool countOnly);
    Link getObjectInfo();
    Link getObject(std::uint64_t offset, std::optional<std::uint32_t> length);
    Link sendObjectInfo();
    Link sendObject();
    Link sendPackage(const Pending& pending);
    Link addPackageObject(std::uint32_t requestedParent, std::uint32_t parent, std::uint16_t format, std::uint32_t size,
                          const std::string& name);
    Link deleteObject();
    Link moveObject();
    Link getDeviceProp(bool describe);
    Link getPropDesc();
    Link getPropValue();
    Link setPropValue();
    Link getPropList();

    std::uint32_t handleFor(std::uint32_t parent, const std::string& name);
    std::optional<std::string> pathOf(std::uint32_t handle) const; // 0: kök
    std::optional<Object> find(std::uint32_t handle) const;
    bool isPackage(std::uint32_t handle) const; // kurulum deposunda mı
    std::uint32_t storageOf(std::uint32_t handle) const;
    std::uint32_t parentOf(std::uint32_t handle) const; // PC'ye söylenecek üst; kökte 0
    // İstekteki 0xFFFFFFFF ya da 0: o deponun kökü.
    std::uint32_t resolveParent(std::uint32_t storage, std::uint32_t requested) const;
    bool isStorage(std::uint32_t storage) const;
    bool list(std::uint32_t parent, bool recursive, std::vector<std::uint32_t>& out);
    std::uint16_t relocate(std::uint32_t handle, std::uint32_t parent, const std::string& name);
    void resetSession();

    void begin(const std::string& file, std::uint64_t total, bool toConsole, bool package = false);
    void advance(std::uint64_t bytes);
    void finish(const std::string& name, std::uint64_t bytes, bool toConsole, bool ok);

    Transport& m_transport;
    const Config m_config;
    std::shared_ptr<Buffer> m_buffer;
    Request m_request;
    bool m_session = false;
    std::uint32_t m_next = 1;
    std::map<std::uint32_t, Node> m_nodes;
    std::map<std::pair<std::uint32_t, std::string>, std::uint32_t> m_handles;
    std::map<std::uint32_t, Object> m_packages; // kurulum deposunda PC'ye gösterilenler; diskte yoklar
    std::optional<Pending> m_pending;

    mutable std::mutex m_mutex; // yalnız m_status
    Status m_status;
};

} // namespace mtp
