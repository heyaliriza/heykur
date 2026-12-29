#include "shortcut/installer.hpp"

#include "platform/title_records.hpp"
#include "shortcut/package_builder.hpp"

#include <switch.h>

#include <cstdio>
#include <cstring>
#include <utility>

namespace shortcut {
namespace {

constexpr NcmStorageId kStorage = NcmStorageId_SdCard;

template <typename F>
class Cleanup {
public:
    explicit Cleanup(F f) : m_f(std::move(f)) {}
    ~Cleanup() { m_f(); }
    Cleanup(const Cleanup&) = delete;
    Cleanup& operator=(const Cleanup&) = delete;

private:
    F m_f;
};

bool readFile(const char* path, Bytes& out) {
    std::FILE* in = std::fopen(path, "rb");
    if (!in) {
        return false;
    }
    u8 buf[8192];
    while (const std::size_t got = std::fread(buf, 1, sizeof(buf), in)) {
        out.insert(out.end(), buf, buf + got);
    }
    std::fclose(in);
    return !out.empty();
}

void adjustNacp(Bytes& bytes) {
    NacpStruct nacp;
    std::memcpy(&nacp, bytes.data(), sizeof(nacp));
    nacp.startup_user_account = 0; // profil sorma
    nacp.add_on_content_registration_type = 1;
    nacp.screenshot = 0;
    nacp.video_capture = 2;
    nacp.logo_type = 2;
    nacp.logo_handling = 0;
    nacp.data_loss_confirmation = 0;
    nacp.presence_group_id = kTitleId;
    nacp.save_data_owner_id = kTitleId;
    nacp.pseudo_device_id_seed = kTitleId;
    nacp.add_on_content_base_id = kTitleId ^ 0x1000;
    for (auto& id : nacp.local_communication_id) {
        id = kTitleId;
    }
    // Kayıt alanı kullanılmıyor, açılmasın.
    nacp.user_account_save_data_size = 0;
    nacp.user_account_save_data_journal_size = 0;
    nacp.device_save_data_size = 0;
    nacp.device_save_data_journal_size = 0;
    std::memcpy(bytes.data(), &nacp, sizeof(nacp));
}

Result writeContents(const Package& package) {
    NcmContentStorage storage;
    Result rc = ncmOpenContentStorage(&storage, kStorage);
    if (R_FAILED(rc)) {
        return rc;
    }
    for (const auto& nca : package.ncas) {
        NcmContentId id;
        std::memcpy(&id, nca.hash.data(), sizeof(id));
        bool present = false;
        if (R_SUCCEEDED(ncmContentStorageHas(&storage, &present, &id)) && present) {
            continue; // aynı içerik zaten kayıtlı
        }
        NcmPlaceHolderId placeholder;
        rc = ncmContentStorageGeneratePlaceHolderId(&storage, &placeholder);
        if (R_FAILED(rc)) break;
        rc = ncmContentStorageCreatePlaceHolder(&storage, &id, &placeholder, static_cast<s64>(nca.data.size()));
        if (R_FAILED(rc)) break;
        rc = ncmContentStorageWritePlaceHolder(&storage, &placeholder, 0, nca.data.data(), nca.data.size());
        if (R_SUCCEEDED(rc)) {
            rc = ncmContentStorageRegister(&storage, &id, &placeholder);
        }
        if (R_FAILED(rc)) {
            ncmContentStorageDeletePlaceHolder(&storage, &placeholder);
            break;
        }
    }
    ncmContentStorageClose(&storage);
    return rc;
}

Result writeMeta(const Package& package, const NcmContentMetaKey& key) {
    NcmContentMetaDatabase db;
    Result rc = ncmOpenContentMetaDatabase(&db, kStorage);
    if (R_FAILED(rc)) {
        return rc;
    }
    rc = ncmContentMetaDatabaseSet(&db, &key, package.metaRecord.data(), package.metaRecord.size());
    if (R_SUCCEEDED(rc)) {
        rc = ncmContentMetaDatabaseCommit(&db);
    }
    ncmContentMetaDatabaseClose(&db);
    return rc;
}

// Kayıtlı simge paketini sistemin dosya servisine açtırır. İmza denetimi
// burada işler; reddedilen bir kısayol ana ekranda bozuk simge olarak kalmaz.
Result verifyOpens(const Nca& control) {
    NcmContentStorage storage;
    Result rc = ncmOpenContentStorage(&storage, kStorage);
    if (R_FAILED(rc)) {
        return rc;
    }
    NcmContentId id;
    std::memcpy(&id, control.hash.data(), sizeof(id));
    char path[FS_MAX_PATH]{};
    rc = ncmContentStorageGetPath(&storage, path, sizeof(path), &id);
    ncmContentStorageClose(&storage);
    if (R_FAILED(rc)) {
        return rc;
    }
    FsFileSystem fs;
    rc = fsOpenFileSystemWithId(&fs, kTitleId, FsFileSystemType_ContentControl, path, FsContentAttributes_None);
    if (R_SUCCEEDED(rc)) {
        fsFsClose(&fs);
    }
    return rc;
}

} // namespace

InstallResult install(const std::string& nroPath) {
    using Status = InstallResult::Status;
    u64 running = 0;
    if (R_SUCCEEDED(svcGetInfo(&running, InfoType_ProgramId, CUR_PROCESS_HANDLE, 0)) && running == kTitleId) {
        return {Status::RunningFromShortcut, 0, ""};
    }

    Input input;
    input.titleId = kTitleId;
    input.storageId = kStorage;
    input.nroPath = nroPath;
    if (!readFile("romfs:/shortcut/main", input.loaderMain) || !readFile("romfs:/shortcut/main.npdm", input.loaderNpdm) ||
        !readFile("romfs:/shortcut/control.nacp", input.nacp) || !readFile("romfs:/shortcut/icon.jpg", input.icon) ||
        input.nacp.size() != sizeof(NacpStruct)) {
        return {Status::MissingResource, 0, "romfs"};
    }
    adjustNacp(input.nacp);

    u8 key[0x20];
    if (const Result rc = platform::deriveHeaderKey(key); R_FAILED(rc)) {
        return {Status::Failed, rc, "spl"};
    }
    const Crypto crypto{
        [](std::span<const std::uint8_t> data) {
            Hash hash;
            sha256CalculateHash(hash.data(), data.data(), data.size());
            return hash;
        },
        [&key](std::span<std::uint8_t> header) {
            Aes128XtsContext ctx;
            aes128XtsContextCreate(&ctx, key, key + 0x10, true);
            for (std::size_t sector = 0; sector * 0x200 < header.size(); ++sector) {
                aes128XtsContextResetSector(&ctx, sector, true);
                aes128XtsEncrypt(&ctx, header.data() + sector * 0x200, header.data() + sector * 0x200, 0x200);
            }
        },
    };
    const Package package = build(input, crypto);

    if (const Result rc = ncmInitialize(); R_FAILED(rc)) {
        return {Status::Failed, rc, "ncm"};
    }
    const Cleanup closeNcm([] { ncmExit(); });
    if (const Result rc = nsInitialize(); R_FAILED(rc)) {
        return {Status::Failed, rc, "ns"};
    }
    const Cleanup closeNs([] { nsExit(); });
    Service manager;
    if (const Result rc = nsGetApplicationManagerInterface(&manager); R_FAILED(rc)) {
        return {Status::Failed, rc, "ns"};
    }
    const Cleanup closeManager([&manager] { serviceClose(&manager); });

    // Yalnız bu uygulamanın kendi kimliğindeki eski kısayol silinir.
    nsDeleteApplicationCompletely(kTitleId);

    NcmContentMetaKey meta{};
    meta.id = kTitleId;
    meta.type = NcmContentMetaType_Application;
    meta.install_type = NcmContentInstallType_Full;

    const auto undo = [](Status status, Result rc, const char* step) {
        nsDeleteApplicationCompletely(kTitleId);
        return InstallResult{status, rc, step};
    };
    if (const Result rc = writeContents(package); R_FAILED(rc)) {
        return undo(Status::Failed, rc, "içerik");
    }
    if (const Result rc = verifyOpens(package.ncas[1]); R_FAILED(rc)) {
        return undo(Status::Rejected, rc, "imza denetimi");
    }
    if (const Result rc = writeMeta(package, meta); R_FAILED(rc)) {
        return undo(Status::Failed, rc, "kayıt");
    }
    if (const Result rc = platform::pushApplicationRecord(&manager, kTitleId, {meta, kStorage, {}}); R_FAILED(rc)) {
        return undo(Status::Failed, rc, "ana ekran");
    }
    platform::invalidateControlCache(&manager, kTitleId);
    return {};
}

} // namespace shortcut
