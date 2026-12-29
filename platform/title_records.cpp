#include "platform/title_records.hpp"

namespace platform {
namespace {

// Atmosphère ve homebrew'un açık anahtar türetme girdileri.
constexpr u8 kHeaderKekSource[0x10] = {0x1F, 0x12, 0x91, 0x3A, 0x4A, 0xCB, 0xF0, 0x0D,
                                       0x4C, 0xDE, 0x3A, 0xF6, 0xD5, 0x23, 0x88, 0x2A};
constexpr u8 kHeaderKeySource[0x20] = {0x5A, 0x3E, 0xD8, 0x4F, 0xDE, 0xC0, 0xD8, 0x26, 0x31, 0xF7, 0xE2,
                                       0x5D, 0x19, 0x7B, 0xF5, 0xD0, 0x1C, 0x9B, 0x7B, 0xFA, 0xF6, 0x28,
                                       0x18, 0x3D, 0x71, 0xF6, 0x4D, 0x73, 0xF1, 0x50, 0xB9, 0xD2};

} // namespace

Result deriveHeaderKey(u8 (&key)[0x20]) {
    Result rc = splCryptoInitialize();
    if (R_FAILED(rc)) {
        return rc;
    }
    u8 kek[0x10];
    rc = splCryptoGenerateAesKek(kHeaderKekSource, 0, 0, kek);
    if (R_SUCCEEDED(rc)) rc = splCryptoGenerateAesKey(kek, kHeaderKeySource, key);
    if (R_SUCCEEDED(rc)) rc = splCryptoGenerateAesKey(kek, kHeaderKeySource + 0x10, key + 0x10);
    splCryptoExit();
    return rc;
}

// Biçimi sphaira'dan (yati/nx/ns.cpp).
Result pushApplicationRecord(Service* manager, u64 applicationId, const ContentRecord& record) {
    const struct {
        u8 lastModifiedEvent;
        u8 padding[7];
        u64 applicationId;
    } in{3, {}, applicationId}; // 3: Installed
    return serviceDispatchIn(manager, 16, in, .buffer_attrs = {SfBufferAttr_HipcMapAlias | SfBufferAttr_In},
                             .buffers = {{&record, sizeof(record)}});
}

Result invalidateControlCache(Service* manager, u64 applicationId) {
    return serviceDispatchIn(manager, 404, applicationId);
}

} // namespace platform
