#include "mtp/responder.hpp"

#include "core/file_name.hpp"
#include "core/listing.hpp"
#include "mtp/dataset.hpp"
#include "platform/file_ops.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <new>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>

namespace mtp {
namespace {

constexpr std::size_t kBufferSize = 1024 * 1024;
constexpr std::size_t kHeaderSize = 12;
constexpr std::size_t kMaxDataset = 64 * 1024; // PC'den gelen bilgi kümeleri birkaç yüz bayttır
constexpr std::size_t kMaxRecent = 30;
constexpr std::uint32_t kStorage = 0x00010001;
constexpr std::uint32_t kPackageStorage = 0x00020001;
constexpr std::uint32_t kPackageRoot = 0xFFFFFFFE; // iç tutamaç: kurulum deposunun kökü, PC görmez
constexpr std::uint32_t kAll = 0xFFFFFFFF;
constexpr const char* kPartial = ".yarim";

enum Container : std::uint16_t { kCommand = 1, kData = 2, kResponse = 3 };

enum Operation : std::uint16_t {
    kGetDeviceInfo = 0x1001,
    kOpenSession = 0x1002,
    kCloseSession = 0x1003,
    kGetStorageIds = 0x1004,
    kGetStorageInfo = 0x1005,
    kGetNumObjects = 0x1006,
    kGetObjectHandles = 0x1007,
    kGetObjectInfo = 0x1008,
    kGetObject = 0x1009,
    kDeleteObject = 0x100B,
    kSendObjectInfo = 0x100C,
    kSendObject = 0x100D,
    kGetDevicePropDesc = 0x1014,
    kGetDevicePropValue = 0x1015,
    kMoveObject = 0x1019,
    kGetPartialObject = 0x101B,
    kGetObjectPropsSupported = 0x9801,
    kGetObjectPropDesc = 0x9802,
    kGetObjectPropValue = 0x9803,
    kSetObjectPropValue = 0x9804,
    kGetObjectPropList = 0x9805,
};
const std::vector<std::uint16_t> kOperations{
    kGetDeviceInfo,     kOpenSession,        kCloseSession,     kGetStorageIds,           kGetStorageInfo,    kGetNumObjects,
    kGetObjectHandles,  kGetObjectInfo,      kGetObject,        kDeleteObject,            kSendObjectInfo,    kSendObject,
    kGetDevicePropDesc, kGetDevicePropValue, kMoveObject,       kGetPartialObject,        kGetObjectPropsSupported,
    kGetObjectPropDesc, kGetObjectPropValue, kSetObjectPropValue, kGetObjectPropList};

enum Code : std::uint16_t {
    kOk = 0x2001,
    kGeneralError = 0x2002,
    kSessionNotOpen = 0x2003,
    kNotSupported = 0x2005,
    kIncomplete = 0x2007,
    kBadStorage = 0x2008,
    kBadHandle = 0x2009,
    kBadDeviceProp = 0x200A,
    kStoreFull = 0x200C,
    kAccessDenied = 0x200F,
    kPartialDeletion = 0x2012,
    kNoFormatFilter = 0x2014,
    kNoObjectInfo = 0x2015,
    kBadParent = 0x201A,
    kBadParameter = 0x201D,
    kSessionOpen = 0x201E,
    kBadPropCode = 0xA801,
    kNoGroups = 0xA807,
    kNoDepth = 0xA808,
};

constexpr std::uint16_t kFile = 0x3000;
constexpr std::uint16_t kFolder = 0x3001;
constexpr std::uint16_t kFriendlyName = 0xD402;

enum Prop : std::uint16_t {
    kPropStorage = 0xDC01,
    kPropFormat = 0xDC02,
    kPropProtection = 0xDC03,
    kPropSize = 0xDC04,
    kPropFileName = 0xDC07,
    kPropModified = 0xDC09,
    kPropParent = 0xDC0B,
    kPropUnique = 0xDC41,
    kPropName = 0xDC44,
};
const std::vector<std::uint16_t> kProps{kPropStorage, kPropFormat, kPropProtection, kPropSize, kPropFileName,
                                        kPropModified, kPropParent, kPropUnique,    kPropName};

enum Type : std::uint16_t { kU16 = 0x0004, kU32 = 0x0006, kU64 = 0x0008, kU128 = 0x000A, kString = 0xFFFF };

std::uint16_t typeOf(std::uint16_t prop) {
    switch (prop) {
    case kPropStorage:
    case kPropParent: return kU32;
    case kPropFormat:
    case kPropProtection: return kU16;
    case kPropSize: return kU64;
    case kPropUnique: return kU128;
    default: return kString;
    }
}

bool isProp(std::uint32_t prop) {
    return std::find(kProps.begin(), kProps.end(), prop) != kProps.end();
}

std::uint32_t read32(const std::uint8_t* at) {
    return at[0] | at[1] << 8 | at[2] << 16 | static_cast<std::uint32_t>(at[3]) << 24;
}

std::uint16_t read16(const std::uint8_t* at) {
    return static_cast<std::uint16_t>(at[0] | at[1] << 8);
}

void writeHeader(std::uint8_t* at, std::uint32_t length, std::uint16_t type, std::uint16_t code, std::uint32_t transaction) {
    Writer header;
    header.u32(length);
    header.u16(type);
    header.u16(code);
    header.u32(transaction);
    std::memcpy(at, header.data().data(), kHeaderSize);
}

std::uint32_t containerLength(std::uint64_t payload) {
    return static_cast<std::uint32_t>(std::min<std::uint64_t>(payload + kHeaderSize, kAll));
}

std::string dateText(std::int64_t time) {
    const auto value = static_cast<std::time_t>(time);
    std::tm parts{};
    char text[32];
    if (time <= 0 || !localtime_r(&value, &parts) || !std::strftime(text, sizeof(text), "%Y%m%dT%H%M%S", &parts)) {
        return {};
    }
    return text;
}

// PC'den gelen ad yalnız ad olmalı; yol parçası taşıyamaz.
bool isPlainName(const std::string& name) {
    return core::checkFileName(name) == core::NameError::None;
}

} // namespace

class Responder::Buffer {
public:
    Buffer() : m_data(static_cast<std::uint8_t*>(::operator new(kBufferSize, std::align_val_t{Transport::kAlignment}))) {}
    ~Buffer() { ::operator delete(m_data, std::align_val_t{Transport::kAlignment}); }
    Buffer(const Buffer&) = delete;
    Buffer& operator=(const Buffer&) = delete;
    std::uint8_t* data() { return m_data; }

private:
    std::uint8_t* m_data;
};

Responder::Responder(Transport& transport, Config config)
    : m_transport(transport), m_config(std::move(config)), m_buffer(std::make_shared<Buffer>()) {}

void Responder::run() {
    for (;;) {
        std::size_t size = 0;
        auto link = m_transport.read(m_buffer->data(), m_transport.packetSize(), size);
        const auto* at = m_buffer->data();
        if (link == Link::Ok && size >= kHeaderSize && read16(at + 4) == kCommand) {
            Request request{.code = read16(at + 6), .transaction = read32(at + 8)};
            for (std::size_t i = 0; i < 5 && kHeaderSize + i * 4 + 4 <= size; ++i) {
                request.params[i] = read32(at + kHeaderSize + i * 4);
            }
            link = serve(request);
        } // başka her şey önceki aktarımın kalıntısı ya da kapanış paketidir
        switch (link) {
        case Link::Ok:
            break;
        case Link::Stopped:
            resetSession();
            return;
        case Link::Disconnected:
            resetSession();
            break;
        case Link::Cancelled:
            m_pending.reset();
            break;
        case Link::Failed:
            m_pending.reset();
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            break;
        }
    }
}

Status Responder::status() const {
    const std::lock_guard lock(m_mutex);
    return m_status;
}

void Responder::resetSession() {
    m_session = false;
    m_pending.reset();
    m_nodes.clear();
    m_handles.clear();
    m_packages.clear();
    const std::lock_guard lock(m_mutex);
    m_status.connected = false;
}

void Responder::begin(const std::string& file, std::uint64_t total, bool toConsole, bool package) {
    const std::lock_guard lock(m_mutex);
    m_status.file = file;
    m_status.package = package;
    m_status.total = total;
    m_status.done = 0;
    m_status.toConsole = toConsole;
}

void Responder::advance(std::uint64_t bytes) {
    const std::lock_guard lock(m_mutex);
    m_status.done += bytes;
    m_status.moved += bytes;
}

void Responder::finish(const std::string& name, std::uint64_t bytes, bool toConsole, bool ok) {
    const std::lock_guard lock(m_mutex);
    m_status.file.clear();
    m_status.finished += ok;
    m_status.recent.push_front({name, bytes, toConsole, ok});
    if (m_status.recent.size() > kMaxRecent) {
        m_status.recent.pop_back();
    }
}

Link Responder::serve(const Request& request) {
    m_request = request;
    if (request.code != kSendObject) {
        m_pending.reset();
    }
    if (request.code == kGetDeviceInfo) {
        return getDeviceInfo();
    }
    if (request.code == kOpenSession) {
        if (m_session) {
            return respond(kSessionOpen);
        }
        if (request.params[0] == 0) {
            return respond(kBadParameter);
        }
        m_session = true;
        {
            const std::lock_guard lock(m_mutex);
            m_status.connected = true;
        }
        return respond(kOk);
    }
    if (!m_session) {
        return respond(kSessionNotOpen);
    }
    const auto dataset = [this](const Writer& out) {
        const auto link = sendData(out.data());
        return link == Link::Ok ? respond(kOk) : link;
    };
    switch (request.code) {
    case kCloseSession: {
        resetSession();
        return respond(kOk);
    }
    case kGetStorageIds: {
        Writer out;
        out.array32(m_config.packages ? std::vector<std::uint32_t>{kStorage, kPackageStorage} : std::vector<std::uint32_t>{kStorage});
        return dataset(out);
    }
    case kGetStorageInfo: return getStorageInfo();
    case kGetNumObjects: return getHandles(true);
    case kGetObjectHandles: return getHandles(false);
    case kGetObjectInfo: return getObjectInfo();
    case kGetObject: return getObject(0, std::nullopt);
    case kGetPartialObject: return getObject(request.params[1], request.params[2]);
    case kDeleteObject: return deleteObject();
    case kSendObjectInfo: return sendObjectInfo();
    case kSendObject: return sendObject();
    case kMoveObject: return moveObject();
    case kGetDevicePropDesc: return getDeviceProp(true);
    case kGetDevicePropValue: return getDeviceProp(false);
    case kGetObjectPropsSupported: {
        Writer out;
        out.array16(kProps);
        return dataset(out);
    }
    case kGetObjectPropDesc: return getPropDesc();
    case kGetObjectPropValue: return getPropValue();
    case kSetObjectPropValue: return setPropValue();
    case kGetObjectPropList: return getPropList();
    default: return respond(kNotSupported);
    }
}

Link Responder::respond(std::uint16_t code, std::initializer_list<std::uint32_t> params) {
    Writer out;
    for (const auto param : params) {
        out.u32(param);
    }
    const auto& data = out.data();
    writeHeader(m_buffer->data(), containerLength(data.size()), kResponse, code, m_request.transaction);
    std::copy(data.begin(), data.end(), m_buffer->data() + kHeaderSize);
    return m_transport.write(m_buffer->data(), kHeaderSize + data.size(), true);
}

Link Responder::sendData(const std::vector<std::uint8_t>& payload) {
    writeHeader(m_buffer->data(), containerLength(payload.size()), kData, m_request.code, m_request.transaction);
    std::size_t used = kHeaderSize;
    std::size_t at = 0;
    for (;;) {
        const auto part = std::min(payload.size() - at, kBufferSize - used);
        std::copy_n(payload.begin() + static_cast<std::ptrdiff_t>(at), part, m_buffer->data() + used);
        at += part;
        const bool last = at == payload.size();
        const auto link = m_transport.write(m_buffer->data(), used + part, last);
        if (link != Link::Ok || last) {
            return link;
        }
        used = 0;
    }
}

Link Responder::receiveData(std::optional<std::uint64_t> size, const Sink& sink, bool& complete) {
    complete = false;
    auto* buffer = m_buffer->data();
    const std::size_t packet = m_transport.packetSize();
    std::size_t got = 0;
    // İlk paket komutun kapanış paketi olabilir; o boş gelir.
    for (int i = 0; i < 2 && got == 0; ++i) {
        if (const auto link = m_transport.read(buffer, packet, got); link != Link::Ok) {
            return link;
        }
    }
    if (got < kHeaderSize || read16(buffer + 4) != kData) {
        return Link::Failed;
    }
    const std::uint32_t length = read32(buffer);
    if (length != kAll) {
        if (length < kHeaderSize) {
            return Link::Failed;
        }
        size = length - kHeaderSize;
    }
    const std::size_t first = got - kHeaderSize;
    std::uint64_t left = size.value_or(UINT64_MAX);
    bool ok = true;
    // Yazma başarısız olsa da veri evresi sonuna dek okunur; yoksa PC yanıtı alamaz.
    const auto take = [&](const std::uint8_t* data, std::size_t bytes) {
        const auto part = static_cast<std::size_t>(std::min<std::uint64_t>(bytes, left));
        left -= size ? part : 0;
        ok = ok && (part == 0 || sink(data, part));
    };
    take(buffer + kHeaderSize, first);
    // Bazı PC'ler başlığı tek başına kısa paketle yollar; veri ondan sonra gelir.
    bool ended = got < packet && first > 0;
    while (left > 0 && !ended) {
        // Bilinen boyutta fazlası istenmez: PC kapanış paketi yollamazsa beklenmez.
        const auto rounded = left > kBufferSize ? kBufferSize : (static_cast<std::size_t>(left) + packet - 1) / packet * packet;
        const std::size_t ask = std::min(kBufferSize, rounded);
        if (const auto link = m_transport.read(buffer, ask, got); link != Link::Ok) {
            return link;
        }
        take(buffer, got);
        ended = got < ask;
    }
    complete = ok && (!size || left == 0);
    return Link::Ok;
}

Link Responder::receiveDataset(std::vector<std::uint8_t>& out, bool& complete) {
    return receiveData(
        std::nullopt,
        [&out](const std::uint8_t* data, std::size_t size) {
            if (out.size() + size > kMaxDataset) {
                return false;
            }
            out.insert(out.end(), data, data + size);
            return true;
        },
        complete);
}

Link Responder::getDeviceInfo() {
    Writer out;
    out.u16(100); // PTP 1.00
    out.u32(6);   // MTP eklentisi
    out.u16(100);
    out.string("microsoft.com: 1.0;");
    out.u16(0);
    out.array16(kOperations);
    out.array16({}); // olay yok: klasörü bu bağlantı dışında değiştiren yok
    out.array16({kFriendlyName});
    out.array16({});
    out.array16({kFile, kFolder});
    out.string("heyaliriza");
    out.string("Nintendo Switch");
    out.string(m_config.version);
    out.string("toplu-yukleyici");
    const auto link = sendData(out.data());
    return link == Link::Ok ? respond(kOk) : link;
}

Link Responder::getStorageInfo() {
    const auto storage = m_request.params[0];
    if (!isStorage(storage)) {
        return respond(kBadStorage);
    }
    const auto space = m_config.space();
    Writer out;
    out.u16(4); // çıkarılabilir RAM
    out.u16(2); // klasörlü dosya sistemi
    out.u16(0); // okunur ve yazılır
    out.u64(space.total);
    out.u64(space.free);
    out.u32(kAll);
    out.string(storage == kStorage ? m_config.storageName : m_config.packagesName);
    out.string({});
    const auto link = sendData(out.data());
    return link == Link::Ok ? respond(kOk) : link;
}

std::uint32_t Responder::handleFor(std::uint32_t parent, const std::string& name) {
    const auto [it, added] = m_handles.try_emplace({parent, name}, m_next);
    if (added) {
        m_nodes[m_next++] = {parent, name};
    }
    return it->second;
}

bool Responder::isStorage(std::uint32_t storage) const {
    return storage == kStorage || (storage == kPackageStorage && m_config.packages);
}

bool Responder::isPackage(std::uint32_t handle) const {
    return handle == kPackageRoot || m_packages.contains(handle);
}

std::uint32_t Responder::storageOf(std::uint32_t handle) const {
    return isPackage(handle) ? kPackageStorage : kStorage;
}

std::uint32_t Responder::parentOf(std::uint32_t handle) const {
    const auto parent = m_nodes.at(handle).parent;
    return parent == kPackageRoot ? 0 : parent;
}

std::uint32_t Responder::resolveParent(std::uint32_t storage, std::uint32_t requested) const {
    if (requested != 0 && requested != kAll) {
        return requested;
    }
    return storage == kPackageStorage ? kPackageRoot : 0;
}

std::optional<std::string> Responder::pathOf(std::uint32_t handle) const {
    std::vector<const std::string*> names;
    while (handle != 0) {
        const auto it = m_nodes.find(handle);
        if (it == m_nodes.end()) {
            return std::nullopt; // üst klasörü silinmiş
        }
        names.push_back(&it->second.name);
        handle = it->second.parent;
    }
    std::string path = m_config.root;
    for (auto it = names.rbegin(); it != names.rend(); ++it) {
        path = core::joinPath(path, **it);
    }
    return path;
}

std::optional<Responder::Object> Responder::find(std::uint32_t handle) const {
    if (const auto it = m_packages.find(handle); it != m_packages.end()) {
        return it->second;
    }
    const auto path = handle ? pathOf(handle) : std::nullopt;
    struct stat st {};
    if (!path || stat(path->c_str(), &st) != 0) {
        return std::nullopt;
    }
    const bool isDir = S_ISDIR(st.st_mode);
    return Object{*path, isDir, isDir ? 0 : static_cast<std::uint64_t>(st.st_size), static_cast<std::int64_t>(st.st_mtime)};
}

bool Responder::list(std::uint32_t parent, bool recursive, std::vector<std::uint32_t>& out) {
    std::vector<std::uint32_t> folders{parent};
    for (bool first = true; !folders.empty(); first = false) {
        const auto folder = folders.back();
        folders.pop_back();
        if (isPackage(folder)) {
            if (folder != kPackageRoot && !m_packages.at(folder).isDir) {
                return false;
            }
            for (const auto& [handle, object] : m_packages) {
                if (m_nodes.at(handle).parent == folder) {
                    out.push_back(handle);
                    if (recursive && object.isDir) {
                        folders.push_back(handle);
                    }
                }
            }
            continue;
        }
        const auto path = pathOf(folder);
        DIR* dir = path ? opendir(path->c_str()) : nullptr;
        if (!dir) {
            if (first) {
                return false;
            }
            continue;
        }
        while (const dirent* entry = readdir(dir)) {
            const std::string name = entry->d_name;
            if (name == "." || name == "..") {
                continue;
            }
            const auto handle = handleFor(folder, name);
            out.push_back(handle);
            if (recursive && entry->d_type == DT_DIR) {
                folders.push_back(handle);
            }
        }
        closedir(dir);
    }
    return true;
}

Link Responder::getHandles(bool countOnly) {
    const auto [storage, format, parent, unused1, unused2] = m_request.params;
    if (!isStorage(storage) && storage != kAll) {
        return respond(kBadStorage);
    }
    if (format != 0 && format != kAll) {
        return respond(kNoFormatFilter);
    }
    // 0: bütün nesneler; 0xFFFFFFFF: yalnız kökteki nesneler.
    std::vector<std::uint32_t> handles;
    if (!list(resolveParent(storage, parent), parent == 0, handles)) {
        return respond(kBadParent);
    }
    if (storage == kAll && m_config.packages && (parent == 0 || parent == kAll)) {
        list(kPackageRoot, parent == 0, handles);
    }
    if (countOnly) {
        return respond(kOk, {static_cast<std::uint32_t>(handles.size())});
    }
    Writer out;
    out.array32(handles);
    const auto link = sendData(out.data());
    return link == Link::Ok ? respond(kOk) : link;
}

Link Responder::getObjectInfo() {
    const auto handle = m_request.params[0];
    const auto object = find(handle);
    if (!object) {
        return respond(kBadHandle);
    }
    Writer out;
    out.u32(storageOf(handle));
    out.u16(object->isDir ? kFolder : kFile);
    out.u16(0);
    out.u32(static_cast<std::uint32_t>(std::min<std::uint64_t>(object->size, kAll)));
    out.u16(0); // küçük resim ve görüntü alanları
    for (int i = 0; i < 6; ++i) {
        out.u32(0);
    }
    out.u32(parentOf(handle));
    out.u16(object->isDir ? 1 : 0);
    out.u32(0);
    out.u32(0);
    out.string(m_nodes.at(handle).name);
    out.string({});
    out.string(dateText(object->modified));
    out.string({});
    const auto link = sendData(out.data());
    return link == Link::Ok ? respond(kOk) : link;
}

Link Responder::getObject(std::uint64_t offset, std::optional<std::uint32_t> length) {
    const auto object = find(m_request.params[0]);
    if (!object || object->isDir) {
        return respond(kBadHandle);
    }
    if (isPackage(m_request.params[0])) {
        return respond(kAccessDenied); // kurulan paket geri verilemez
    }
    const int fd = open(object->path.c_str(), O_RDONLY);
    if (fd < 0) {
        return respond(kAccessDenied);
    }
    offset = std::min(offset, object->size);
    const std::uint64_t total = std::min<std::uint64_t>(object->size - offset, length ? *length : UINT64_MAX);
    const std::string name = m_nodes.at(m_request.params[0]).name;
    if (!length) {
        begin(name, total, false);
    }
    bool ok = offset == 0 || lseek(fd, static_cast<off_t>(offset), SEEK_SET) >= 0;
    writeHeader(m_buffer->data(), containerLength(total), kData, m_request.code, m_request.transaction);
    std::size_t used = kHeaderSize;
    std::uint64_t sent = 0;
    Link link = Link::Ok;
    for (bool last = false; !last && link == Link::Ok;) {
        const auto want = static_cast<std::size_t>(std::min<std::uint64_t>(total - sent, kBufferSize - used));
        std::size_t part = 0;
        while (ok && part < want) {
            const auto got = read(fd, m_buffer->data() + used + part, want - part);
            ok = got > 0;
            part += ok ? static_cast<std::size_t>(got) : 0;
        }
        sent += part;
        last = !ok || sent == total; // okunamazsa kısa keser, yanıt "eksik" der
        link = m_transport.write(m_buffer->data(), used + part, last);
        if (link == Link::Ok) {
            advance(part);
        }
        used = 0;
    }
    close(fd);
    if (!length) {
        finish(name, sent, false, ok && link == Link::Ok);
    }
    if (link != Link::Ok) {
        return link;
    }
    return length ? respond(ok ? kOk : kIncomplete, {static_cast<std::uint32_t>(sent)}) : respond(ok ? kOk : kIncomplete);
}

Link Responder::sendObjectInfo() {
    const auto [storage, requestedParent, unused1, unused2, unused3] = m_request.params;
    std::vector<std::uint8_t> data;
    bool complete = false;
    if (const auto link = receiveDataset(data, complete); link != Link::Ok) {
        return link;
    }
    const std::uint32_t parent = resolveParent(storage, requestedParent);
    if (!isStorage(storage) && storage != 0) {
        return respond(kBadStorage);
    }
    const auto folder = parent == kPackageRoot ? std::optional(Object{{}, true, 0, 0})
                        : parent               ? find(parent)
                                               : std::optional(Object{m_config.root, true, 0, 0});
    if (!folder || !folder->isDir) {
        return respond(kBadParent);
    }
    Reader in(data);
    in.skip(4);
    const auto format = in.u16();
    in.skip(2);
    const auto size = in.u32();
    in.skip(2 + 6 * 4 + 4 + 2 + 4 + 4);
    const auto name = in.string();
    if (!complete || !in.ok() || !isPlainName(name)) {
        return respond(kBadParameter);
    }
    if (isPackage(parent)) {
        return addPackageObject(requestedParent, parent, format, size, name);
    }
    const std::string path = core::joinPath(folder->path, name);
    struct stat st {};
    const bool exists = stat(path.c_str(), &st) == 0;
    if (format == kFolder) {
        // Klasör zaten varsa PC'nin göndereceği dosyalar onun içine eklenir.
        if (exists ? !S_ISDIR(st.st_mode) : mkdir(path.c_str(), 0777) != 0) {
            return respond(kAccessDenied);
        }
        return respond(kOk, {kStorage, requestedParent, handleFor(parent, name)});
    }
    if (exists && S_ISDIR(st.st_mode)) {
        return respond(kAccessDenied);
    }
    if (size != kAll && size > m_config.space().free) {
        return respond(kStoreFull);
    }
    m_pending = Pending{handleFor(parent, name), path, name, size == kAll ? std::nullopt : std::optional<std::uint64_t>(size)};
    return respond(kOk, {kStorage, requestedParent, m_pending->handle});
}

// Klasör de atılabilir; içindeki paketler tek tek kurulur, klasörün kendisi yalnız görünür.
Link Responder::addPackageObject(std::uint32_t requestedParent, std::uint32_t parent, std::uint16_t format, std::uint32_t size,
                                 const std::string& name) {
    const bool isDir = format == kFolder;
    if (!isDir && !m_config.packages->accepts(name)) {
        return respond(kAccessDenied);
    }
    if (!isDir && size != kAll && size > m_config.space().free) {
        return respond(kStoreFull);
    }
    const auto handle = handleFor(parent, name);
    if (isDir) {
        m_packages[handle] = {{}, true, 0, static_cast<std::int64_t>(std::time(nullptr))};
    } else {
        m_pending = Pending{handle, {}, name, size == kAll ? std::nullopt : std::optional<std::uint64_t>(size), true};
    }
    return respond(kOk, {kPackageStorage, requestedParent, handle});
}

Link Responder::sendPackage(const Pending& pending) {
    auto& packages = *m_config.packages;
    begin(pending.name, pending.size.value_or(0), true, true);
    packages.begin(pending.name, pending.size);
    std::uint64_t received = 0;
    bool complete = false;
    const auto link = receiveData(
        pending.size,
        [&](const std::uint8_t* data, std::size_t size) {
            packages.write(data, size);
            received += size;
            advance(size);
            return true;
        },
        complete);
    const bool ok = packages.end(link == Link::Ok && complete);
    if (ok) {
        m_packages[pending.handle] = {{}, false, received, static_cast<std::int64_t>(std::time(nullptr))};
    }
    {
        const std::lock_guard lock(m_mutex);
        m_status.file.clear(); // sonucu kuran taraf gösterir
        m_status.finished += ok;
    }
    return link == Link::Ok ? respond(ok ? kOk : kGeneralError) : link;
}

Link Responder::sendObject() {
    const auto pending = std::exchange(m_pending, std::nullopt);
    if (pending && pending->package) {
        return sendPackage(*pending);
    }
    // Eskisinin yerine ancak yenisi tam gelince geçer.
    const std::string partial = pending ? pending->path + kPartial : std::string{};
    const int fd = pending ? open(partial.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0666) : -1;
    if (pending) {
        begin(pending->name, pending->size.value_or(0), true);
    }
    std::uint64_t written = 0;
    bool complete = false;
    const auto link = receiveData(
        pending ? pending->size : std::nullopt,
        [&](const std::uint8_t* data, std::size_t size) {
            for (std::size_t at = 0; at < size;) {
                const auto got = fd < 0 ? -1 : write(fd, data + at, size - at);
                if (got <= 0) {
                    return false;
                }
                at += static_cast<std::size_t>(got);
            }
            written += size;
            advance(size);
            return true;
        },
        complete);
    if (!pending) {
        return link == Link::Ok ? respond(kNoObjectInfo) : link;
    }
    bool ok = link == Link::Ok && complete && fd >= 0;
    if (fd >= 0) {
        ok = close(fd) == 0 && ok;
        if (ok) {
            unlink(pending->path.c_str()); // SD kartta rename üzerine yazmaz; yoksa zararsız
            ok = std::rename(partial.c_str(), pending->path.c_str()) == 0;
        }
        if (!ok) {
            unlink(partial.c_str());
        }
    }
    finish(pending->name, written, true, ok);
    if (link != Link::Ok) {
        return link;
    }
    if (ok) {
        return respond(kOk);
    }
    return respond(fd < 0 ? kAccessDenied : m_config.space().free < kBufferSize ? kStoreFull : kIncomplete);
}

Link Responder::deleteObject() {
    const auto [handle, format, unused1, unused2, unused3] = m_request.params;
    if (format != 0) {
        return respond(kNoFormatFilter);
    }
    const auto object = find(handle); // "hepsini sil" (0xFFFFFFFF) bilinen bir nesne değildir, reddedilir
    if (!object) {
        return respond(kBadHandle);
    }
    if (isPackage(handle)) { // yalnız listeden düşer; kurulan oyuna dokunulmaz
        std::vector<std::uint32_t> handles{handle};
        if (object->isDir) {
            list(handle, true, handles);
        }
        for (const auto item : handles) {
            const auto node = m_nodes.at(item);
            m_handles.erase({node.parent, node.name});
            m_nodes.erase(item);
            m_packages.erase(item);
        }
        return respond(kOk);
    }
    const auto result = platform::removeTree(object->path, object->isDir, std::atomic<bool>{false});
    if (result.error) {
        return respond(result.removed ? kPartialDeletion : kAccessDenied);
    }
    const auto node = m_nodes.at(handle);
    m_handles.erase({node.parent, node.name});
    m_nodes.erase(handle);
    return respond(kOk);
}

std::uint16_t Responder::relocate(std::uint32_t handle, std::uint32_t parent, const std::string& name) {
    const auto from = pathOf(handle);
    const auto folder = pathOf(parent);
    if (!from || !folder) {
        return kBadHandle;
    }
    if (platform::renamePath(*from, core::joinPath(*folder, name)) != 0) {
        return kAccessDenied;
    }
    auto& node = m_nodes.at(handle);
    m_handles.erase({node.parent, node.name});
    if (const auto old = m_handles.find({parent, name}); old != m_handles.end()) {
        m_nodes.erase(old->second); // aynı adla önceden silinmiş nesne
        m_handles.erase(old);
    }
    node = {parent, name};
    m_handles[{parent, name}] = handle;
    return kOk;
}

Link Responder::moveObject() {
    const auto [handle, storage, requestedParent, unused1, unused2] = m_request.params;
    const std::uint32_t parent = resolveParent(storage, requestedParent);
    if (!isStorage(storage) && storage != 0) {
        return respond(kBadStorage);
    }
    if (!find(handle)) {
        return respond(kBadHandle);
    }
    if (isPackage(handle) || isPackage(parent)) {
        return respond(kAccessDenied); // iki depo arasında taşıma yok
    }
    if (const auto folder = parent ? find(parent) : std::nullopt; parent && (!folder || !folder->isDir)) {
        return respond(kBadParent);
    }
    return respond(relocate(handle, parent, std::string(m_nodes.at(handle).name)));
}

Link Responder::getDeviceProp(bool describe) {
    if (m_request.params[0] != kFriendlyName) {
        return respond(kBadDeviceProp);
    }
    const std::string name = "Nintendo Switch";
    Writer out;
    if (describe) {
        out.u16(kFriendlyName);
        out.u16(kString);
        out.u8(0); // yalnız okunur
        out.string(name);
        out.string(name);
        out.u8(0);
    } else {
        out.string(name);
    }
    const auto link = sendData(out.data());
    return link == Link::Ok ? respond(kOk) : link;
}

Link Responder::getPropDesc() {
    const auto prop = m_request.params[0];
    if (!isProp(prop)) {
        return respond(kBadPropCode);
    }
    const auto type = typeOf(static_cast<std::uint16_t>(prop));
    Writer out;
    out.u16(static_cast<std::uint16_t>(prop));
    out.u16(type);
    out.u8(prop == kPropFileName); // yalnız ad değiştirilebilir
    switch (type) {
    case kU16: out.u16(0); break;
    case kU32: out.u32(0); break;
    case kU64: out.u64(0); break;
    case kU128: out.u128(0); break;
    default: out.string({}); break;
    }
    out.u32(0);
    out.u8(0);
    const auto link = sendData(out.data());
    return link == Link::Ok ? respond(kOk) : link;
}

namespace {

struct PropSource {
    std::uint32_t handle;
    std::uint32_t storage;
    std::uint32_t parent;
    const std::string& name;
    bool isDir;
    std::uint64_t size;
    std::int64_t modified;
};

void writeProp(Writer& out, std::uint16_t prop, const PropSource& object) {
    switch (prop) {
    case kPropStorage: return out.u32(object.storage);
    case kPropFormat: return out.u16(object.isDir ? kFolder : kFile);
    case kPropProtection: return out.u16(0);
    case kPropSize: return out.u64(object.size);
    case kPropModified: return out.string(dateText(object.modified));
    case kPropParent: return out.u32(object.parent);
    case kPropUnique: return out.u128(object.handle);
    default: return out.string(object.name);
    }
}

} // namespace

Link Responder::getPropValue() {
    const auto handle = m_request.params[0];
    const auto prop = m_request.params[1];
    if (!isProp(prop)) {
        return respond(kBadPropCode);
    }
    const auto object = find(handle);
    if (!object) {
        return respond(kBadHandle);
    }
    const auto& node = m_nodes.at(handle);
    Writer out;
    writeProp(out, static_cast<std::uint16_t>(prop), {handle, storageOf(handle), parentOf(handle), node.name, object->isDir, object->size, object->modified});
    const auto link = sendData(out.data());
    return link == Link::Ok ? respond(kOk) : link;
}

Link Responder::setPropValue() {
    const auto handle = m_request.params[0];
    const auto prop = m_request.params[1];
    std::vector<std::uint8_t> data;
    bool complete = false;
    if (const auto link = receiveDataset(data, complete); link != Link::Ok) {
        return link;
    }
    if (prop != kPropFileName) {
        return respond(isProp(prop) ? kAccessDenied : kBadPropCode);
    }
    if (!find(handle)) {
        return respond(kBadHandle);
    }
    if (isPackage(handle)) {
        return respond(kAccessDenied);
    }
    Reader in(data);
    const auto name = in.string();
    if (!complete || !in.ok() || !isPlainName(name)) {
        return respond(kBadParameter);
    }
    return respond(relocate(handle, m_nodes.at(handle).parent, name));
}

Link Responder::getPropList() {
    const auto [handle, format, prop, group, depth] = m_request.params;
    if (prop == 0) {
        return respond(group ? kNoGroups : kBadParameter);
    }
    if (depth > 1 && depth != kAll) {
        return respond(kNoDepth);
    }
    if (format != 0 && format != kAll) {
        return respond(kNoFormatFilter);
    }
    if (prop != kAll && !isProp(prop)) {
        return respond(kBadPropCode);
    }
    std::vector<std::uint32_t> handles;
    const bool root = handle == 0 || handle == kAll;
    if (!root) {
        if (!find(handle)) {
            return respond(kBadHandle);
        }
        handles.push_back(handle);
    }
    if ((root || depth != 0) && !list(root ? 0 : handle, depth == kAll, handles)) {
        // dosyanın altı yoktur; yalnız kendisi döner
        if (root) {
            return respond(kBadHandle);
        }
    }
    if (root && m_config.packages) {
        list(kPackageRoot, depth == kAll, handles);
    }
    Writer items;
    std::uint32_t count = 0;
    for (const auto item : handles) {
        const auto object = find(item);
        if (!object) {
            continue;
        }
        const auto& node = m_nodes.at(item);
        for (const auto code : kProps) {
            if (prop != kAll && prop != code) {
                continue;
            }
            items.u32(item);
            items.u16(code);
            items.u16(typeOf(code));
            writeProp(items, code, {item, storageOf(item), parentOf(item), node.name, object->isDir, object->size, object->modified});
            ++count;
        }
    }
    Writer out;
    out.u32(count);
    out.append(items);
    const auto link = sendData(out.data());
    return link == Link::Ok ? respond(kOk) : link;
}

} // namespace mtp
