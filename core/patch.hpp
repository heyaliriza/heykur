// Oyun yamaları (Türkçe yama gibi): içinde romfs/exefs olan klasörler.
// Atmosphère bunları atmosphere/contents/<Title ID>/ altından okur.
#pragma once

#include "core/listing.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace core {

struct Patch {
    std::string path; // disk köküne göre klasör
    // Kopyalanacağı contents klasörü: oyun, DLC ya da oyunun ek programı.
    // 0: klasör adlarında yok, hangi oyuna ait olduğu bilinmiyor.
    std::uint64_t titleId = 0;
};

// Yamanın kopyalanacak parçası mı? Klasördeki başka hiçbir şey kopyalanmaz.
bool isPatchPart(std::string_view name, bool isDir);
// Klasörün girdilerinden: romfs ya da exefs var mı?
bool isPatchFolder(const std::vector<Entry>& entries);
// "0100XXXXXXXXXXXX" ya da "Oyun TR [0100XXXXXXXXXXXX]". Atmosphère update'in değil
// oyunun kimliğine bakar, update kimliği base'e çevrilir. Sistem programları kabul edilmez (0).
std::uint64_t patchTitleId(std::string_view folderName);
// Klasörün kendi adında yoksa en yakın üst klasörünkine bakar: "Oyun [0100..]/Yama/romfs".
std::uint64_t patchTitleIdFromPath(std::string_view path);
// Yamanın ait olduğu oyun: DLC ve ek program kimliğinden base.
std::uint64_t patchGameId(std::uint64_t titleId);

} // namespace core
