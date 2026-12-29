// Metin girişi. borealis'in klavyesi 255 baytta keser; uzun Türkçe dosya adı
// sessizce kısalırdı. Bu yüzden konsolda sistem klavyesi doğrudan çağrılır.
#pragma once

#include <optional>
#include <string>

namespace platform {

// İptalde boş döner. Kullanıcı kapatana kadar bekler.
std::optional<std::string> askText(const std::string& title, const std::string& hint, const std::string& initial);

} // namespace platform
