// libnx'ten bağımsız disk bilgisi; arayüz yalnız bunu görür.
#pragma once

#include <cstdint>
#include <string>

namespace platform {

struct UsbDrive {
    std::string root;   // "ums0:/"
    std::string id;     // yeniden bağlanınca da aynı kalır (üretici, ürün, seri no, bölüm)
    std::string label;  // üretici + ürün adı
    std::string fsName; // "exFAT", "FAT32"
    std::uint64_t capacity = 0;
    bool readOnly = false; // gerçekten salt okunur bağlandı mı (bayrağın kendisi)
};

} // namespace platform
