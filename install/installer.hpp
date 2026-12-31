// Tek paketin (NSP, NSZ, XCI, XCZ) kurulumu. Sıra sphaira'nın yükleme çekirdeğinden (yati, GPLv3)
// uyarlandı; NCA ve ticket hiç değiştirilmez, SHA-256 denetimi kapatılamaz ve
// eski sürüm ancak yenisi kaydedildikten sonra silinir.
#pragma once

#include "core/container.hpp"
#include "core/library.hpp"
#include "install/forward_reader.hpp"
#include "install/target.hpp"

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace install {

enum class Step { Target, Open, Meta, Space, Copy, Ticket, Register, Record };
enum class Reason {
    None,
    System,         // sistem reddetti; rc dolu
    ReadFailed,     // diskten okunamadı
    BadPackage,     // paket yapısı ya da CNMT geçersiz
    DecodeFailed,   // NSZ/XCZ verisi açılamadı
    MissingContent, // CNMT'deki içerik pakette yok
    HashMismatch,
    TicketMissing,
    NoSpace,
    WrongGame,      // paket, dosya adındaki oyuna ait değil
    WriteFailed,    // yama SD karta yazılamadı; rc: errno
    Unexpected,     // istisna; content: açıklaması
    Crashed,        // geçen sefer bu paket işlenirken uygulama çöktü; denenmedi
};
struct Failure {
    Step step = Step::Open; // Target: hedef depolama açılamadı
    Reason reason = Reason::None;
    Rc rc = 0;
    std::string content; // ilgili dosya
};

enum class TitleState { New, AlreadyInstalled, NewerInstalled };
struct TitleInfo {
    MetaKey key;
    std::uint64_t applicationId = 0;
    std::uint32_t requiredSystem = 0;
    bool systemTooOld = false;
    bool baseMissing = false; // base ne kurulu ne de bu pakette
    bool gameCard = false;    // XCI içeriği: yüklenir ama sistem açmayabilir
    TitleState state = TitleState::New;
    std::uint64_t bytes = 0; // yazılacak; atlanacaksa 0
};

struct Inspection {
    Failure failure; // reason None ise titles geçerli
    bool cancelled = false;
    std::vector<TitleInfo> titles; // base, update, DLC sırasıyla
    std::uint64_t needed = 0;
    std::uint64_t free = 0;
    std::uint32_t systemVersion = 0;
};
// Yalnız CNMT'yi geçici alana yazıp okur ve siler; kalıcı bir şey yapmaz.
// Yalnız paketin CNMT'lerini okur: gerçek kimlik ve sürüm. İçeriklerin tam olup
// olmadığına bakmaz, kalıcı bir şey yazmaz. Okunamazsa ya da iptalde boş döner.
std::vector<core::TitleIdentity> readTitles(const core::ReadAt& read, Target& target, const std::atomic<bool>& cancel);

Inspection inspect(const core::ReadAt& read, Target& target, const std::atomic<bool>& cancel);

enum class Outcome { Installed, Skipped, Cancelled, Failed, NotAttempted };
struct TitleReport {
    TitleInfo info;
    Outcome outcome = Outcome::NotAttempted;
    Failure failure;
};
struct Report {
    Failure failure; // hiçbir başlığa gelinemeden oluşan hata
    bool cancelled = false;
    std::vector<TitleReport> titles;
};
struct Progress {
    std::uint64_t done = 0;
    std::uint64_t total = 0;
};
// İlk hatada durur. Hata ve iptalde yazdığı her şeyi geri alır.
// expectedApplication: 0 değilse paket yalnız bu oyuna aitse kurulur.
Report install(const core::ReadAt& read, Target& target, const std::atomic<bool>& cancel,
               const std::function<void(const Progress&)>& progress = {}, std::uint64_t expectedApplication = 0);

// Sırayla gelen paket (PC'den atılan dosya): içerikler geldikçe geçici alana yazılır ve denetlenir,
// konsola kaydı ayrıdır. Böylece update base'den önce gelse de base'den sonra kaydedilir.
class StreamedPackage {
public:
    StreamedPackage(ForwardReader::Pull pull, Target& target);
    ~StreamedPackage(); // kaydedilmemiş içerikleri siler
    void cancel(); // başka thread'den; süren receive en kısa sürede döner

    Failure receive();
    const std::vector<TitleReport>& titles() const;
    // Sırası gelenleri kaydeder. Base'i olmayan bekler, addOns false ise DLC de bekler;
    // bekleyenlerin sonucu NotAttempted kalır.
    void commit(bool addOns);

private:
    struct State;
    std::unique_ptr<State> m_state;
};

} // namespace install
