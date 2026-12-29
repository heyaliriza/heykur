// Taranan paketler: oyunlara gruplama ve SD karttaki önbellek.
#pragma once

#include "core/listing.hpp"
#include "core/title.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace core {

enum class IdSource { None, FileName, Ticket, Content }; // Content: paketin CNMT'si
enum class Problem {
    None,
    NoTitleId,       // ne adda ne pakette
    Conflicting,     // birden çok oyuna ait Title ID
    Unreadable,      // diskten okunamadı; geçici olabilir
    MissingPart,     // bölünmüş pakette 00, 01, ... dizisi eksik
    NotPackage,      // okundu ama başlık NSP ya da XCI değil
};

struct Package {
    std::string path; // disk köküne göre, başında '/' yok
    std::uint64_t size = 0;
    std::int64_t mtime = 0;
    PackageKind kind = PackageKind::None;
    std::uint32_t parts = 1; // bölünmüşse parça sayısı
    std::uint64_t titleId = 0;
    std::optional<std::uint32_t> version;
    IdSource source = IdSource::None;
    Problem problem = Problem::None;
};

// Ad ve ticket'lardan kimlik belirler. tickets boşsa yalnız ad kullanılmıştır.
void identify(Package& package, const std::vector<std::uint64_t>& tickets);

// Paketteki bir CNMT'nin kimliği: gerçek tür, sürüm ve oyun.
struct TitleIdentity {
    std::uint64_t id = 0;
    std::uint32_t version = 0;
    std::uint64_t applicationId = 0;
};
// Ad ve ticket yetmediğinde ya da adın yanlış olması olasıysa. titles boşsa
// paket olduğu gibi kalır.
void identifyByContent(Package& package, const std::vector<TitleIdentity>& titles);

struct Game {
    std::uint64_t baseId = 0;
    std::string name;
    // Package dizinine göre sıra numaraları.
    std::vector<std::size_t> bases;
    std::vector<std::size_t> updates; // en yeni önce, sürümü bilinmeyenler sonda
    std::vector<std::size_t> dlcs;    // her DLC'nin yalnız en yeni sürümü
    // Birden çok update var ama hepsinin sürümü bilinmiyor: en yenisi
    // yükleme öncesinde CNMT'den doğrulanmalı.
    bool updateUncertain = false;
    std::uint64_t size = 0; // yüklenecek base + update + DLC, diskteki boyut
};

struct Library {
    std::vector<Package> packages;
    std::vector<Game> games;               // ada göre sıralı
    std::vector<std::size_t> unrecognized; // yola göre sıralı
};

Library buildLibrary(std::vector<Package> packages);

// Önbellek: yol + boyut + tarih aynıysa paket yeniden açılmaz.
std::string serializeCache(const std::vector<Package>& packages);
// Bozuk ya da eski biçimli dosyada boş döner.
std::unordered_map<std::string, Package> parseCache(std::string_view text);
const Package* findUnchanged(const std::unordered_map<std::string, Package>& cache, const Package& found);

// "00", "01", ... : klasördeki parçaların sıra numarası.
std::optional<std::uint32_t> splitPartIndex(std::string_view name);

} // namespace core
