// Testlerin ve ekran önizlemesinin sahte konsolu. Sahte CNMT NCA'sı, başında
// 0xC00 baytlık boş başlık bulunan düz CNMT'dir.
#pragma once

#include "install/target.hpp"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cstring>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <tuple>

namespace fake {

using namespace install;

class Sha256 : public Hasher {
public:
    void update(const void* data, std::size_t size) override {
        const auto* at = static_cast<const std::uint8_t*>(data);
        m_length += size;
        while (size-- > 0) {
            m_block[m_used++] = *at++;
            if (m_used == 64) flush();
        }
    }
    Hash finish() override {
        const std::uint64_t bits = m_length * 8;
        const std::uint8_t one = 0x80, zero = 0;
        update(&one, 1);
        while (m_used != 56) update(&zero, 1);
        std::uint8_t length[8];
        for (int i = 0; i < 8; ++i) length[i] = static_cast<std::uint8_t>(bits >> (56 - i * 8));
        update(length, 8);
        Hash out;
        for (std::size_t i = 0; i < 32; ++i) out[i] = static_cast<std::uint8_t>(m_state[i / 4] >> (24 - i % 4 * 8));
        return out;
    }

private:
    void flush() {
        static constexpr std::uint32_t k[64]{
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
            0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
            0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
            0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
            0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
            0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
            0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
            0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
        std::uint32_t w[64];
        for (std::size_t i = 0; i < 16; ++i) {
            w[i] = static_cast<std::uint32_t>(m_block[i * 4]) << 24 | static_cast<std::uint32_t>(m_block[i * 4 + 1]) << 16 |
                   static_cast<std::uint32_t>(m_block[i * 4 + 2]) << 8 | m_block[i * 4 + 3];
        }
        for (std::size_t i = 16; i < 64; ++i) {
            w[i] = w[i - 16] + (std::rotr(w[i - 15], 7) ^ std::rotr(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] +
                   (std::rotr(w[i - 2], 17) ^ std::rotr(w[i - 2], 19) ^ w[i - 2] >> 10);
        }
        auto s = m_state;
        for (std::size_t i = 0; i < 64; ++i) {
            const auto a = s[7] + (std::rotr(s[4], 6) ^ std::rotr(s[4], 11) ^ std::rotr(s[4], 25)) +
                           ((s[4] & s[5]) ^ (~s[4] & s[6])) + k[i] + w[i];
            const auto b = (std::rotr(s[0], 2) ^ std::rotr(s[0], 13) ^ std::rotr(s[0], 22)) +
                           ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]));
            s = {a + b, s[0], s[1], s[2], s[3] + a, s[4], s[5], s[6]};
        }
        for (std::size_t i = 0; i < 8; ++i) m_state[i] += s[i];
        m_used = 0;
    }

    std::array<std::uint32_t, 8> m_state{0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                         0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    std::array<std::uint8_t, 64> m_block{};
    std::size_t m_used = 0;
    std::uint64_t m_length = 0;
};

inline Hash sha(const Bytes& data) {
    Sha256 hasher;
    hasher.update(data.data(), data.size());
    return hasher.finish();
}

// AES-CTR yerine: 16 baytlık blokların anahtar akışı anahtara ve sayaca bağlı.
class FakeCtr : public CtrCipher {
public:
    FakeCtr(const Target::Key& key, const Target::Key& counter) : m_key(key), m_counter(counter) {}
    void crypt(std::uint8_t* data, std::size_t size) override {
        for (std::size_t i = 0; i < size; ++i, ++m_at) {
            if (m_at % 16 == 0) refill(m_at / 16);
            data[i] ^= m_stream[m_at % 16];
        }
    }

private:
    void refill(std::uint64_t block) {
        std::uint64_t high = 0, low = 0;
        for (std::size_t i = 0; i < 8; ++i) {
            high = high << 8 | m_counter[i];
            low = low << 8 | m_counter[8 + i];
        }
        std::uint64_t x = (low + block) * 0x9E3779B97F4A7C15 ^ high * 0xBF58476D1CE4E5B9 ^ m_key[0];
        for (std::size_t i = 0; i < 16; ++i) {
            x = (x ^ x >> 27) * 0x94D049BB133111EB + i;
            m_stream[i] = static_cast<std::uint8_t>(x >> 56);
        }
    }
    Target::Key m_key, m_counter;
    std::array<std::uint8_t, 16> m_stream{};
    std::uint64_t m_at = 0;
};

struct MetaLess {
    bool operator()(const MetaKey& a, const MetaKey& b) const {
        return std::tie(a.id, a.version, a.type) < std::tie(b.id, b.version, b.type);
    }
};

// Konsolun kalıcı durumu; Target nesneleri gelip geçer, bu kalır.
struct Console {
    std::map<ContentId, Bytes> contents;
    std::map<Placeholder, Bytes> placeholders;
    std::vector<std::pair<std::uint64_t, MetaKey>> metas; // oyun, parça
    std::vector<std::pair<std::uint64_t, MetaKey>> records;
    std::map<std::string, Bytes> tickets;
    std::map<Bytes, RightsId> rights; // ilk 16 baytı bu olan içerik ticket ister
    std::map<MetaKey, Bytes, MetaLess> metaData;
    std::uint64_t free = 1ULL << 40;
    std::uint32_t system = systemVersion(20, 0, 0);
    std::string failAt; // bu adlı işlem hata verir
    std::chrono::milliseconds writeDelay{0};
    std::uint32_t launchVersion = 0;
    std::uint8_t next = 1;
};

class FakeTarget : public Target {
public:
    static constexpr Rc kError = 0x234A02;
    explicit FakeTarget(Console& console) : c(console) {}

    std::unique_ptr<Hasher> hasher() override { return std::make_unique<Sha256>(); }
    std::unique_ptr<CtrCipher> ctrCipher(const Key& key, const Key& counter) override {
        return std::make_unique<FakeCtr>(key, counter);
    }
    bool isGameCard(std::span<const std::uint8_t> header) override { return std::memcmp(header.data(), "KART", 4) == 0; }
    std::uint32_t systemVersion() override { return c.system; }
    Rc freeSpace(std::uint64_t& out) override {
        out = c.free;
        return fail("freeSpace");
    }
    Rc createPlaceholder(const ContentId&, std::uint64_t size, Placeholder& out) override {
        out = {};
        out.id[0] = c.next++;
        if (const Rc rc = fail("create")) return rc;
        c.placeholders[out] = Bytes(size);
        return 0;
    }
    Rc write(const Placeholder& p, std::uint64_t offset, const void* data, std::size_t size) override {
        std::this_thread::sleep_for(c.writeDelay);
        if (const Rc rc = fail("write")) return rc;
        auto& to = c.placeholders.at(p);
        if (offset + size > to.size()) return kError;
        std::memcpy(to.data() + offset, data, size);
        return 0;
    }
    void deletePlaceholder(const Placeholder& p) override { c.placeholders.erase(p); }
    Rc readMeta(const Placeholder& p, std::span<const std::uint8_t> header, Bytes& out) override {
        const auto& nca = c.placeholders.at(p);
        if (header.size() != 0xC00 || std::memcmp(header.data(), nca.data(), 0xC00) != 0) return kError;
        out.assign(nca.begin() + 0xC00, nca.end());
        return fail("readMeta");
    }
    Rc rightsId(std::span<const std::uint8_t> header, RightsId& out) override {
        const auto it = c.rights.find(Bytes(header.begin(), header.begin() + 16));
        out = it == c.rights.end() ? RightsId{} : it->second;
        return fail("rightsId");
    }
    Rc hasContent(const ContentId& id, bool& out) override {
        out = c.contents.contains(id);
        return 0;
    }
    Rc registerContent(const ContentId& id, const Placeholder& p) override {
        if (c.contents.contains(id)) return kError;
        if (const Rc rc = fail("register", 1)) return rc; // ikinci içerikte
        c.contents[id] = std::move(c.placeholders.at(p));
        c.placeholders.erase(p);
        return 0;
    }
    void deleteContent(const ContentId& id) override { c.contents.erase(id); }
    Rc listInstalled(std::uint64_t app, std::vector<MetaKey>& out) override {
        for (const auto& [id, key] : c.metas) {
            if (id == app) out.push_back(key);
        }
        return 0;
    }
    Rc setMeta(const MetaKey& key, const Bytes& record) override {
        if (const Rc rc = fail("setMeta")) return rc;
        c.metaData[key] = record;
        return 0;
    }
    void removeMeta(const MetaKey& key) override {
        c.metaData.erase(key);
        std::erase_if(c.metas, [&key](const auto& m) { return m.second == key; });
    }
    Rc pushRecord(std::uint64_t app, const MetaKey& key) override {
        if (const Rc rc = fail("pushRecord")) return rc;
        c.metas.emplace_back(app, key);
        c.records.emplace_back(app, key);
        return 0;
    }
    Rc importTicket(const Bytes& ticket, const Bytes& certificate) override {
        if (const Rc rc = fail("ticket")) return rc;
        c.tickets[std::string(certificate.begin(), certificate.end())] = ticket;
        return 0;
    }
    Rc removeOld(std::uint64_t, const MetaKey& old) override {
        const Bytes data = c.metaData[old];
        removeMeta(old);
        const auto uses = [](const Bytes& record, const ContentId& id) {
            return std::search(record.begin(), record.end(), id.begin(), id.end()) != record.end();
        };
        std::erase_if(c.contents, [&](const auto& item) {
            return uses(data, item.first) && std::none_of(c.metaData.begin(), c.metaData.end(),
                                                          [&](const auto& m) { return uses(m.second, item.first); });
        });
        return 0;
    }
    void finish(std::uint64_t, std::optional<std::uint32_t> version) override { c.launchVersion = version.value_or(c.launchVersion); }

private:
    Rc fail(const std::string& name, int after = 0) { return c.failAt == name && m_calls[name]++ >= after ? kError : 0; }

    Console& c;
    std::map<std::string, int> m_calls;
};

struct FakeContent {
    std::uint8_t type;
    Bytes data;
};
struct FakeTitle {
    MetaKey key;
    std::uint64_t applicationId;
    std::uint32_t requiredSystem;
    std::vector<FakeContent> contents;
};

inline Bytes pattern(std::size_t size, std::uint8_t seed) {
    Bytes out(size);
    for (std::size_t i = 0; i < size; ++i) out[i] = static_cast<std::uint8_t>(i * 31 + (i >> 9) + seed);
    return out;
}

template <typename T>
void put(Bytes& to, T value, std::size_t size = sizeof(T)) {
    const auto* at = reinterpret_cast<const std::uint8_t*>(&value);
    to.insert(to.end(), at, at + size);
}

inline Bytes makeMeta(const FakeTitle& title) {
    Bytes out;
    put(out, title.key.id);
    put(out, title.key.version);
    out.push_back(title.key.type);
    out.push_back(0);
    put<std::uint16_t>(out, 0x18);
    put(out, static_cast<std::uint16_t>(title.contents.size()));
    out.resize(0x20);
    if (title.key.type == kDataPatch) put(out, std::uint64_t{0});
    put(out, title.applicationId);
    put(out, title.requiredSystem);
    out.resize(0x38);
    for (const auto& content : title.contents) {
        const Hash hash = sha(content.data);
        out.insert(out.end(), hash.begin(), hash.end());
        out.insert(out.end(), hash.begin(), hash.begin() + 0x10);
        put(out, static_cast<std::uint64_t>(content.data.size()), 5);
        out.push_back(0);
        out.push_back(content.type);
        out.push_back(0);
    }
    out.resize(out.size() + 0x20); // özet
    return out;
}

using Files = std::vector<std::pair<std::string, Bytes>>;

inline Files titleFiles(const std::vector<FakeTitle>& titles) {
    Files files;
    for (const auto& title : titles) {
        for (const auto& content : title.contents) {
            files.emplace_back(toHex(sha(content.data)).substr(0, 32) + ".nca", content.data);
        }
        Bytes nca(0xC00);
        nca[0] = title.key.type;
        const Bytes meta = makeMeta(title);
        nca.insert(nca.end(), meta.begin(), meta.end());
        files.emplace_back(toHex(sha(nca)).substr(0, 32) + ".cnmt.nca", nca);
    }
    return files;
}

inline Bytes makeNsp(const Files& files) {
    Bytes table, strings, data;
    for (const auto& [name, content] : files) {
        put(table, static_cast<std::uint64_t>(data.size()));
        put(table, static_cast<std::uint64_t>(content.size()));
        put(table, static_cast<std::uint64_t>(strings.size()));
        strings.insert(strings.end(), name.begin(), name.end());
        strings.push_back(0);
        data.insert(data.end(), content.begin(), content.end());
    }
    Bytes out{'P', 'F', 'S', '0'};
    put(out, static_cast<std::uint32_t>(files.size()));
    put(out, static_cast<std::uint32_t>(strings.size()));
    put(out, std::uint32_t{0});
    for (const auto* part : {&table, &strings, &data}) out.insert(out.end(), part->begin(), part->end());
    return out;
}

} // namespace fake
