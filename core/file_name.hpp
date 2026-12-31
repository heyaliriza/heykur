// Ad değiştirme ve taşıma kuralları (exFAT/FAT32).
#pragma once

#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace core {

enum class NameError { None, Empty, TooLong, BadCharacter, BadEnding };

NameError checkFileName(std::string_view name);

// Paketlerde (nsp, nsz, xci, xcz) uzantı düzenlemeye kapalıdır: "Oyun" + ".nsp".
struct SplitName {
    std::string stem;
    std::string extension; // noktasıyla; paket değilse boş
};
SplitName splitPackageName(std::string_view name, bool isDir);

// path, dir'in kendisi mi ya da içinde mi? Klasör kendi içine taşınamaz:
// FatFs bunu denetlemez, klasör diskte erişilemez hâle gelirdi.
bool isSameOrInside(std::string_view path, std::string_view dir);

// Silinebilir ya da taşınabilir mi? Disk kökü, göreli yol ve ".." reddedilir.
bool isModifiablePath(std::string_view path);

// Seçilen yollar: bir öğe hem kendi hem de üst klasörüyle seçilmişse iki kez
// silinmesin ya da taşınmasın diye. exFAT gibi büyük/küçük harf ayırmaz.
class PathSet {
public:
    explicit PathSet(const std::vector<std::string>& paths);
    bool covers(std::string_view path) const;       // kendisi ya da bir üst klasörü seçili
    bool coversParent(std::string_view path) const; // yalnız üst klasörlerinden biri seçili

private:
    std::set<std::string, std::less<>> m_paths;
};

} // namespace core
