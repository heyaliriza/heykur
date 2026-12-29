#include "platform/installed_games.hpp"

#include "core/title.hpp"
#include "platform/title_names.hpp"
#include "platform/title_records.hpp"

#include <switch.h>

#include <algorithm>
#include <map>
#include <memory>

namespace platform {
namespace {

constexpr NcmStorageId kStorages[]{NcmStorageId_SdCard, NcmStorageId_BuiltInUser};

bool isGamePart(u8 type) {
    return type == NcmContentMetaType_Application || type == NcmContentMetaType_Patch || type == NcmContentMetaType_AddOnContent;
}

Result listKeys(NcmContentMetaDatabase& db, std::vector<NcmContentMetaKey>& keys) {
    keys.resize(512);
    for (;;) {
        s32 total = 0;
        s32 written = 0;
        // Oyun kimliği 0: bütün oyunlar.
        const Result rc = ncmContentMetaDatabaseList(&db, &total, &written, keys.data(), static_cast<s32>(keys.size()),
                                                     NcmContentMetaType_Unknown, 0, 0, UINT64_MAX, NcmContentInstallType_Full);
        if (R_FAILED(rc)) return rc;
        if (static_cast<std::size_t>(total) <= keys.size()) {
            keys.resize(static_cast<std::size_t>(written));
            std::erase_if(keys, [](const auto& key) { return !isGamePart(key.type); });
            return 0;
        }
        keys.resize(static_cast<std::size_t>(total));
    }
}

// Kart takılı değilse yalnız dahili hafıza okunur; ikisi de açılmazsa hata.
template <typename Action>
Result forEachStorage(Action action) {
    Result rc = ncmInitialize();
    if (R_FAILED(rc)) return rc;
    bool any = false;
    for (const auto storage : kStorages) {
        NcmContentMetaDatabase db;
        std::vector<NcmContentMetaKey> keys;
        Result now = ncmOpenContentMetaDatabase(&db, storage);
        if (R_SUCCEEDED(now)) {
            now = listKeys(db, keys);
            if (R_SUCCEEDED(now)) action(storage, db, keys);
            ncmContentMetaDatabaseClose(&db);
        }
        any = any || R_SUCCEEDED(now);
        if (R_FAILED(now)) rc = now;
    }
    ncmExit();
    return any ? 0 : rc;
}

std::uint64_t contentBytes(NcmContentMetaDatabase& db, const NcmContentMetaKey& key) {
    std::uint64_t total = 0;
    NcmContentInfo infos[32];
    for (s32 start = 0;;) {
        s32 count = 0;
        if (R_FAILED(ncmContentMetaDatabaseListContentInfo(&db, &count, infos, std::size(infos), &key, start)) || count <= 0) {
            return total;
        }
        for (s32 i = 0; i < count; ++i) {
            u64 size = 0;
            ncmContentInfoSizeToU64(&infos[i], &size);
            total += size;
        }
        start += count;
    }
}

// Açık oyun: uygulama onun içinden başladıysa ya da applet modunda arkada bekliyorsa.
std::uint64_t runningGame() {
    u64 pid = 0;
    u64 id = 0;
    if (R_SUCCEEDED(pmdmntInitialize())) {
        const bool found = R_SUCCEEDED(pmdmntGetApplicationProcessId(&pid));
        pmdmntExit();
        if (found && R_SUCCEEDED(pminfoInitialize())) {
            if (R_FAILED(pminfoGetProgramId(&id, pid))) id = 0;
            pminfoExit();
        }
    }
    return id;
}

std::string readName(std::uint64_t id, NsApplicationControlData& data) {
    for (const auto source : {NsApplicationControlSource_CacheOnly, NsApplicationControlSource_Storage}) {
        u64 size = 0;
        if (R_SUCCEEDED(nsGetApplicationControlData(source, id, &data, sizeof(data), &size)) && size >= sizeof(data.nacp)) {
            if (auto name = titleName({reinterpret_cast<const u8*>(&data.nacp), sizeof(data.nacp)}); !name.empty()) {
                return name;
            }
        }
    }
    return {};
}

} // namespace

std::uint32_t listInstalledTitles(core::InstalledTitles& out) {
    return forEachStorage([&out](NcmStorageId, NcmContentMetaDatabase&, const std::vector<NcmContentMetaKey>& keys) {
        for (const auto& key : keys) {
            auto& version = out[key.id];
            version = std::max(version, key.version);
        }
    });
}

std::uint32_t listInstalledGames(std::vector<InstalledGame>& out, const std::atomic<bool>& cancel,
                                 const std::function<void(std::size_t, std::size_t)>& progress) {
    std::map<std::uint64_t, InstalledGame> games;
    Result rc = forEachStorage([&](NcmStorageId storage, NcmContentMetaDatabase& db, const std::vector<NcmContentMetaKey>& keys) {
        for (const auto& key : keys) {
            if (cancel.load()) return;
            const std::uint64_t id = key.type == NcmContentMetaType_Application ? key.id : core::baseTitleId(key.id);
            auto& game = games[id];
            game.id = id;
            game.bytes += contentBytes(db, key);
            (storage == NcmStorageId_SdCard ? game.onSd : game.onInternal) = true;
        }
    });
    if (R_FAILED(rc)) return rc;
    rc = nsInitialize();
    if (R_FAILED(rc)) return rc;
    const std::uint64_t running = runningGame();
    const auto data = std::make_unique<NsApplicationControlData>();
    for (auto& [id, game] : games) {
        if (cancel.load()) break;
        game.name = readName(id, *data);
        game.running = running != 0 && id == running;
        out.push_back(std::move(game));
        progress(out.size(), games.size());
    }
    nsExit();
    return 0;
}

std::uint32_t removeInstalledGame(std::uint64_t id) {
    Result rc = nsInitialize();
    if (R_FAILED(rc)) return rc;
    rc = nsDeleteApplicationCompletely(id);
    Service manager;
    if (R_SUCCEEDED(rc) && R_SUCCEEDED(nsGetApplicationManagerInterface(&manager))) {
        invalidateControlCache(&manager, id); // sonra yeniden yüklenirse eski simge görünmesin
        serviceClose(&manager);
    }
    nsExit();
    return rc;
}

} // namespace platform
