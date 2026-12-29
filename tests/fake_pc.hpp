// USB kablosunun ve PC'nin sahtesi: paketleri gerçek hattaki gibi böler,
// kısa ve boş paket kurallarını uygular. Hem birim testi hem önizleme kullanır.
#pragma once

#include "mtp/transport.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <deque>
#include <iterator>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace fake {

using Data = std::vector<std::uint8_t>;

class Cable : public mtp::Transport {
public:
    std::size_t packet = 512;
    bool closingPacket = true; // PC tam pakette biten aktarımın ardından boş paket yollar mı
    std::atomic<int> violations{0};
    std::chrono::seconds patience{5};
    std::chrono::microseconds delay{0}; // paket öbeği başına; önizlemede ilerleme görünsün

    std::size_t packetSize() override { return packet; }

    mtp::Link read(void* buffer, std::size_t size, std::size_t& received) override {
        check(size > 0 && size % packet == 0 && reinterpret_cast<std::uintptr_t>(buffer) % kAlignment == 0);
        std::this_thread::sleep_for(delay);
        std::unique_lock lock(m_mutex);
        for (received = 0; received < size;) {
            m_changed.wait(lock, [this] { return !m_toConsole.empty() || m_event != mtp::Link::Ok || m_stop; });
            if (const auto link = interrupted(); link != mtp::Link::Ok) {
                return link;
            }
            const Data next = std::move(m_toConsole.front());
            m_toConsole.pop_front();
            std::copy(next.begin(), next.end(), static_cast<std::uint8_t*>(buffer) + received);
            received += next.size();
            if (next.size() < packet) {
                break;
            }
        }
        m_changed.notify_all();
        return mtp::Link::Ok;
    }

    mtp::Link write(const void* data, std::size_t size, bool last) override {
        check(reinterpret_cast<std::uintptr_t>(data) % kAlignment == 0 && (last || size % packet == 0));
        std::this_thread::sleep_for(delay);
        std::unique_lock lock(m_mutex);
        if (const auto link = interrupted(); link != mtp::Link::Ok) {
            return link;
        }
        const auto* bytes = static_cast<const std::uint8_t*>(data);
        m_partial.insert(m_partial.end(), bytes, bytes + size);
        if (last) {
            m_toPc.push_back(std::move(m_partial));
            m_partial.clear();
        }
        m_changed.notify_all();
        return mtp::Link::Ok;
    }

    void stop() override {
        const std::lock_guard lock(m_mutex);
        m_stop = true;
        m_changed.notify_all();
    }

    // --- PC tarafı ---
    void send(const Data& transfer) {
        const std::lock_guard lock(m_mutex);
        for (std::size_t at = 0; at < transfer.size(); at += packet) {
            const auto end = std::min(transfer.size(), at + packet);
            m_toConsole.emplace_back(transfer.begin() + static_cast<std::ptrdiff_t>(at), transfer.begin() + static_cast<std::ptrdiff_t>(end));
        }
        if (transfer.empty() || (closingPacket && transfer.size() % packet == 0)) {
            m_toConsole.emplace_back();
        }
        m_changed.notify_all();
    }
    // Yanıt patience süresinde gelmezse boş: takılma testte hata olarak görünür.
    Data receive() {
        std::unique_lock lock(m_mutex);
        if (!m_changed.wait_for(lock, patience, [this] { return !m_toPc.empty(); })) {
            return {};
        }
        Data out = std::move(m_toPc.front());
        m_toPc.pop_front();
        return out;
    }
    void interrupt(mtp::Link reason) { // iptal ya da kablo çıkması
        const std::lock_guard lock(m_mutex);
        m_event = reason;
        m_toConsole.clear();
        m_partial.clear();
        m_toPc.clear();
        m_changed.notify_all();
    }

private:
    void check(bool ok) { violations += !ok; }
    mtp::Link interrupted() {
        return m_stop ? mtp::Link::Stopped : std::exchange(m_event, mtp::Link::Ok);
    }

    std::mutex m_mutex;
    std::condition_variable m_changed;
    std::deque<Data> m_toConsole; // paketler
    std::deque<Data> m_toPc;      // tamamlanan aktarımlar
    Data m_partial;
    mtp::Link m_event = mtp::Link::Ok;
    bool m_stop = false;
};

struct Reply {
    std::uint16_t code = 0; // 0: yanıt gelmedi ya da bozuk
    std::vector<std::uint32_t> params;
    Data data;
    std::uint32_t declared = 0; // veri kapsayıcısındaki uzunluk
};

class Pc {
public:
    explicit Pc(Cable& cable) : m_cable(cable) {}
    bool splitHeader = false; // başlık ayrı kısa paketle

    static void put(Data& out, std::uint64_t value, int bytes) {
        for (int i = 0; i < bytes; ++i) out.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
    }
    static void text(Data& out, const std::u16string& value) {
        out.push_back(static_cast<std::uint8_t>(value.empty() ? 0 : value.size() + 1));
        for (const auto c : value) put(out, c, 2);
        if (!value.empty()) put(out, 0, 2);
    }
    void command(std::uint16_t code, const std::vector<std::uint32_t>& params) {
        Data out;
        header(out, 12 + params.size() * 4, 1, code, ++m_transaction);
        for (const auto param : params) put(out, param, 4);
        m_cable.send(out);
    }
    // declared: başlıkta yazacak uzunluk; 4 GB üstünü denemek için 0xFFFFFFFF verilebilir.
    void data(std::uint16_t code, const Data& payload, std::uint32_t declared = 0) {
        Data out;
        header(out, declared ? declared : 12 + payload.size(), 2, code, m_transaction);
        if (splitHeader) {
            m_cable.send(out);
            m_cable.send(payload);
            return;
        }
        out.insert(out.end(), payload.begin(), payload.end());
        m_cable.send(out);
    }
    Reply reply() {
        Reply out;
        for (;;) {
            const auto got = m_cable.receive();
            if (got.size() < 12 || read(got, 8, 4) != m_transaction) return {};
            if (read(got, 4, 2) == 2 && out.data.empty()) {
                out.declared = static_cast<std::uint32_t>(read(got, 0, 4));
                out.data.assign(got.begin() + 12, got.end());
                continue;
            }
            if (read(got, 4, 2) != 3) return {};
            out.code = static_cast<std::uint16_t>(read(got, 6, 2));
            for (std::size_t at = 12; at + 4 <= got.size(); at += 4) out.params.push_back(static_cast<std::uint32_t>(read(got, at, 4)));
            return out;
        }
    }
    Reply ask(std::uint16_t code, const std::vector<std::uint32_t>& params = {}) {
        command(code, params);
        return reply();
    }
    Reply ask(std::uint16_t code, const std::vector<std::uint32_t>& params, const Data& payload, std::uint32_t declared = 0) {
        command(code, params);
        data(code, payload, declared);
        return reply();
    }
    static Data objectInfo(const std::u16string& name, std::uint32_t size, bool folder = false) {
        Data out;
        put(out, 0x00010001, 4);
        put(out, folder ? 0x3001 : 0x3000, 2);
        put(out, 0, 2);
        put(out, size, 4);
        put(out, 0, 2);
        for (int i = 0; i < 7; ++i) put(out, 0, 4);
        put(out, folder, 2);
        put(out, 0, 8);
        text(out, name);
        for (int i = 0; i < 3; ++i) out.push_back(0);
        return out;
    }
    // Dosyayı Windows gibi gönderir: önce bilgisi, sonra içeriği.
    Reply upload(std::uint32_t parent, const std::u16string& name, const Data& content) {
        const auto info = ask(0x100C, {0x00010001, parent}, objectInfo(name, static_cast<std::uint32_t>(content.size())));
        if (info.code != 0x2001) return info;
        auto out = ask(0x100D, {}, content);
        out.params = info.params;
        return out;
    }
    static std::uint64_t read(const Data& in, std::size_t at, int bytes) {
        std::uint64_t out = 0;
        for (int i = 0; i < bytes && at + static_cast<std::size_t>(i) < in.size(); ++i) out |= std::uint64_t{in[at + static_cast<std::size_t>(i)]} << (8 * i);
        return out;
    }

private:
    static void header(Data& out, std::size_t length, std::uint16_t type, std::uint16_t code, std::uint32_t transaction) {
        put(out, length, 4);
        put(out, type, 2);
        put(out, code, 2);
        put(out, transaction, 4);
    }
    Cable& m_cable;
    std::uint32_t m_transaction = 0;
};

} // namespace fake
