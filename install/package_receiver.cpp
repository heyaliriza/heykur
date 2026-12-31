#include "install/package_receiver.hpp"

#include <algorithm>
#include <cstring>
#include <exception>

namespace install {
namespace {

constexpr std::size_t kPipeSize = 8 * 1024 * 1024;

int rank(const StreamedPackage& package) {
    int out = 255;
    for (const auto& title : package.titles()) {
        out = std::min<int>(out, title.info.key.type);
    }
    return out;
}

bool isWaiting(const std::vector<TitleReport>& titles) {
    return std::any_of(titles.begin(), titles.end(), [](const auto& title) { return title.outcome == Outcome::NotAttempted; });
}

} // namespace

void PackageReceiver::Pipe::push(const std::uint8_t* data, std::size_t size) {
    std::unique_lock lock(m_mutex);
    m_changed.wait(lock, [this] { return m_discarding || m_size < kPipeSize; });
    if (m_discarding || size == 0) {
        return;
    }
    m_blocks.emplace_back(data, data + size);
    m_size += size;
    m_changed.notify_all();
}

bool PackageReceiver::Pipe::pull(void* out, std::size_t size) {
    auto* to = static_cast<std::uint8_t*>(out);
    std::unique_lock lock(m_mutex);
    while (size > 0) {
        m_changed.wait(lock, [this] { return m_finished || m_discarding || !m_blocks.empty(); });
        if (m_blocks.empty() || m_discarding) {
            return false;
        }
        const auto& block = m_blocks.front();
        const std::size_t part = std::min(size, block.size() - m_used);
        std::memcpy(to, block.data() + m_used, part);
        to += part;
        size -= part;
        m_used += part;
        m_size -= part;
        if (m_used == block.size()) {
            m_blocks.pop_front();
            m_used = 0;
        }
        m_changed.notify_all();
    }
    return true;
}

void PackageReceiver::Pipe::finish() {
    const std::lock_guard lock(m_mutex);
    m_finished = true;
    m_changed.notify_all();
}

void PackageReceiver::Pipe::discard() {
    const std::lock_guard lock(m_mutex);
    m_discarding = true;
    m_blocks.clear();
    m_size = 0;
    m_changed.notify_all();
}

PackageReceiver::PackageReceiver(Hooks hooks) : m_hooks(std::move(hooks)), m_thread([this] { work(); }) {}

PackageReceiver::~PackageReceiver() {
    {
        const std::lock_guard lock(m_mutex);
        m_stop = true;
        if (m_pipe) {
            m_pipe->discard();
        }
        m_changed.notify_all();
    }
    m_thread.join();
}

bool PackageReceiver::accepts(const std::string& name) const {
    std::string end = name.substr(name.size() - std::min<std::size_t>(name.size(), 4));
    std::transform(end.begin(), end.end(), end.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });
    return end == ".nsp" || end == ".nsz" || end == ".xci" || end == ".xcz";
}

void PackageReceiver::begin(const std::string& name, std::optional<std::uint64_t>) {
    std::unique_lock lock(m_mutex);
    m_changed.wait(lock, [this] { return !m_busy || m_stop; });
    m_items.push_back({.name = name, .state = ReceivedItem::State::Receiving, .bytes = 0, .titles = {}, .failure = {}});
    m_pipe = std::make_shared<Pipe>();
    m_busy = true;
    m_changed.notify_all();
}

void PackageReceiver::write(const std::uint8_t* data, std::size_t size) {
    std::shared_ptr<Pipe> pipe;
    {
        const std::lock_guard lock(m_mutex);
        pipe = m_pipe;
        m_items.back().bytes += size;
    }
    pipe->push(data, size); // kilit tutulmaz: yer açılmasını bekleyebilir
}

bool PackageReceiver::end(bool complete) {
    std::unique_lock lock(m_mutex);
    // Yarım gelen dosyada tampondaki kalan da işe yaramaz.
    complete ? m_pipe->finish() : m_pipe->discard();
    m_changed.wait(lock, [this] { return !m_busy; });
    auto& item = m_items.back();
    if (!complete && item.state == ReceivedItem::State::Failed) {
        item.failure = {Step::Copy, Reason::ReadFailed, 0, {}}; // asıl neden: dosyanın sonu gelmedi
    }
    return item.state != ReceivedItem::State::Failed;
}

std::vector<ReceivedItem> PackageReceiver::items() const {
    const std::lock_guard lock(m_mutex);
    return {m_items.rbegin(), m_items.rend()};
}

void PackageReceiver::update(std::size_t item, const Failure& failure, const std::vector<TitleReport>& titles, bool closing) {
    using State = ReceivedItem::State;
    State state = State::Skipped;
    Failure reason = failure;
    bool installed = false;
    bool baseMissing = false;
    for (const auto& title : titles) {
        installed = installed || title.outcome == Outcome::Installed;
        baseMissing = baseMissing || (title.outcome == Outcome::NotAttempted && title.info.baseMissing);
        if (title.outcome == Outcome::Failed && reason.reason == Reason::None) {
            reason = title.failure;
        }
    }
    if (reason.reason != Reason::None) {
        state = State::Failed;
    } else if (isWaiting(titles)) {
        state = closing ? State::Dropped : baseMissing ? State::WaitingBase : State::WaitingTurn;
    } else if (installed) {
        state = State::Installed;
    }
    std::string name;
    bool changed = false;
    {
        const std::lock_guard lock(m_mutex);
        auto& to = m_items[item];
        changed = to.state != state;
        to.state = state;
        to.titles = titles;
        to.failure = reason;
        name = to.name;
    }
    if (!changed) {
        return;
    }
    m_hooks.log("pc'den: " + name + ", durum " + std::to_string(static_cast<int>(state)) + ", adım " +
                std::to_string(static_cast<int>(reason.step)) + ", neden " + std::to_string(static_cast<int>(reason.reason)) + ", rc " +
                std::to_string(reason.rc) + ", " + reason.content);
}

// Base'ler önce: arkasından gelen update'in beklediği base aynı turda kurulmuş olur.
void PackageReceiver::commitPending(bool addOns) {
    m_pending.sort([](const Pending& a, const Pending& b) { return rank(*a.package) < rank(*b.package); });
    for (auto it = m_pending.begin(); it != m_pending.end();) {
        it->package->commit(addOns);
        update(it->item, {}, it->package->titles());
        it = isWaiting(it->package->titles()) ? std::next(it) : m_pending.erase(it);
    }
}

void PackageReceiver::receive(std::size_t item, Pipe& pipe) {
    Rc rc = 0;
    if (!m_target) {
        m_target = m_hooks.openTarget(rc);
    }
    if (!m_target) {
        pipe.discard();
        update(item, {Step::Target, Reason::System, rc, {}}, {});
        return;
    }
    auto package = std::make_unique<StreamedPackage>([&pipe](void* out, std::size_t size) { return pipe.pull(out, size); }, *m_target);
    const auto failure = package->receive();
    pipe.discard(); // sondaki dolgu ya da reddedilen paketin kalanı
    if (failure.reason != Reason::None) {
        update(item, failure, {});
        return;
    }
    m_pending.push_back({item, std::move(package)});
    commitPending(false);
}

void PackageReceiver::work() {
    for (bool settled = true;;) {
        std::shared_ptr<Pipe> pipe;
        std::size_t item = 0;
        {
            std::unique_lock lock(m_mutex);
            const auto ready = [this] { return m_busy || m_stop; };
            if (settled) {
                m_changed.wait(lock, ready);
            } else {
                m_changed.wait_for(lock, m_hooks.idle, ready);
            }
            if (m_busy) {
                pipe = m_pipe;
                item = m_items.size() - 1;
            } else if (m_stop) {
                break;
            }
        }
        if (!pipe) { // bir süredir dosya gelmiyor
            commitPending(true);
            settled = true;
            continue;
        }
        try {
            receive(item, *pipe);
        } catch (const std::exception& error) { // bu dosya düşer, bağlantı sürer
            pipe->discard();
            update(item, {Step::Open, Reason::Unexpected, 0, error.what()}, {});
        }
        settled = m_pending.empty();
        const std::lock_guard lock(m_mutex);
        m_busy = false;
        m_changed.notify_all();
    }
    commitPending(true);
    for (const auto& pending : m_pending) {
        update(pending.item, {}, pending.package->titles(), true);
    }
    m_pending.clear(); // m_target'tan önce: geçici içerikler onunla silinir
    m_target.reset();
}

} // namespace install
