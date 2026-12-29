// libnx'in sarmalamadığı ns komutları ve NCA başlık anahtarı.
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

} // namespace platform
