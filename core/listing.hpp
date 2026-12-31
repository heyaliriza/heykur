// libnx'ten bağımsız: dosya listesi türleri, sıralama ve biçimlendirme.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace core {

enum class PackageKind { None, Nsp, Nsz, Xci, Xcz };

struct Entry {
    std::string name;
    bool isDir = false;
    std::uint64_t size = 0;
    std::int64_t mtime = 0;
    PackageKind kind = PackageKind::None;
};

struct Summary {
    std::size_t dirs = 0;
    std::size_t packages = 0;
    std::size_t others = 0;
    std::uint64_t packageBytes = 0;
};

// Türü yalnız uzantıya bakarak belirler (büyük/küçük harf fark etmez).
PackageKind packageKindFromName(std::string_view name);

// Noktayla başlayanlar (macOS "._Oyun.nsp" kopyaları dahil) ve Windows sistem klasörleri.
bool isHiddenName(std::string_view name);

// "Oyun 2" < "Oyun 10". ASCII harflerde büyük/küçük ayrımı yapmaz.
bool naturalLess(std::string_view a, std::string_view b);

// Önce klasörler, sonra dosyalar; her grup kendi içinde doğal sırada.
void sortEntries(std::vector<Entry>& entries);

Summary summarize(const std::vector<Entry>& entries);

// Uzun adın ortasını "…" yapar: başı ve sonundaki sürüm, uzantı görünür kalır.
std::string shortName(std::string_view name, std::size_t maxCharacters);

// 1024 tabanlı, virgüllü: "12,3 GB".
std::string formatBytes(std::uint64_t bytes);

// Yollar "ums0:/klasör" biçimindedir.
std::string joinPath(std::string_view dir, std::string_view name);
// Kökteyse boş döner.
std::optional<std::string> parentPath(std::string_view path);
std::string baseName(std::string_view path);

} // namespace core
