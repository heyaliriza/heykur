// MTP veri kümeleri: küçük uçlu sayılar, UTF-16 dizgiler.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace mtp {

class Writer {
public:
    void u8(std::uint8_t value) { m_data.push_back(value); }
    void u16(std::uint16_t value) { put(value, 2); }
    void u32(std::uint32_t value) { put(value, 4); }
    void u64(std::uint64_t value) { put(value, 8); }
    void u128(std::uint64_t value) {
        put(value, 8);
        put(0, 8);
    }
    void string(const std::string& utf8); // 254 karakterden uzunu kesilir
    void array16(const std::vector<std::uint16_t>& values);
    void array32(const std::vector<std::uint32_t>& values);
    void append(const Writer& other) { m_data.insert(m_data.end(), other.m_data.begin(), other.m_data.end()); }
    const std::vector<std::uint8_t>& data() const { return m_data; }

private:
    void put(std::uint64_t value, int bytes) {
        for (int i = 0; i < bytes; ++i) {
            m_data.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
        }
    }
    std::vector<std::uint8_t> m_data;
};

// Sınır aşılırsa ok() false olur, okunanlar sıfır döner.
class Reader {
public:
    explicit Reader(const std::vector<std::uint8_t>& data) : m_data(data) {}
    std::uint16_t u16() { return static_cast<std::uint16_t>(get(2)); }
    std::uint32_t u32() { return static_cast<std::uint32_t>(get(4)); }
    std::string string(); // UTF-8
    void skip(std::size_t bytes);
    bool ok() const { return m_ok; }

private:
    std::uint64_t get(std::size_t bytes);
    const std::vector<std::uint8_t>& m_data;
    std::size_t m_at = 0;
    bool m_ok = true;
};

} // namespace mtp
