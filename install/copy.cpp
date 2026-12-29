#include "install/copy.hpp"

#include "install/ncz_decoder.hpp"

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace install {
namespace {

// Dolu tamponlar okuyucudan yazıcıya, boşlar geri gider.
class Channel {
public:
    Channel() : m_free(kCopyBufferCount) {}

    bool takeFree(Bytes& out) {
        std::unique_lock lock(m_mutex);
        m_changed.wait(lock, [this] { return m_stopped || !m_free.empty(); });
        return !m_stopped && pop(m_free, out);
    }
    bool takeFull(Bytes& out) { // okuma bittiyse ya da hata verdiyse false
        std::unique_lock lock(m_mutex);
        m_changed.wait(lock, [this] { return m_finished || !m_full.empty(); });
        return !m_failed && pop(m_full, out);
    }
    void giveFull(Bytes&& buffer) { put(m_full, std::move(buffer)); }
    void giveFree(Bytes&& buffer) { put(m_free, std::move(buffer)); }

    void finishReading(bool failed) {
        const std::lock_guard lock(m_mutex);
        m_finished = true;
        m_failed = failed;
        m_changed.notify_all();
    }
    void stop() {
        const std::lock_guard lock(m_mutex);
        m_stopped = true;
        m_changed.notify_all();
    }
    bool failed() {
        const std::lock_guard lock(m_mutex);
        return m_failed;
    }

private:
    static bool pop(std::deque<Bytes>& from, Bytes& out) {
        if (from.empty()) {
            return false;
        }
        out = std::move(from.front());
        from.pop_front();
        return true;
    }
    void put(std::deque<Bytes>& to, Bytes&& buffer) {
        const std::lock_guard lock(m_mutex);
        to.push_back(std::move(buffer));
        m_changed.notify_all();
    }

    std::mutex m_mutex;
    std::condition_variable m_changed;
    std::deque<Bytes> m_free;
    std::deque<Bytes> m_full;
    bool m_finished = false;
    bool m_failed = false;
    bool m_stopped = false;
};

} // namespace

CopyResult copyContent(const core::ReadAt& read, const core::ContainerFile& file, const core::NczInfo* ncz,
                       std::uint64_t size, Target& target, const Placeholder& placeholder,
                       const std::atomic<bool>& cancel, const std::function<void(std::uint64_t)>& written) {
    Channel raw;     // okunan
    Channel decoded; // açılan; NCZ değilse kullanılmaz
    Channel& ready = ncz ? decoded : raw;

    // NCZ'de bölüm ve blok tabloları atlanır.
    const std::uint64_t skipped = ncz ? ncz->dataOffset - core::kNczPlainSize : 0;
    const std::uint64_t readSize = file.size - skipped;
    std::thread reader([&] {
        target.onWorkerThread(0);
        bool ok = true;
        std::uint64_t offset = 0;
        Bytes buffer;
        while (offset < readSize && raw.takeFree(buffer)) {
            const bool plain = ncz && offset < core::kNczPlainSize;
            const std::uint64_t left = (plain ? core::kNczPlainSize : readSize) - offset;
            buffer.resize(static_cast<std::size_t>(std::min<std::uint64_t>(kCopyBufferSize, left)));
            ok = read(file.offset + offset + (plain ? 0 : skipped), buffer.data(), buffer.size());
            if (!ok) {
                break;
            }
            offset += buffer.size();
            raw.giveFull(std::move(buffer));
        }
        raw.finishReading(!ok);
    });
    std::thread decoder;
    if (ncz) {
        decoder = std::thread([&] {
            target.onWorkerThread(1);
            const NczStreams streams{.pull =
                                         [&raw](Bytes& buffer) {
                                             if (buffer.capacity() > 0) {
                                                 raw.giveFree(std::move(buffer));
                                             }
                                             return raw.takeFull(buffer);
                                         },
                                     .takeFree = [&decoded](Bytes& buffer) { return decoded.takeFree(buffer); },
                                     .push = [&decoded](Bytes&& buffer) { decoded.giveFull(std::move(buffer)); }};
            const bool ok = decodeNcz(*ncz, size, target, streams);
            raw.stop();
            decoded.finishReading(!ok);
        });
    }

    CopyResult out;
    const auto hasher = target.hasher();
    std::uint64_t done = 0;
    Bytes buffer;
    while (true) {
        if (cancel.load()) {
            out.status = CopyResult::Status::Cancelled;
            break;
        }
        if (!ready.takeFull(buffer)) {
            break;
        }
        hasher->update(buffer.data(), buffer.size());
        if (const Rc rc = target.write(placeholder, done, buffer.data(), buffer.size())) {
            out.status = CopyResult::Status::WriteFailed;
            out.rc = rc;
            break;
        }
        done += buffer.size();
        if (written) {
            written(buffer.size());
        }
        ready.giveFree(std::move(buffer));
    }
    raw.stop();
    decoded.stop();
    if (decoder.joinable()) {
        decoder.join();
    }
    reader.join();
    if (out.status == CopyResult::Status::Ok) {
        if (raw.failed()) {
            out.status = CopyResult::Status::ReadFailed;
        } else if (done != size) {
            out.status = ncz ? CopyResult::Status::DecodeFailed : CopyResult::Status::ReadFailed;
        }
        out.hash = hasher->finish();
    }
    return out;
}

} // namespace install
