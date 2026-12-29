// Kurulum hedefi: konsolun içerik (ncm), uygulama (ns) ve ticket (es) servisleri.
#pragma once

#include "install/target.hpp"

#include <memory>
#include <string>

namespace platform {

enum class InstallStorage { SdCard, Internal };

// Servisler açılamazsa boş döner ve rc dolar. journal: henüz kaydedilmemiş
// geçici alanların listesi; uygulama yarıda kapanırsa sonraki açılışta silinirler.
std::unique_ptr<install::Target> openNcmTarget(InstallStorage storage, const std::string& journal, install::Rc& rc);

// Yalnız listede yazan, yani bu uygulamanın açtığı geçici alanları siler.
void cleanupLeftovers(const std::string& journal);

} // namespace platform
