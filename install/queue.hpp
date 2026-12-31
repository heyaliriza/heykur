// Toplu yükleme kuyruğu: oyun başına base, update, DLC, yama sırası. libnx'ten bağımsız.
#pragma once

#include "core/library.hpp"
#include "install/installer.hpp"

#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace install {

enum class JobKind { Base, Update, Dlc, Patch }; // yüklenme sırası da budur
enum class JobState { Waiting, Installed, Skipped, Failed };
enum class SkipReason { None, AlreadyInstalled, NewerInstalled, BaseFailed, User, UpdateFailed };

struct Job {
    JobKind kind = JobKind::Base;
    std::string path; // disk köküne göre
    core::PackageKind package = core::PackageKind::None;
    std::uint64_t titleId = 0; // yalnız Patch: gideceği contents klasörü
    bool candidate = false; // sürümü bilinmeyen update'lerden biri; en yenisi denetimde seçilir
    std::uint32_t version = 0; // denetimden sonra CNMT'deki
    JobState state = JobState::Waiting;
    SkipReason skip = SkipReason::None;
    Failure failure;
    // Denetimde dolar, kaydedilmez.
    std::uint64_t bytes = 0;
    std::uint32_t requiredSystem = 0; // konsoldan yüksekse dolu
    bool baseMissing = false;         // base ne konsolda ne kuyrukta
    bool gameCard = false;            // XCI içeriği: sistem açmayabilir
};

struct QueueGame {
    std::uint64_t baseId = 0;
    std::string name;
    std::vector<Job> jobs;
    bool removed = false; // başlamadan önce kullanıcı çıkardı
};

struct Queue {
    std::string driveId;
    bool internal = false; // hedef: dahili hafıza
    std::vector<QueueGame> games;
};

// games: Library::games sıraları, liste sırasıyla.
Queue buildQueue(const core::Library& library, const std::vector<std::size_t>& games, bool includeDlc);

struct QueueCounts {
    std::size_t waiting = 0, installed = 0, skipped = 0, failed = 0;
};
QueueCounts countJobs(const Queue& queue); // çıkarılan oyunlar sayılmaz
std::uint64_t waitingBytes(const Queue& queue);
bool isWaiting(const QueueGame& game);
// Hatalıları ve onlar yüzünden atlananları yeniden bekletir.
void retryFailed(Queue& queue);

std::string serializeQueue(const Queue& queue);
std::optional<Queue> parseQueue(std::string_view text); // bozuksa ya da başka biçimdeyse boş

// Ekrandan (ana thread) süren işe komut verir.
class QueueControl {
public:
    void cancel();
    void loseDrive();
    void skip(std::size_t game); // yalnız o oyun hâlâ yükleniyorsa etkili
    void setPaused(bool paused);

    bool cancelled() const;
    bool driveLost() const;
    bool paused() const;

    // Kuyruğu işleyen thread kullanır.
    void beginGame(std::size_t game);
    bool skipped() const;
    const std::atomic<bool>& stop() const { return m_stop; }
    bool waitWhilePaused(); // bekledi mi

private:
    mutable std::mutex m_mutex;
    std::condition_variable m_changed;
    std::atomic<bool> m_stop{false}; // süren paketi durdurur
    std::size_t m_game = 0;
    bool m_cancelled = false;
    bool m_driveLost = false;
    bool m_skipped = false;
    bool m_paused = false;
};

struct QueueProgress {
    std::size_t game = 0;
    std::size_t job = 0;
    std::uint64_t jobDone = 0, jobTotal = 0;
    std::uint64_t done = 0, total = 0; // bu çalıştırmada
    std::uint64_t transferred = 0;     // hız için: gerçekten yazılan
    bool resumed = false;              // duraklatmadan yeni çıktı
};

// Yama paket değil klasördür; boyutunu ölçmek ve kopyalamak dışarıya bırakılır.
struct PatchResult {
    Failure failure;
    bool cancelled = false;
    std::uint64_t bytes = 0;
};

struct QueueHooks {
    std::function<core::ReadAt(const Job&)> open;
    std::function<bool()> driveLost; // okuma hatasından sonra: disk mi gitti
    std::function<void(std::size_t done, std::size_t total)> checked = {};
    std::function<void(const Queue&)> changed = {}; // bir işin sonucu belli oldu
    std::function<void(const QueueProgress&)> progress = {};
    std::function<PatchResult(const Job&, const std::atomic<bool>& cancel)> measurePatch = {};
    // Hatada ve iptalde yarım yama bırakmaz.
    std::function<PatchResult(const Job&, const std::atomic<bool>& cancel, const std::function<void(const Progress&)>&)> copyPatch = {};
    std::function<bool(const Job&)> blocked = {}; // hiç açılmadan hatalı sayılacaklar
};

enum class QueueStop { Finished, Cancelled, DriveLost };

// Bekleyen paketlerin CNMT'sini okur: gerçek tür, sürüm, boyut, firmware ve
// konsolda yüklü olanlar. Kalıcı bir şey yazmaz.
QueueStop checkQueue(Queue& queue, Target& target, QueueControl& control, const QueueHooks& hooks);

// Bekleyenleri sırayla yükler. Hata sıradakini durdurmaz; base kurulamazsa o
// oyunun kalanı atlanır. İptal ve disk kopmasında süren iş "bekliyor" kalır.
QueueStop runQueue(Queue& queue, Target& target, QueueControl& control, const QueueHooks& hooks);

} // namespace install
