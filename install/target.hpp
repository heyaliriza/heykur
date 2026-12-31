// Kurulumun yapıldığı yer. Konsolda ncm/ns/es servisleri
// (platform/ncm_target), testlerde bellekteki sahtesi.
#pragma once

#include "install/content_meta.hpp"

#include <compare>
#include <memory>
#include <optional>

namespace install {

using Rc = std::uint32_t; // 0 = başarılı, yoksa sistemin hata kodu
using RightsId = std::array<std::uint8_t, 0x10>;

struct Placeholder { // ContentId ile karışmasın diye ayrı tür
    std::array<std::uint8_t, 0x10> id{};
    auto operator<=>(const Placeholder&) const = default;
};

class Hasher { // SHA-256
public:
    virtual ~Hasher() = default;
    virtual void update(const void* data, std::size_t size) = 0;
    virtual Hash finish() = 0;
};

class CtrCipher { // AES-128-CTR; ardışık çağrılar akışı sürdürür
public:
    virtual ~CtrCipher() = default;
    virtual void crypt(std::uint8_t* data, std::size_t size) = 0;
};

class Target {
public:
    virtual ~Target() = default;

    virtual std::unique_ptr<Hasher> hasher() = 0;
    using Key = std::array<std::uint8_t, 0x10>;
    virtual std::unique_ptr<CtrCipher> ctrCipher(const Key& key, const Key& counter) = 0;
    virtual void onWorkerThread(int) {} // o thread'de: 0 okuma, 1 açma
    virtual std::uint32_t systemVersion() = 0; // CNMT biçiminde
    virtual Rc freeSpace(std::uint64_t& out) = 0;

    // Geçici alan. Kayıt edilmeyen her placeholder'ı çağıran siler.
    virtual Rc createPlaceholder(const ContentId& id, std::uint64_t size, Placeholder& out) = 0;
    virtual Rc write(const Placeholder& placeholder, std::uint64_t offset, const void* data, std::size_t size) = 0;
    virtual void deletePlaceholder(const Placeholder& placeholder) = 0;
    // ncaHeader: aynı NCA'nın ilk 0xC00 baytı. İçindeki .cnmt dosyasını sisteme açtırıp okur.
    virtual Rc readMeta(const Placeholder& placeholder, std::span<const std::uint8_t> ncaHeader, Bytes& out) = 0;
    // Oyun kartı dökümü mü? Sistem böyle içeriği ana ekrandan açmayabilir; NCA değiştirilmez.
    virtual bool isGameCard(std::span<const std::uint8_t> ncaHeader) = 0;
    // Başlıktaki ticket kimliği; sıfırsa ticket gerekmiyor.
    virtual Rc rightsId(std::span<const std::uint8_t> ncaHeader, RightsId& out) = 0;

    virtual Rc hasContent(const ContentId& id, bool& out) = 0;
    virtual Rc registerContent(const ContentId& id, const Placeholder& placeholder) = 0;
    virtual void deleteContent(const ContentId& id) = 0;

    // Oyunun iki depolama alanında kayıtlı bütün parçaları.
    virtual Rc listInstalled(std::uint64_t applicationId, std::vector<MetaKey>& out) = 0;
    virtual Rc setMeta(const MetaKey& key, const Bytes& record) = 0;
    virtual void removeMeta(const MetaKey& key) = 0; // yalnız hedef alandan
    virtual Rc pushRecord(std::uint64_t applicationId, const MetaKey& key) = 0;
    // Ticket olduğu gibi verilir; değiştirilmez, üretilmez.
    virtual Rc importTicket(const Bytes& ticket, const Bytes& certificate) = 0;

    // Yeni sürüm kaydedildikten sonra: eski kaydı ve artık hiçbir oyunun
    // kullanmadığı içeriklerini siler.
    virtual Rc removeOld(std::uint64_t applicationId, const MetaKey& old) = 0;
    // Simge önbelleğini yeniler ve oyunun açılması için gereken sürümü launchVersion yapar.
    // 0 da bildirilir: yoksa önceden kurulmuş yeni bir update'in kaydı kalır, oyun açılırken
    // "yeni sürümü var" derdi. Boşsa (DLC) sürüme dokunulmaz.
    virtual void finish(std::uint64_t applicationId, std::optional<std::uint32_t> launchVersion) = 0;
};

} // namespace install
