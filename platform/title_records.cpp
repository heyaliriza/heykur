#include "platform/title_records.hpp"

#include <vector>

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

Result setLaunchVersion(u64 applicationId, u32 version) {
    if (!hosversionAtLeast(6, 0, 0)) return 0;
    Result rc = avmInitialize();
    // Servisin oturumları kısa süre dolu olabilir (sphaira da bekleyip yeniden dener).
    for (int i = 0; i < 10 && rc == MAKERESULT(21, 3); ++i) {
        svcSleepThread(50'000'000);
        rc = avmInitialize();
    }
    if (R_FAILED(rc)) return rc;
    rc = avmPushLaunchVersion(applicationId, version);
    avmExit();
    return rc;
}

Result deleteApplicationRecord(Service* manager, u64 applicationId) {
    return serviceDispatchIn(manager, 27, applicationId);
}

Result removeInstalledMeta(NcmContentStorage& contents, NcmContentMetaDatabase& metas, const NcmContentMetaKey& key) {
    std::vector<NcmContentInfo> infos(64);
    s32 count = 0;
    for (;;) {
        const Result rc = ncmContentMetaDatabaseListContentInfo(&metas, &count, infos.data(), static_cast<s32>(infos.size()), &key, 0);
        if (R_FAILED(rc)) return rc;
        if (static_cast<std::size_t>(count) < infos.size()) break;
        infos.resize(infos.size() * 2);
    }
    Result rc = ncmContentMetaDatabaseRemove(&metas, &key);
    if (R_SUCCEEDED(rc)) rc = ncmContentMetaDatabaseCommit(&metas);
    if (R_FAILED(rc)) return rc;
    for (s32 i = 0; i < count; ++i) {
        // Başka bir kaydın da kullandığı içerik silinmez. Biri silinemezse ötekiler yine denenir.
        const auto& id = infos[static_cast<std::size_t>(i)].content_id;
        bool orphan = false;
        Result now = ncmContentMetaDatabaseLookupOrphanContent(&metas, &orphan, &id, 1);
        if (R_SUCCEEDED(now) && orphan) {
            now = ncmContentStorageDelete(&contents, &id);
            bool present = false;
            if (R_FAILED(now) && R_SUCCEEDED(ncmContentStorageHas(&contents, &present, &id)) && !present) now = 0; // zaten yok
        }
        if (R_FAILED(now)) rc = now;
    }
    return rc;
}

} // namespace platform
