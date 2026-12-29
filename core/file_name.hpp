// Ad değiştirme ve taşıma kuralları (exFAT/FAT32).
#pragma once

#include <string>
#include <string_view>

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

} // namespace core
