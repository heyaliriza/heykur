// Yükleme bitince ses, titreşim ve uyku (yalnız konsolda).
#pragma once

#include <cstdint>

namespace platform {

// Bir saniyeden kısa sürer ve o sırada bekler; ana thread'de çağrılmaz.
void playAlert(bool ok, bool sound, bool rumble);

// Yalnız tam modda, firmware 10.0.0 ve üstünde. Dönüş 0 ya da hata kodu.
std::uint32_t sleepConsole();

} // namespace platform
