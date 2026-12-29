// Her sayfanın üstündeki şerit: heyaliriza logosu ve destek satırı.
// Logo romfs'te ayrı dosya olarak değil, derlenmiş kodun içinde durur (bak: ATIF.md).
// Parçalar scripts/logo.py ile assets/logo/kaynak.png'den üretilir.
#pragma once

#include <borealis.hpp>

namespace ui {

// XML'deki app:Banner. Rengi açılış temasına göre seçilir.
brls::View* createBanner();

} // namespace ui
