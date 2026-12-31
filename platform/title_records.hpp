// libnx'in sarmalamadığı ns komutları, NCA başlık anahtarı ve kurulu paketi silme.
#pragma once

#include <switch.h>

namespace platform {

struct ContentRecord { // ns: ContentStorageMetaKey
    NcmContentMetaKey key;
    u8 storageId;
    u8 padding[7];
};
static_assert(sizeof(ContentRecord) == 0x18);

// Konsolun kendi anahtarından spl ile türetilir; prod.keys okunmaz.
Result deriveHeaderKey(u8 (&key)[0x20]);

// Komut 16: ana ekran kaydını ekler ya da yeniler.
Result pushApplicationRecord(Service* manager, u64 applicationId, const ContentRecord& record);
// Komut 404: sistemin sakladığı eski ad ve simgeyi attırır.
Result invalidateControlCache(Service* manager, u64 applicationId);

// Oyunun açılması için gereken sürüm (avm, 6.0.0+).
Result setLaunchVersion(u64 applicationId, u32 version);

// Komut 27: ana ekran kaydını siler; içeriklere dokunmaz.
Result deleteApplicationRecord(Service* manager, u64 applicationId);

// Paketin kaydını ve başka bir kaydın kullanmadığı içeriklerini siler.
Result removeInstalledMeta(NcmContentStorage& contents, NcmContentMetaDatabase& metas, const NcmContentMetaKey& key);

} // namespace platform
