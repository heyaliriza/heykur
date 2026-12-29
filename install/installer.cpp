#include "install/installer.hpp"

#include "install/copy.hpp"

#include <algorithm>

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
};

struct Title {
    TitleInfo info;
    ContentMeta meta;
    Content self; // CNMT'nin kendisi
    std::vector<Content> contents;
    std::vector<MetaKey> old; // başarıdan sonra silinecek eski sürümler
    std::uint32_t launchVersion = 0;
};

bool failed(const Failure& failure) {
    return failure.reason != Reason::None;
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
    Failure readIdentities(std::vector<core::TitleIdentity>& out);
    // cancelled(): iptal edildiyse Failure boş döner.
    Failure installTitle(Title& title, const std::function<void(std::uint64_t)>& written);
    bool cancelled() const { return m_cancelled; }

    std::vector<Title> titles;

private:
    Failure listMetas(std::vector<const core::ContainerFile*>& metas);
    // CNMT'yi sisteme açtırıp okur. Kurulmayan türde title.meta.key.type 0 kalır.
    Failure loadMeta(const core::ContainerFile& file, Title& title);
    Failure openTitle(const core::ContainerFile& file, Title& title);
    Failure unusable(Step step, std::uint64_t offset, std::string content = {}) const;
    Failure classify(Title& title);
    Failure copy(Content& content, Step step, const std::function<void(std::uint64_t)>& written);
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
};

const core::ContainerFile* Session::find(const std::string& name) const {
    const auto it = std::find_if(m_files.begin(), m_files.end(), [&name](const auto& f) { return f.name == name; });
    return it == m_files.end() ? nullptr : &*it;
}

Failure Session::copy(Content& content, Step step, const std::function<void(std::uint64_t)>& written) {
    const std::string& name = content.file->name;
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
    const bool matches = step == Step::Meta ? std::equal(content.info.id.begin(), content.info.id.end(), result.hash.begin())
                                            : result.hash == content.info.hash;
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
        Content content{.info = info, .file = nullptr, .ncz = {}, .present = false, .placeholder = {}, .rights = {}};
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
    title.launchVersion = isProgram ? info.key.version : 0;
    info.baseMissing = info.key.type != kApplication;
    for (const auto& key : installed) {
        info.baseMissing = info.baseMissing && key.type != kApplication;
        if (isProgram && (key.type == kApplication || key.type == kPatch)) {
            title.launchVersion = std::max(title.launchVersion, key.version);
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
    std::vector<ContentId> registered; // yalnız bu kurulumun ekledikleri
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
        failure = systemError(Step::Record,
                              m_target.setMeta(key, buildMetaRecord(title.meta, title.self.info.id, title.self.info.size)));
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
    if (free < title.info.bytes) {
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

} // namespace

std::vector<core::TitleIdentity> readTitles(const core::ReadAt& read, Target& target, const std::atomic<bool>& cancel) {
    std::vector<core::TitleIdentity> out;
    Session session(read, target, cancel);
    if (failed(session.readIdentities(out)) || session.cancelled()) {
        return {}; // eksik liste yanlış oyunu gösterebilir
    }
    return out;
}

Inspection inspect(const core::ReadAt& read, Target& target, const std::atomic<bool>& cancel) {
    Inspection out;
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
    return out;
}

Report install(const core::ReadAt& read, Target& target, const std::atomic<bool>& cancel,
               const std::function<void(const Progress&)>& progress, std::uint64_t expectedApplication) {
    Report out;
    Session session(read, target, cancel);
    out.failure = session.open();
    out.cancelled = session.cancelled();
    if (failed(out.failure) || out.cancelled) {
        return out;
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
    return out;
}

} // namespace install
