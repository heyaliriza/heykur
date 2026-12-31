// Uygulama beklenmedik biçimde kapanırsa geriye kalan kayıt.
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace platform {

struct Crash {
    std::string package; // o sırada işlenen dosya; boş olabilir
    std::string code;    // hata türü ve koddaki yerler; .elf ile satıra çevrilir
};

// İlk satır paket, ikincisi kod. Çökme anında çağrılır: bellek ayırmaz. Yazılan bayt sayısını döner.
std::size_t writeCrash(std::span<char> out, const char* package, std::uint32_t kind, std::span<const std::uint64_t> places);
std::optional<Crash> parseCrash(std::string_view text);

} // namespace platform
