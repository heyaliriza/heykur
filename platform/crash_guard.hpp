// Çökme anını yakalayıp SD karta yazar; sonra sistem her zamanki gibi uygulamayı kapatır.
#pragma once

#include <string>

namespace platform {

void startCrashGuard(const std::string& sdPath); // SD kart köküne göre: "/switch/..."
void setCrashPackage(const std::string& path);   // işlenen dosya; boşsa yok
void recordAbort(std::uint32_t kind);            // uygulama kendini kapatmadan hemen önce

} // namespace platform
