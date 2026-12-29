// Servis çağrılarının sırası ve kayıt biçimleri sphaira'nın yükleme
// çekirdeğinden (yati, GPLv3) uyarlandı.
#include "platform/ncm_target.hpp"

#include "platform/text_file.hpp"
#include "platform/title_records.hpp"

#include <switch.h>

#include <algorithm>
#include <cstring>
#include <string_view>

namespace platform {
namespace {

using namespace install;

constexpr NcmStorageId kStorages[]{NcmStorageId_SdCard, NcmStorageId_BuiltInUser};
constexpr std::size_t kWriteSize = 512 * 1024; // dosya tabanlı emuMMC'de büyük yazmalar takılabiliyor
constexpr std::size_t kMaxMetaSize = 4 * 1024 * 1024;

NcmContentId toNcm(const ContentId& id) {
    NcmContentId out;
    std::memcpy(&out, id.data(), sizeof(out));
    return out;
}
NcmPlaceHolderId toNcm(const Placeholder& placeholder) {
    NcmPlaceHolderId out;
    std::memcpy(&out, placeholder.id.data(), sizeof(out));
    return out;
}
NcmContentMetaKey toNcm(const MetaKey& key) {
    NcmContentMetaKey out{};
    out.id = key.id;
    out.version = key.version;
    out.type = key.type;
    out.install_type = NcmContentInstallType_Full;
    return out;
}

// Satır: "<depolama no> <32 hex>"
struct Leftover {
    NcmStorageId storage;
    Placeholder placeholder;
};
std::vector<Leftover> readJournal(const std::string& path) {
    std::vector<Leftover> out;
    const std::string text = readTextFile(path, 64 * 1024).text;
    for (std::size_t at = 0; at + 34 <= text.size(); at += 35) {
        const auto id = contentIdFromName(text.substr(at + 2, 32) + ".");
        const int storage = text[at] - '0';
        if (id && (storage == NcmStorageId_SdCard || storage == NcmStorageId_BuiltInUser)) {
            out.push_back({static_cast<NcmStorageId>(storage), {*id}});
        }
    }
    return out;
}
bool writeJournal(const std::string& path, const std::vector<Leftover>& leftovers) {
    std::string text;
    for (const auto& item : leftovers) {
        text += std::to_string(static_cast<int>(item.storage)) + " " + toHex(item.placeholder.id) + "\n";
    }
    return writeTextFile(path, text);
}

class Sha256 : public Hasher {
public:
    Sha256() { sha256ContextCreate(&m_context); }
    void update(const void* data, std::size_t size) override { sha256ContextUpdate(&m_context, data, size); }
    Hash finish() override {
        Hash out;
        sha256ContextGetHash(&m_context, out.data());
        return out;
    }

private:
    Sha256Context m_context;
};

class Ctr : public CtrCipher {
public:
    Ctr(const Target::Key& key, const Target::Key& counter) { aes128CtrContextCreate(&m_context, key.data(), counter.data()); }
    void crypt(std::uint8_t* data, std::size_t size) override { aes128CtrCrypt(&m_context, data, data, size); }

private:
    Aes128CtrContext m_context;
};

struct Store {
    NcmStorageId id = NcmStorageId_None;
    NcmContentStorage contents{};
    NcmContentMetaDatabase metas{};
    bool open = false;
};

Result readMetaFile(FsFileSystem& fs, Bytes& out) {
    // libnx yolu FS_MAX_PATH bayt olarak gönderir; tampon o boyda olmalı.
    char path[FS_MAX_PATH]{"/"};
    FsDir dir;
    Result rc = fsFsOpenDirectory(&fs, path, FsDirOpenMode_ReadFiles, &dir);
    if (R_FAILED(rc)) {
        return rc;
    }
    s64 count = 0;
    FsDirectoryEntry entry{};
    rc = fsDirRead(&dir, &count, 1, &entry);
    fsDirClose(&dir);
    if (R_FAILED(rc)) {
        return rc;
    }
    if (count != 1) {
        return MAKERESULT(Module_Libnx, LibnxError_NotFound);
    }
    FsFile file;
    std::string_view(entry.name).copy(path + 1, sizeof(path) - 2); // gerisi zaten sıfır
    rc = fsFsOpenFile(&fs, path, FsOpenMode_Read, &file);
    if (R_FAILED(rc)) {
        return rc;
    }
    s64 size = 0;
    rc = fsFileGetSize(&file, &size);
    if (R_SUCCEEDED(rc) && (size <= 0 || static_cast<std::size_t>(size) > kMaxMetaSize)) {
        rc = MAKERESULT(Module_Libnx, LibnxError_BadInput);
    }
    if (R_SUCCEEDED(rc)) {
        out.resize(static_cast<std::size_t>(size));
        u64 got = 0;
        rc = fsFileRead(&file, 0, out.data(), out.size(), FsReadOption_None, &got);
        if (R_SUCCEEDED(rc) && got != out.size()) {
            rc = MAKERESULT(Module_Libnx, LibnxError_IoError);
        }
    }
    fsFileClose(&file);
    return rc;
}

class NcmTarget : public Target {
public:
    // Silinememiş eski kayıtlar listede kalır; yoksa ilk yeni kayıtta kaybolurlardı.
    explicit NcmTarget(std::string journal) : m_journalPath(std::move(journal)), m_leftovers(readJournal(m_journalPath)) {}
    ~NcmTarget() override {
        for (auto& store : m_stores) {
            if (store.open) {
                ncmContentMetaDatabaseClose(&store.metas);
                ncmContentStorageClose(&store.contents);
            }
        }
        if (m_manager.session) serviceClose(&m_manager);
        if (m_ns) nsExit();
        if (m_ncm) ncmExit();
    }

    Result open(NcmStorageId target) {
        Result rc = deriveHeaderKey(m_headerKey);
        if (R_FAILED(rc)) return rc;
        rc = ncmInitialize();
        if (R_FAILED(rc)) return rc;
        m_ncm = true;
        rc = nsInitialize();
        if (R_FAILED(rc)) return rc;
        m_ns = true;
        rc = nsGetApplicationManagerInterface(&m_manager);
        if (R_FAILED(rc)) return rc;
        for (std::size_t i = 0; i < std::size(kStorages); ++i) {
            auto& store = m_stores[i];
            store.id = kStorages[i];
            rc = ncmOpenContentStorage(&store.contents, store.id);
            if (R_SUCCEEDED(rc)) {
                rc = ncmOpenContentMetaDatabase(&store.metas, store.id);
                if (R_FAILED(rc)) ncmContentStorageClose(&store.contents);
            }
            store.open = R_SUCCEEDED(rc);
            if (store.id == target) {
                if (!store.open) return rc; // diğeri yalnız kurulu olanı bulmak için gerekir
                m_target = &store;
            }
        }
        return 0;
    }

    std::unique_ptr<Hasher> hasher() override { return std::make_unique<Sha256>(); }
    std::unique_ptr<CtrCipher> ctrCipher(const Key& key, const Key& counter) override { return std::make_unique<Ctr>(key, counter); }
    void onWorkerThread(int index) override {
        // Okuma 1., açma 2. çekirdekte; arayüz 0.'da. Olmazsa yalnız yavaşlar.
        svcSetThreadCoreMask(CUR_THREAD_HANDLE, 1 + index, BIT(1 + index));
    }
    std::uint32_t systemVersion() override {
        const u32 hos = hosversionGet();
        return install::systemVersion(HOSVER_MAJOR(hos), HOSVER_MINOR(hos), HOSVER_MICRO(hos));
    }
    Rc freeSpace(std::uint64_t& out) override {
        s64 size = 0;
        const Result rc = ncmContentStorageGetFreeSpaceSize(&m_target->contents, &size);
        out = size > 0 ? static_cast<std::uint64_t>(size) : 0;
        return rc;
    }

    Rc createPlaceholder(const ContentId& id, std::uint64_t size, Placeholder& out) override {
        NcmPlaceHolderId placeholder;
        Result rc = ncmContentStorageGeneratePlaceHolderId(&m_target->contents, &placeholder);
        if (R_FAILED(rc)) return rc;
        std::memcpy(out.id.data(), &placeholder, sizeof(placeholder));
        // Önce listeye yazılır: tam bu anda kapanırsa da bulunabilsin.
        m_leftovers.push_back({m_target->id, out});
        writeJournal(m_journalPath, m_leftovers);
        const NcmContentId content = toNcm(id);
        rc = ncmContentStorageCreatePlaceHolder(&m_target->contents, &content, &placeholder, static_cast<s64>(size));
        if (R_FAILED(rc)) forget(out);
        return rc;
    }
    Rc write(const Placeholder& placeholder, std::uint64_t offset, const void* data, std::size_t size) override {
        const NcmPlaceHolderId id = toNcm(placeholder);
        const auto* at = static_cast<const std::uint8_t*>(data);
        while (size > 0) {
            const std::size_t part = std::min(size, kWriteSize);
            if (const Result rc = ncmContentStorageWritePlaceHolder(&m_target->contents, &id, offset, at, part); R_FAILED(rc)) {
                return rc;
            }
            at += part;
            offset += part;
            size -= part;
        }
        return 0;
    }
    void deletePlaceholder(const Placeholder& placeholder) override {
        const NcmPlaceHolderId id = toNcm(placeholder);
        if (R_SUCCEEDED(ncmContentStorageDeletePlaceHolder(&m_target->contents, &id))) {
            forget(placeholder);
        }
    }

    Rc readMeta(const Placeholder& placeholder, std::span<const std::uint8_t> ncaHeader, Bytes& out) override {
        // Program kimliği şifreli başlıkta; NCA'nın kendisi değiştirilmez.
        u8 header[0x400];
        if (!decryptHeader(ncaHeader, header)) return MAKERESULT(Module_Libnx, LibnxError_BadInput);
        u64 programId = 0;
        std::memcpy(&programId, header + 0x210, sizeof(programId));

        const NcmPlaceHolderId id = toNcm(placeholder);
        Result rc = ncmContentStorageFlushPlaceHolder(&m_target->contents);
        if (R_FAILED(rc)) return rc;
        char path[FS_MAX_PATH]{};
        rc = ncmContentStorageGetPlaceHolderPath(&m_target->contents, path, sizeof(path), &id);
        if (R_FAILED(rc)) return rc;
        FsFileSystem fs;
        rc = fsOpenFileSystemWithId(&fs, programId, FsFileSystemType_ContentMeta, path, FsContentAttributes_All);
        if (R_FAILED(rc)) return rc;
        rc = readMetaFile(fs, out);
        fsFsClose(&fs);
        return rc;
    }
    bool isGameCard(std::span<const std::uint8_t> ncaHeader) override {
        u8 header[0x400];
        return decryptHeader(ncaHeader, header) && header[0x204] == 1; // DistributionType: GameCard
    }
    Rc rightsId(std::span<const std::uint8_t> ncaHeader, RightsId& out) override {
        u8 header[0x400];
        if (!decryptHeader(ncaHeader, header)) return MAKERESULT(Module_Libnx, LibnxError_BadInput);
        std::memcpy(out.data(), header + 0x230, out.size());
        return 0;
    }

    Rc hasContent(const ContentId& id, bool& out) override {
        const NcmContentId content = toNcm(id);
        return ncmContentStorageHas(&m_target->contents, &out, &content);
    }
    Rc registerContent(const ContentId& id, const Placeholder& placeholder) override {
        const NcmContentId content = toNcm(id);
        const NcmPlaceHolderId from = toNcm(placeholder);
        const Result rc = ncmContentStorageRegister(&m_target->contents, &content, &from);
        if (R_SUCCEEDED(rc)) forget(placeholder);
        return rc;
    }
    void deleteContent(const ContentId& id) override {
        const NcmContentId content = toNcm(id);
        ncmContentStorageDelete(&m_target->contents, &content);
    }

    Rc listInstalled(std::uint64_t applicationId, std::vector<MetaKey>& out) override {
        for (auto& store : m_stores) {
            if (!store.open) continue;
            std::vector<NcmContentMetaKey> keys(64);
            s32 total = 0;
            s32 written = 0;
            for (;;) {
                const Result rc = ncmContentMetaDatabaseList(&store.metas, &total, &written, keys.data(),
                                                             static_cast<s32>(keys.size()), NcmContentMetaType_Unknown,
                                                             applicationId, 0, UINT64_MAX, NcmContentInstallType_Full);
                if (R_FAILED(rc)) return rc;
                if (static_cast<std::size_t>(total) <= keys.size()) break;
                keys.resize(static_cast<std::size_t>(total));
            }
            for (s32 i = 0; i < written; ++i) {
                const auto& key = keys[static_cast<std::size_t>(i)];
                out.push_back({key.id, key.version, key.type});
            }
        }
        return 0;
    }
    Rc setMeta(const MetaKey& key, const Bytes& record) override {
        const NcmContentMetaKey meta = toNcm(key);
        const Result rc = ncmContentMetaDatabaseSet(&m_target->metas, &meta, record.data(), record.size());
        return R_FAILED(rc) ? rc : ncmContentMetaDatabaseCommit(&m_target->metas);
    }
    void removeMeta(const MetaKey& key) override {
        const NcmContentMetaKey meta = toNcm(key);
        ncmContentMetaDatabaseRemove(&m_target->metas, &meta);
        ncmContentMetaDatabaseCommit(&m_target->metas);
    }
    Rc pushRecord(std::uint64_t applicationId, const MetaKey& key) override {
        return pushApplicationRecord(&m_manager, applicationId, {toNcm(key), static_cast<u8>(m_target->id), {}});
    }
    Rc importTicket(const Bytes& ticket, const Bytes& certificate) override {
        Service es;
        Result rc = smGetService(&es, "es");
        if (R_FAILED(rc)) return rc;
        rc = serviceDispatch(&es, 1, // ImportTicket
                             .buffer_attrs = {SfBufferAttr_HipcMapAlias | SfBufferAttr_In,
                                              SfBufferAttr_HipcMapAlias | SfBufferAttr_In},
                             .buffers = {{ticket.data(), ticket.size()}, {certificate.data(), certificate.size()}});
        serviceClose(&es);
        return rc;
    }

    Rc removeOld(std::uint64_t, const MetaKey& old) override {
        const NcmContentMetaKey key = toNcm(old);
        for (auto& store : m_stores) {
            bool has = false;
            if (!store.open || R_FAILED(ncmContentMetaDatabaseHas(&store.metas, &has, &key)) || !has) continue;
            if (const Result rc = removeFrom(store, key); R_FAILED(rc)) return rc;
        }
        return 0;
    }
    void finish(std::uint64_t applicationId, std::uint32_t launchVersion) override {
        invalidateControlCache(&m_manager, applicationId);
        if (launchVersion && hosversionAtLeast(6, 0, 0) && R_SUCCEEDED(avmInitialize())) {
            avmPushLaunchVersion(applicationId, launchVersion);
            avmExit();
        }
    }

private:
    bool decryptHeader(std::span<const std::uint8_t> encrypted, u8 (&header)[0x400]) const {
        if (encrypted.size() < sizeof(header)) return false;
        Aes128XtsContext context;
        aes128XtsContextCreate(&context, m_headerKey, m_headerKey + 0x10, false);
        for (std::size_t sector = 0; sector < 2; ++sector) {
            aes128XtsContextResetSector(&context, sector, true);
            aes128XtsDecrypt(&context, header + sector * 0x200, encrypted.data() + sector * 0x200, 0x200);
        }
        return std::memcmp(header + 0x200, "NCA3", 4) == 0;
    }
    Result removeFrom(Store& store, const NcmContentMetaKey& key) {
        std::vector<NcmContentInfo> infos(64);
        s32 count = 0;
        for (;;) {
            const Result rc = ncmContentMetaDatabaseListContentInfo(&store.metas, &count, infos.data(),
                                                                    static_cast<s32>(infos.size()), &key, 0);
            if (R_FAILED(rc)) return rc;
            if (static_cast<std::size_t>(count) < infos.size()) break;
            infos.resize(infos.size() * 2);
        }
        Result rc = ncmContentMetaDatabaseRemove(&store.metas, &key);
        if (R_SUCCEEDED(rc)) rc = ncmContentMetaDatabaseCommit(&store.metas);
        for (s32 i = 0; i < count && R_SUCCEEDED(rc); ++i) {
            // Başka bir kaydın da kullandığı içerik silinmez.
            const auto& id = infos[static_cast<std::size_t>(i)].content_id;
            bool orphan = false;
            rc = ncmContentMetaDatabaseLookupOrphanContent(&store.metas, &orphan, &id, 1);
            if (R_SUCCEEDED(rc) && orphan) ncmContentStorageDelete(&store.contents, &id);
        }
        return rc;
    }
    void forget(const Placeholder& placeholder) {
        std::erase_if(m_leftovers, [&placeholder](const auto& item) { return item.placeholder == placeholder; });
        writeJournal(m_journalPath, m_leftovers);
    }

    const std::string m_journalPath;
    std::vector<Leftover> m_leftovers;
    u8 m_headerKey[0x20]{};
    Store m_stores[std::size(kStorages)];
    Store* m_target = nullptr;
    Service m_manager{};
    bool m_ncm = false;
    bool m_ns = false;
};

} // namespace

std::unique_ptr<Target> openNcmTarget(InstallStorage storage, const std::string& journal, Rc& rc) {
    cleanupLeftovers(journal);
    auto target = std::make_unique<NcmTarget>(journal);
    rc = target->open(storage == InstallStorage::SdCard ? NcmStorageId_SdCard : NcmStorageId_BuiltInUser);
    if (R_FAILED(rc)) {
        return nullptr;
    }
    return target;
}

void cleanupLeftovers(const std::string& journal) {
    const auto leftovers = readJournal(journal);
    if (leftovers.empty() || R_FAILED(ncmInitialize())) {
        return;
    }
    std::vector<Leftover> remaining;
    for (const auto& item : leftovers) {
        NcmContentStorage storage;
        if (R_FAILED(ncmOpenContentStorage(&storage, item.storage))) {
            remaining.push_back(item); // kart takılı değil; sonra yeniden denenir
            continue;
        }
        const NcmPlaceHolderId id = toNcm(item.placeholder);
        bool present = false;
        const Result rc = ncmContentStorageHasPlaceHolder(&storage, &present, &id);
        if (R_FAILED(rc) || (present && R_FAILED(ncmContentStorageDeletePlaceHolder(&storage, &id)))) {
            remaining.push_back(item);
        }
        ncmContentStorageClose(&storage);
    }
    ncmExit();
    writeJournal(journal, remaining);
}

} // namespace platform
