// PC'den atılan paketleri kurar: base, sonra update, sonra DLC. Dosyalar hangi
// sırayla gelirse gelsin SD karta ikinci bir kopya yazılmaz.
#pragma once

#include "install/installer.hpp"
#include "mtp/package_sink.hpp"

#include <chrono>
#include <condition_variable>
#include <deque>
#include <list>
#include <mutex>
#include <thread>

namespace install {

struct ReceivedItem {
    enum class State {
        Receiving,
        WaitingBase, // base'i ne kurulu ne de geldi
        WaitingTurn, // DLC; arkasından update gelebilir
        Installed,
        Skipped, // aynı ya da daha yeni sürüm kurulu
        Failed,
        Dropped, // base gelmeden bağlantı kapatıldı
    };
    std::string name;
    State state = State::Receiving;
    std::uint64_t bytes = 0; // PC'den gelen
    std::vector<TitleReport> titles;
    Failure failure;
};

class PackageReceiver : public mtp::PackageSink {
public:
    struct Hooks {
        std::function<std::unique_ptr<Target>(Rc& rc)> openTarget;
        std::function<void(const std::string&)> log = [](const std::string&) {};
        std::chrono::milliseconds idle{3000}; // bu kadar dosya gelmezse DLC de kaydedilir
    };
    explicit PackageReceiver(Hooks hooks);
    ~PackageReceiver() override; // sırası gelenleri kaydeder, base'i gelmeyenleri siler

    bool accepts(const std::string& name) const override;
    void begin(const std::string& name, std::optional<std::uint64_t> size) override;
    void write(const std::uint8_t* data, std::size_t size) override;
    bool end(bool complete) override;

    std::vector<ReceivedItem> items() const; // en yenisi başta

private:
    // Yanıtlayıcı yazar, kurucu thread okur.
    class Pipe {
    public:
        void push(const std::uint8_t* data, std::size_t size);
        bool pull(void* out, std::size_t size);
        void finish();  // başka veri gelmeyecek
        void discard(); // kalanı gereksiz; push beklemez
    private:
        std::mutex m_mutex;
        std::condition_variable m_changed;
        std::deque<std::vector<std::uint8_t>> m_blocks;
        std::size_t m_used = 0; // ilk bloktan okunan
        std::size_t m_size = 0;
        bool m_finished = false;
        bool m_discarding = false;
    };
    struct Pending {
        std::size_t item;
        std::unique_ptr<StreamedPackage> package;
    };

    void work();
    void receive(std::size_t item, Pipe& pipe);
    void commitPending(bool addOns);
    void update(std::size_t item, const Failure& failure, const std::vector<TitleReport>& titles, bool closing = false);

    const Hooks m_hooks;
    std::unique_ptr<Target> m_target; // yalnız kurucu thread'de
    std::list<Pending> m_pending;     // yalnız kurucu thread'de

    mutable std::mutex m_mutex; // aşağıdakiler
    std::condition_variable m_changed;
    std::vector<ReceivedItem> m_items; // geliş sırasıyla
    std::shared_ptr<Pipe> m_pipe;      // süren dosya
    bool m_busy = false;               // kurucu bu dosyayla uğraşıyor
    bool m_stop = false;
    std::thread m_thread;
};

} // namespace install
