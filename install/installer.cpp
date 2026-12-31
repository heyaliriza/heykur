#include "install/installer.hpp"

#include "install/copy.hpp"

#include <algorithm>
#include <exception>
#include <map>

namespace install {
namespace {

constexpr std::size_t kNcaHeaderSize = 0xC00;
constexpr std::uint64_t kMaxTicketSize = 0x10000;

struct Content {
    ContentInfo info;
    const core::ContainerFile* file = nullptr;
    std::optional<core::NczInfo> ncz; // dosya sıkıştırılmışsa
    bool present = false; // aynı içerik konsolda zaten kayıtlı
    Placeholder placeholder{};
    RightsId rights{}; // sıfırsa ticket gerekmiyor
    Hash hash{}; // yazılanın hash'i
};

struct Title {
    TitleInfo info;
    ContentMeta meta;
    Content self; // CNMT'nin kendisi
    std::vector<Content> contents;
    std::vector<MetaKey> old; // başarıdan sonra silinecek eski sürümler
    std::optional<std::uint32_t> launchVersion; // base ve update'te: kurulu en yeni sürüm
};

bool failed(const Failure& failure) {
    return failure.reason != Reason::None;
}

// İstisna yalnız o paketi durdurur; kuyruk sıradakiyle sürer.
Failure unexpected(const std::exception& error) {
    return {Step::Open, Reason::Unexpected, 0, error.what()};
}

Failure systemError(Step step, Rc rc, std::string content = {}) {
    return {step, rc ? Reason::System : Reason::None, rc, std::move(content)};
}

class Session {
public:
    Session(const core::ReadAt& read, Target& target, const std::atomic<bool>& cancel)
        : m_read(read), m_target(target), m_cancel(cancel) {}
    ~Session() {
        for (const auto& placeholder : m_placeholders) {
            m_target.deletePlaceholder(placeholder);
        }
    }
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    // Paketin bütün CNMT'lerini okur. İptalde titles eksik kalır.
    Failure open();
    // Akıştaki bütün içerikleri geçici alana alır; sonra open() onları kullanır.
    Failure receive(ForwardReader& stream);
    // Konsoldaki duruma göre: kurulu mu, base'i var mı, hangi eskisi silinecek.
    Failure classify(Title& title);
    Failure readIdentities(std::vector<core::TitleIdentity>& out);
    // cancelled(): iptal edildiyse Failure boş döner.
    Failure installTitle(Title& title, const std::function<void(std::uint64_t)>& written);
    // İçeriği geçici alana alır ve hash'ini denetler.
    Failure copy(Content& content, Step step, const std::function<void(std::uint64_t)>& written);
    bool cancelled() const { return m_cancelled; }

    std::vector<Title> titles;

private:
    Failure listMetas(std::vector<const core::ContainerFile*>& metas);
    // CNMT'yi sisteme açtırıp okur. Kurulmayan türde title.meta.key.type 0 kalır.
    Failure loadMeta(const core::ContainerFile& file, Title& title);
    Failure openTitle(const core::ContainerFile& file, Title& title);
    Failure unusable(Step step, std::uint64_t offset, std::string content = {}) const;
    Failure importTickets(const Title& title);
    Failure commit(Title& title);
    Failure registerOne(Content& content, std::vector<ContentId>& registered);
    Failure attach(Content& content);
    const core::ContainerFile* find(const std::string& name) const;
    void release(const Placeholder& placeholder) { std::erase(m_placeholders, placeholder); }

    const core::ReadAt& m_read;
    Target& m_target;
    const std::atomic<bool>& m_cancel;
    bool m_cancelled = false;
    std::vector<core::ContainerFile> m_files;
    std::vector<Placeholder> m_placeholders; // henüz kaydedilmemiş olanlar
    struct Received {
        Placeholder placeholder;
        Hash hash;
    };
    std::map<std::string, Received> m_received; // akıştan geldiyse
};

const core::ContainerFile* Session::find(const std::string& name) const {
    const auto it = std::find_if(m_files.begin(), m_files.end(), [&name](const auto& f) { return f.name == name; });
    return it == m_files.end() ? nullptr : &*it;
}

// CNMT okunmadan önce yalnız ad bilinir; o da hash'in ilk yarısıdır.
bool nameMatches(const ContentId& id, const Hash& hash) {
    return std::equal(id.begin(), id.end(), hash.begin());
}

Failure Session::copy(Content& content, Step step, const std::function<void(std::uint64_t)>& written) {
    const std::string& name = content.file->name;
    if (const auto it = m_received.find(name); it != m_received.end()) {
        // Adı gelirken denetlendi; içerikte hash'in tamamı da tutmalı.
        content.placeholder = it->second.placeholder;
        const bool matches = step == Step::Meta || it->second.hash == content.info.hash;
        return {step, matches ? Reason::None : Reason::HashMismatch, 0, name};
    }
    if (const Rc rc = m_target.createPlaceholder(content.info.id, content.info.size, content.placeholder)) {
        return systemError(step, rc, name);
    }
    m_placeholders.push_back(content.placeholder);
    const auto result = copyContent(m_read, *content.file, content.ncz ? &*content.ncz : nullptr, content.info.size, m_target,
                                    content.placeholder, m_cancel, written);
    switch (result.status) {
    case CopyResult::Status::Cancelled:
        m_cancelled = true;
        return {};
    case CopyResult::Status::ReadFailed:
        return {step, Reason::ReadFailed, 0, name};
    case CopyResult::Status::DecodeFailed:
        return {step, Reason::DecodeFailed, 0, name};
    case CopyResult::Status::WriteFailed:
        return systemError(step, result.rc, name);
    case CopyResult::Status::Ok:
        break;
    }
    // İçerikte SHA-256'nın tamamı CNMT'dekiyle karşılaştırılır. CNMT'nin tam
    // hash'i ise hiçbir yerde yazmaz; adı, hash'inin ilk yarısıdır.
    content.hash = result.hash;
    const bool matches = step == Step::Meta ? nameMatches(content.info.id, result.hash) : result.hash == content.info.hash;
    if (!matches) {
        return {step, Reason::HashMismatch, 0, name};
    }
    return {};
}

// Yeri okunamıyorsa suç paketin yapısında değil, diskte ya da dosyanın eksik olmasındadır.
Failure Session::unusable(Step step, std::uint64_t offset, std::string content) const {
    char byte;
    return {step, m_read(offset, &byte, 1) ? Reason::BadPackage : Reason::ReadFailed, 0, std::move(content)};
}

// Sıkıştırılmışsa başlığını okur, değilse boyutunu CNMT ile karşılaştırır.
Failure Session::attach(Content& content) {
    if (!content.file->name.ends_with(".ncz")) {
        return {Step::Meta, content.file->size == content.info.size ? Reason::None : Reason::BadPackage, 0, content.file->name};
    }
    content.ncz = core::readNczInfo(m_read, *content.file);
    return content.ncz ? Failure{} : unusable(Step::Meta, content.file->offset, content.file->name);
}

Failure Session::loadMeta(const core::ContainerFile& file, Title& title) {
    const auto id = contentIdFromName(file.name);
    if (!id || file.size < kNcaHeaderSize) {
        return {Step::Meta, Reason::BadPackage, 0, file.name};
    }
    title.self.file = &file;
    title.self.info.id = *id;
    title.self.info.size = file.size;
    if (auto failure = attach(title.self); failed(failure)) {
        return failure;
    }
    title.self.info.size = title.self.ncz ? title.self.ncz->size : file.size;
    if (auto failure = copy(title.self, Step::Meta, {}); failed(failure) || m_cancelled) {
        return failure;
    }
    Bytes header(kNcaHeaderSize);
    if (!m_read(file.offset, header.data(), header.size())) {
        return {Step::Meta, Reason::ReadFailed, 0, file.name};
    }
    Bytes data;
    if (const Rc rc = m_target.readMeta(title.self.placeholder, header, data)) {
        return systemError(Step::Meta, rc, file.name);
    }
    if (data.size() > 0xC && !isInstallable(data[0xC])) {
        return {};
    }
    auto meta = parseContentMeta(data);
    if (!meta) {
        return {Step::Meta, Reason::BadPackage, 0, file.name};
    }
    title.meta = std::move(*meta);
    return {};
}

Failure Session::openTitle(const core::ContainerFile& file, Title& title) {
    if (auto failure = loadMeta(file, title); failed(failure) || m_cancelled || !title.meta.key.type) {
        return failure;
    }
    if (const Rc rc = m_target.hasContent(title.self.info.id, title.self.present)) {
        return systemError(Step::Meta, rc, file.name);
    }
    for (const auto& info : title.meta.contents) {
        if (info.type == kDeltaFragment) {
            continue;
        }
        Content content{.info = info, .file = nullptr, .ncz = {}, .present = false, .placeholder = {}, .rights = {}, .hash = {}};
        const std::string name = toHex(info.id);
        if (const Rc rc = m_target.hasContent(info.id, content.present)) {
            return systemError(Step::Meta, rc, name);
        }
        content.file = find(name + ".nca");
        content.file = content.file ? content.file : find(name + ".ncz");
        if (!content.file && !content.present) {
            return {Step::Meta, Reason::MissingContent, 0, name};
        }
        if (content.file) {
            if (auto failure = attach(content); failed(failure)) {
                return failure;
            }
            Bytes start(std::min<std::uint64_t>(kNcaHeaderSize, content.file->size));
            if (!m_read(content.file->offset, start.data(), start.size())) {
                return {Step::Meta, Reason::ReadFailed, 0, name};
            }
            title.info.gameCard = title.info.gameCard || m_target.isGameCard(start);
            if (const Rc rc = m_target.rightsId(start, content.rights)) {
                return systemError(Step::Meta, rc, name);
            }
        }
        title.contents.push_back(content);
    }
    return classify(title);
}

Failure Session::classify(Title& title) {
    auto& info = title.info;
    info.key = title.meta.key;
    info.applicationId = title.meta.applicationId;
    info.requiredSystem = title.meta.requiredSystem;
    info.systemTooOld = info.requiredSystem >> 16 > m_target.systemVersion() >> 16;

    std::vector<MetaKey> installed;
    if (const Rc rc = m_target.listInstalled(info.applicationId, installed)) {
        return systemError(Step::Meta, rc);
    }
    const bool isProgram = info.key.type == kApplication || info.key.type == kPatch;
    title.launchVersion.reset();
    if (isProgram) {
        title.launchVersion = info.key.version;
    }
    info.baseMissing = info.key.type != kApplication;
    info.state = TitleState::New;
    info.bytes = 0;
    title.old.clear();
    for (const auto& key : installed) {
        info.baseMissing = info.baseMissing && key.type != kApplication;
        if (isProgram && (key.type == kApplication || key.type == kPatch)) {
            title.launchVersion = std::max(*title.launchVersion, key.version);
        }
        // Bir oyunun tek update'i olur; DLC'ler kimlikleriyle ayrılır.
        if (key.type != info.key.type || (key.type != kPatch && key.id != info.key.id)) {
            continue;
        }
        if (key.type == kApplication || key.version == info.key.version) {
            info.state = TitleState::AlreadyInstalled;
        } else if (key.version > info.key.version) {
            info.state = TitleState::NewerInstalled;
        } else {
            title.old.push_back(key);
        }
    }
    if (info.state == TitleState::New) {
        for (const auto& content : title.contents) {
            info.bytes += content.present ? 0 : content.info.size;
        }
    }
    return {};
}

Failure Session::listMetas(std::vector<const core::ContainerFile*>& metas) {
    auto files = core::listContainer(m_read);
    if (!files) {
        return unusable(Step::Open, 0);
    }
    m_files = std::move(*files);
    for (const auto& file : m_files) {
        if (file.name.ends_with(".cnmt.nca") || file.name.ends_with(".cnmt.ncz")) {
            metas.push_back(&file);
        }
    }
    return {Step::Open, metas.empty() ? Reason::BadPackage : Reason::None, 0, {}};
}

Failure Session::readIdentities(std::vector<core::TitleIdentity>& out) {
    std::vector<const core::ContainerFile*> metas;
    if (auto failure = listMetas(metas); failed(failure)) {
        return failure;
    }
    for (const auto* file : metas) {
        Title title;
        if (auto failure = loadMeta(*file, title); failed(failure) || m_cancelled) {
            return failure;
        }
        if (title.meta.key.type) {
            out.push_back({title.meta.key.id, title.meta.key.version, title.meta.applicationId});
        }
    }
    return {};
}

Failure Session::open() {
    std::vector<const core::ContainerFile*> metas;
    if (auto failure = listMetas(metas); failed(failure)) {
        return failure;
    }
    for (const auto* file : metas) {
        Title title;
        auto failure = openTitle(*file, title);
        if (failed(failure) || m_cancelled) {
            return failure;
        }
        // Yanında duran sistem ya da fark kaydı, kurulabilen oyunu engellemez.
        if (title.meta.key.type) {
            titles.push_back(std::move(title));
        }
    }
    if (titles.empty()) {
        return {Step::Meta, Reason::BadPackage, 0, metas.front()->name};
    }
    std::stable_sort(titles.begin(), titles.end(),
                     [](const Title& a, const Title& b) { return a.info.key.type < b.info.key.type; });
    for (auto& title : titles) {
        const bool here = std::any_of(titles.begin(), titles.end(), [&title](const Title& other) {
            return other.info.key.type == kApplication && other.info.key.id == title.info.applicationId;
        });
        title.info.baseMissing = title.info.baseMissing && !here;
    }
    return {};
}

Failure Session::receive(ForwardReader& stream) {
    stream.keep(true);
    std::vector<const core::ContainerFile*> metas;
    if (auto failure = listMetas(metas); failed(failure)) {
        return failure;
    }
    const auto isContent = [](const std::string& name) { return name.ends_with(".nca") || name.ends_with(".ncz"); };
    std::vector<const core::ContainerFile*> files;
    std::uint64_t needed = 0;
    for (const auto& file : m_files) {
        files.push_back(&file);
        const auto id = isContent(file.name) ? contentIdFromName(file.name) : std::nullopt;
        bool present = false;
        if (id) {
            if (const Rc rc = m_target.hasContent(*id, present)) {
                return systemError(Step::Space, rc, file.name);
            }
        }
        needed += id && !present ? file.size : 0;
    }
    std::uint64_t free = 0;
    if (const Rc rc = m_target.freeSpace(free)) {
        return systemError(Step::Space, rc);
    }
    if (free < needed) {
        return {Step::Space, Reason::NoSpace, 0, {}};
    }
    // Akışta geri dönülemez: içerikler tabloya göre değil, geliş sırasıyla alınır.
    std::sort(files.begin(), files.end(), [](const auto* a, const auto* b) { return a->offset < b->offset; });
    for (const auto* file : files) {
        const bool isMeta = file->name.ends_with(".cnmt.nca") || file->name.ends_with(".cnmt.ncz");
        const auto id = isContent(file->name) ? contentIdFromName(file->name) : std::nullopt;
        const bool isTicket = file->name.ends_with(".tik") || file->name.ends_with(".cert");
        if (!id && !isTicket) {
            continue;
        }
        // Başlık ve ticket sonra yeniden okunacak; okuyucu saklar.
        const auto head = std::min<std::uint64_t>(file->size, id ? kNcaHeaderSize : kMaxTicketSize);
        Bytes start(static_cast<std::size_t>(head));
        if (!m_read(file->offset, start.data(), start.size())) {
            return {Step::Copy, Reason::ReadFailed, 0, file->name};
        }
        if (!id) {
            continue;
        }
        Content content;
        content.file = file;
        content.info.id = *id;
        content.info.size = file->size;
        if (file->name.ends_with(".ncz")) {
            if (auto failure = attach(content); failed(failure)) {
                return failure;
            }
            content.info.size = content.ncz->size;
        }
        bool present = false;
        if (const Rc rc = m_target.hasContent(*id, present)) {
            return systemError(Step::Copy, rc, file->name);
        }
        if (present && !isMeta) {
            continue; // konsolda var; CNMT ise kurulu olsa da okunmalı
        }
        if (const Rc rc = m_target.freeSpace(free)) { // sıkıştırılmış olan açılınca büyür
            return systemError(Step::Space, rc);
        }
        if (free < content.info.size) {
            return {Step::Space, Reason::NoSpace, 0, {}};
        }
        stream.keep(false);
        auto failure = copy(content, Step::Meta, {}); // tam hash CNMT'yle karşılaştırılacak
        stream.keep(true);
        if (failed(failure)) {
            failure.step = Step::Copy;
            return failure;
        }
        if (m_cancelled) {
            return {};
        }
        m_received[file->name] = {content.placeholder, content.hash};
    }
    return {};
}

Failure Session::importTickets(const Title& title) {
    std::vector<RightsId> done;
    for (const auto& content : title.contents) {
        const RightsId& rights = content.rights;
        if (rights == RightsId{} || std::find(done.begin(), done.end(), rights) != done.end()) {
            continue;
        }
        const std::string name = toHex(rights);
        const auto* ticket = find(name + ".tik");
        const auto* certificate = find(name + ".cert");
        if ((!ticket || !certificate) && content.present) {
            continue; // konsola daha önce ticket'ıyla birlikte girmiş
        }
        if (!ticket || !certificate) {
            return {Step::Ticket, Reason::TicketMissing, 0, name};
        }
        if (ticket->size > kMaxTicketSize || certificate->size > kMaxTicketSize) {
            return {Step::Ticket, Reason::BadPackage, 0, name};
        }
        Bytes ticketData(ticket->size);
        Bytes certificateData(certificate->size);
        if (!m_read(ticket->offset, ticketData.data(), ticketData.size()) ||
            !m_read(certificate->offset, certificateData.data(), certificateData.size())) {
            return {Step::Ticket, Reason::ReadFailed, 0, name};
        }
        if (const Rc imported = m_target.importTicket(ticketData, certificateData)) {
            return systemError(Step::Ticket, imported, name);
        }
        done.push_back(rights);
    }
    return {};
}

Failure Session::registerOne(Content& content, std::vector<ContentId>& registered) {
    if (content.present) {
        return {};
    }
    if (const Rc rc = m_target.registerContent(content.info.id, content.placeholder)) {
        return systemError(Step::Register, rc, toHex(content.info.id));
    }
    release(content.placeholder);
    registered.push_back(content.info.id);
    return {};
}

// Buradan sonra iptal yok: ya tamamı kaydedilir ya hiçbiri.
Failure Session::commit(Title& title) {
    const auto& key = title.info.key;
    // Bellek kayıttan önce ayrılır: arada istisna çıkarsa yarım kayıt kalırdı.
    const Bytes record = buildMetaRecord(title.meta, title.self.info.id, title.self.info.size);
    std::vector<ContentId> registered; // yalnız bu kurulumun ekledikleri
    registered.reserve(title.contents.size() + 1);
    Failure failure;
    for (auto& content : title.contents) {
        failure = registerOne(content, registered);
        if (failed(failure)) {
            break;
        }
    }
    if (!failed(failure)) {
        failure = registerOne(title.self, registered);
    }
    bool recorded = false;
    if (!failed(failure)) {
        recorded = true;
        failure = systemError(Step::Record, m_target.setMeta(key, record));
    }
    if (!failed(failure)) {
        failure = systemError(Step::Record, m_target.pushRecord(title.info.applicationId, key));
    }
    if (failed(failure)) {
        if (recorded) {
            m_target.removeMeta(key);
        }
        for (const auto& id : registered) {
            m_target.deleteContent(id);
        }
        return failure;
    }
    for (const auto& old : title.old) {
        m_target.removeOld(title.info.applicationId, old); // olmazsa eskisi yer kaplar, oyun çalışır
    }
    m_target.finish(title.info.applicationId, title.launchVersion);
    return {};
}

Failure Session::installTitle(Title& title, const std::function<void(std::uint64_t)>& written) {
    std::uint64_t free = 0;
    if (const Rc rc = m_target.freeSpace(free)) {
        return systemError(Step::Space, rc);
    }
    if (m_received.empty() && free < title.info.bytes) { // akıştan gelenin yeri zaten ayrıldı
        return {Step::Space, Reason::NoSpace, 0, {}};
    }
    for (auto& content : title.contents) {
        // Aynı pakette önce kurulan başlık bu içeriği getirmiş olabilir.
        if (const Rc rc = m_target.hasContent(content.info.id, content.present)) {
            return systemError(Step::Copy, rc, toHex(content.info.id));
        }
        if (content.present) {
            continue;
        }
        if (!content.file) {
            return {Step::Copy, Reason::MissingContent, 0, toHex(content.info.id)};
        }
        if (auto failure = copy(content, Step::Copy, written); failed(failure) || m_cancelled) {
            return failure;
        }
    }
    if (m_cancel.load()) {
        m_cancelled = true;
        return {};
    }
    if (auto failure = importTickets(title); failed(failure)) {
        return failure;
    }
    return commit(title);
}

void inspectInto(Inspection& out, const core::ReadAt& read, Target& target, const std::atomic<bool>& cancel) {
    out.systemVersion = target.systemVersion();
    {
        Session session(read, target, cancel);
        out.failure = session.open();
        out.cancelled = session.cancelled();
        for (const auto& title : session.titles) {
            out.titles.push_back(title.info);
            out.needed += title.info.bytes;
        }
    } // geçici CNMT'ler silindi, boş alan ondan sonra ölçülür
    if (!failed(out.failure) && !out.cancelled) {
        out.failure = systemError(Step::Space, target.freeSpace(out.free));
    }
}

void installInto(Report& out, const core::ReadAt& read, Target& target, const std::atomic<bool>& cancel,
                 const std::function<void(const Progress&)>& progress, std::uint64_t expectedApplication) {
    Session session(read, target, cancel);
    out.failure = session.open();
    out.cancelled = session.cancelled();
    if (failed(out.failure) || out.cancelled) {
        return;
    }
    Progress state;
    for (const auto& title : session.titles) {
        state.total += title.info.bytes;
        out.titles.push_back({title.info, Outcome::NotAttempted, {}});
    }
    // Birden çok oyunlu kartta beklenen oyunun bulunması yeter.
    const bool expected = std::any_of(session.titles.begin(), session.titles.end(), [&](const Title& title) {
        return title.info.applicationId == expectedApplication;
    });
    if (expectedApplication && !expected) {
        out.failure = {Step::Meta, Reason::WrongGame, 0, session.titles.front().self.file->name};
    }
    for (std::size_t i = 0; i < session.titles.size() && !failed(out.failure); ++i) {
        auto& report = out.titles[i];
        if (report.info.state != TitleState::New) {
            report.outcome = Outcome::Skipped;
            continue;
        }
        report.failure = session.installTitle(session.titles[i], [&](std::uint64_t bytes) {
            state.done += bytes;
            if (progress) {
                progress(state);
            }
        });
        out.cancelled = session.cancelled();
        report.outcome = out.cancelled ? Outcome::Cancelled : failed(report.failure) ? Outcome::Failed : Outcome::Installed;
        if (report.outcome != Outcome::Installed) {
            break;
        }
    }
}

} // namespace

struct StreamedPackage::State {
    State(ForwardReader::Pull pull, Target& target) : stream(std::move(pull)), session(read, target, cancelled) {}
    ForwardReader stream;
    const core::ReadAt read = [this](std::uint64_t offset, void* out, std::size_t size) { return stream.read(offset, out, size); };
    std::atomic<bool> cancelled{false};
    Session session;
    std::vector<TitleReport> reports; // session.titles ile aynı sırada
};

StreamedPackage::StreamedPackage(ForwardReader::Pull pull, Target& target)
    : m_state(std::make_unique<State>(std::move(pull), target)) {}
StreamedPackage::~StreamedPackage() = default;

void StreamedPackage::cancel() {
    m_state->cancelled.store(true);
}

const std::vector<TitleReport>& StreamedPackage::titles() const {
    return m_state->reports;
}

Failure StreamedPackage::receive() {
    auto& s = *m_state;
    try {
        auto failure = s.session.receive(s.stream);
        if (!failed(failure) && !s.session.cancelled()) {
            failure = s.session.open();
        }
        if (!failed(failure) && s.session.cancelled()) {
            failure = {Step::Copy, Reason::ReadFailed, 0, {}}; // yarıda kesildi
        }
        // Eksik ya da uyuşmayan içerik beklemeye alınmaz, PC'ye hemen söylenir.
        for (auto& title : s.session.titles) {
            for (auto& content : title.contents) {
                if (!failed(failure) && !content.present) {
                    failure = s.session.copy(content, Step::Copy, {});
                }
            }
        }
        if (!failed(failure)) {
            for (const auto& title : s.session.titles) {
                s.reports.push_back({title.info, Outcome::NotAttempted, {}});
            }
        }
        return failure;
    } catch (const std::exception& error) {
        return unexpected(error);
    }
}

void StreamedPackage::commit(bool addOns) {
    auto& s = *m_state;
    for (std::size_t i = 0; i < s.reports.size(); ++i) {
        auto& report = s.reports[i];
        auto& title = s.session.titles[i];
        if (report.outcome != Outcome::NotAttempted) {
            continue;
        }
        try {
            report.failure = s.session.classify(title); // beklerken base gelmiş olabilir
            report.info = title.info;
            if (failed(report.failure)) {
                report.outcome = Outcome::Failed;
            } else if (title.info.state != TitleState::New) {
                report.outcome = Outcome::Skipped;
            } else if (!title.info.baseMissing && (addOns || title.info.key.type < kAddOn)) {
                report.failure = s.session.installTitle(title, {});
                report.outcome = failed(report.failure) ? Outcome::Failed : Outcome::Installed;
            }
        } catch (const std::exception& error) {
            report.failure = unexpected(error);
            report.outcome = Outcome::Failed;
        }
    }
}

std::vector<core::TitleIdentity> readTitles(const core::ReadAt& read, Target& target, const std::atomic<bool>& cancel) try {
    std::vector<core::TitleIdentity> out;
    Session session(read, target, cancel);
    if (failed(session.readIdentities(out)) || session.cancelled()) {
        return {}; // eksik liste yanlış oyunu gösterebilir
    }
    return out;
} catch (const std::exception&) {
    return {};
}

Inspection inspect(const core::ReadAt& read, Target& target, const std::atomic<bool>& cancel) {
    Inspection out;
    try {
        inspectInto(out, read, target, cancel);
    } catch (const std::exception& error) {
        out.failure = unexpected(error);
    }
    return out;
}

Report install(const core::ReadAt& read, Target& target, const std::atomic<bool>& cancel,
               const std::function<void(const Progress&)>& progress, std::uint64_t expectedApplication) {
    Report out;
    try {
        installInto(out, read, target, cancel, progress, expectedApplication);
    } catch (const std::exception& error) {
        out.failure = unexpected(error);
    }
    return out;
}

} // namespace install
