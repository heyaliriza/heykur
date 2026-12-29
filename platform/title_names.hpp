// Oyunun kendi bilgi dosyasındaki (NACP) ad.
#pragma once

#include <cstdint>
#include <span>
#include <string>

namespace platform {

// Önce İngilizce ad, yoksa ilk dolu dil; hiçbiri okunamazsa boş.
// Firmware 21'den beri ad tablosu sıkıştırılmış (raw deflate) da olabilir.
std::string titleName(std::span<const std::uint8_t> nacp);

} // namespace platform
